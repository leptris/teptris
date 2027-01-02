/* Freestanding wasm libc shim for the teptris engine (teptris#288).
 *
 * wasm32-unknown-unknown has no OS libc. This TU implements the C99
 * surface the engine references, over wasm linear memory:
 *   - string / memory primitives
 *   - stdlib: strtol family (64-bit long long, ERANGE-correct), strtod,
 *     qsort (heapsort), bsearch, getenv/rand
 *   - a bounded printf core (the engine's diagnostics + date spelling)
 *   - ctype / math predicates the engine calls (isnan/isinf)
 *   - allocation: a self-contained first-fit freelist over wasm memory,
 *     or (TEPTRIS_SHIM_RUST_ALLOC) the crate's std::alloc wrappers
 *   - no-op streams: file IO fails cleanly, stdout/stderr writes discard
 *
 * Linking alongside another freestanding libc: every external
 * definition is WEAK. The canon-rs wasm bundle links teptris next to
 * leptris, whose shim defines the same strcmp/memcpy/... names
 * strongly; wasm-ld selects the strong definition over the weak one in
 * either archive order, so the two shims coexist without duplicate
 * symbols. Linked alone (wasm/build_probe.sh), the weak definitions
 * serve.
 *
 * The wasm-bare-metal traps encoded by the self-contained allocator:
 *   1. the bump heap starts at __heap_base — wasm-ld reserves the
 *      -z stack-size region BELOW it, so allocating from address 0
 *      would hand out the stack;
 *   2. coalescing requires physical adjacency — blocks are kept in
 *      address order and a free block merges only with the block that
 *      starts at its end;
 *   3. without a crt0 the host must set __stack_pointer (the probe's
 *      run.js does: inst.exports.__stack_pointer.value =
 *      inst.exports.__heap_base) before the first export call.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include "string.h"
#include "stdlib.h"
#include "stdio.h"
#include "math.h"
#include "errno.h"

#if defined(__wasm32__) || defined(__wasm__)
#define TEPTRIS_SHIM_WEAK __attribute__((weak))
#else
#define TEPTRIS_SHIM_WEAK
#endif

#define TEP_SHIM_ALIGN 16u

typedef struct tep_shim_hdr {
    size_t size; /* payload bytes (aligned) */
} tep_shim_hdr;

#ifdef TEPTRIS_SHIM_RUST_ALLOC
/* The crate's wasm feature supplies these three wrappers over
 * std::alloc (src/lib.rs): one allocator for the whole module — a C
 * side freelist would grow a second heap from __heap_base and corrupt
 * rustc's dlmalloc. */
extern void *teptris_rust_alloc(size_t size, size_t align);
extern void teptris_rust_dealloc(void *ptr, size_t size, size_t align);
extern void *teptris_rust_realloc(void *ptr, size_t old_size, size_t align,
                                  size_t new_size);

TEPTRIS_SHIM_WEAK void *malloc(size_t size) {
    if (size == 0) size = 1;
    size_t payload = (size + TEP_SHIM_ALIGN - 1u) & ~(size_t)(TEP_SHIM_ALIGN - 1u);
    tep_shim_hdr *b =
        (tep_shim_hdr *)teptris_rust_alloc(payload + sizeof(tep_shim_hdr), TEP_SHIM_ALIGN);
    if (!b) return NULL;
    b->size = payload;
    return (void *)(b + 1);
}

TEPTRIS_SHIM_WEAK void free(void *p) {
    if (!p) return;
    tep_shim_hdr *b = (tep_shim_hdr *)p - 1;
    teptris_rust_dealloc(b, b->size + sizeof(tep_shim_hdr), TEP_SHIM_ALIGN);
}

TEPTRIS_SHIM_WEAK void *realloc(void *p, size_t size) {
    if (!p) return malloc(size);
    tep_shim_hdr *b = (tep_shim_hdr *)p - 1;
    size_t payload = (size + TEP_SHIM_ALIGN - 1u) & ~(size_t)(TEP_SHIM_ALIGN - 1u);
    void *np = teptris_rust_realloc(b, b->size + sizeof(tep_shim_hdr), TEP_SHIM_ALIGN,
                                    payload + sizeof(tep_shim_hdr));
    if (!np) return NULL;
    b = (tep_shim_hdr *)np;
    b->size = payload;
    return (void *)(b + 1);
}

TEPTRIS_SHIM_WEAK void *calloc(size_t n, size_t sz) {
    if (sz && n > (size_t)-1 / sz) return NULL;
    size_t total = n * sz;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}
#else /* self-contained allocator */
typedef struct tep_shim_blk {
    size_t size;               /* payload bytes, multiple of TEP_SHIM_ALIGN */
    struct tep_shim_blk *next; /* physically next block (address order) */
    unsigned free;
    unsigned pad;
} tep_shim_blk;

extern unsigned char __heap_base;

static tep_shim_blk *g_head = NULL;
static tep_shim_blk *g_tail = NULL;
static unsigned char *g_brk = NULL;
static unsigned char *g_end = NULL;

static void alloc_init(void) {
    if (g_brk) return;
    uintptr_t base = (uintptr_t)&__heap_base;
    base = (base + TEP_SHIM_ALIGN - 1u) & ~(uintptr_t)(TEP_SHIM_ALIGN - 1u);
    g_brk = (unsigned char *)base;
    g_end = (unsigned char *)((size_t)__builtin_wasm_memory_size(0) * 65536u);
}

static int alloc_more(size_t need) {
    size_t have = (size_t)(g_end - g_brk);
    if (have >= need) return 1;
    size_t deficit = need - have;
    size_t pages = (deficit + 65535u) / 65536u;
    size_t old = (size_t)__builtin_wasm_memory_grow(0, pages);
    if (old == (size_t)-1) return 0;
    g_end = (unsigned char *)((old + pages) * 65536u);
    return 1;
}

/* split a free block when the remainder can carry its own header */
static void block_split(tep_shim_blk *b, size_t payload) {
    if (b->size < payload + sizeof(tep_shim_blk) + TEP_SHIM_ALIGN) return;
    unsigned char *rem = (unsigned char *)(b + 1) + payload;
    tep_shim_blk *r = (tep_shim_blk *)rem;
    r->size = b->size - payload - sizeof(tep_shim_blk);
    r->next = b->next;
    r->free = 1;
    r->pad = 0;
    b->size = payload;
    b->next = r;
    if (g_tail == b) g_tail = r;
}

TEPTRIS_SHIM_WEAK void *malloc(size_t n) {
    if (n == 0) n = 1;
    if (n > (size_t)-1 - TEP_SHIM_ALIGN - sizeof(tep_shim_blk)) return NULL;
    size_t payload = (n + TEP_SHIM_ALIGN - 1u) & ~(size_t)(TEP_SHIM_ALIGN - 1u);
    alloc_init();
    for (tep_shim_blk *b = g_head; b; b = b->next) {
        if (b->free && b->size >= payload) {
            block_split(b, payload);
            b->free = 0;
            return (void *)(b + 1);
        }
    }
    size_t need = sizeof(tep_shim_blk) + payload;
    if (!alloc_more(need)) return NULL;
    tep_shim_blk *b = (tep_shim_blk *)g_brk;
    g_brk += need;
    b->size = payload;
    b->next = NULL;
    b->free = 0;
    b->pad = 0;
    if (g_tail) g_tail->next = b;
    else g_head = b;
    g_tail = b;
    return (void *)(b + 1);
}

TEPTRIS_SHIM_WEAK void free(void *p) {
    if (!p) return;
    tep_shim_blk *b = (tep_shim_blk *)p - 1;
    b->free = 1;
    for (;;) {
        tep_shim_blk *n = b->next;
        if (!n || !n->free) break;
        /* trap 2: merge only the physically following block */
        if ((unsigned char *)(b + 1) + b->size != (unsigned char *)n) break;
        b->size += sizeof(tep_shim_blk) + n->size;
        b->next = n->next;
        if (g_tail == n) g_tail = b;
    }
}

TEPTRIS_SHIM_WEAK void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    if (n == 0) {
        free(p);
        return NULL;
    }
    tep_shim_blk *b = (tep_shim_blk *)p - 1;
    if (n <= (size_t)-1 - TEP_SHIM_ALIGN - sizeof(tep_shim_blk)) {
        size_t payload = (n + TEP_SHIM_ALIGN - 1u) & ~(size_t)(TEP_SHIM_ALIGN - 1u);
        if (b->size >= payload) {
            block_split(b, payload);
            return p;
        }
    }
    void *np = malloc(n);
    if (!np) return NULL;
    size_t copy = b->size < n ? b->size : n;
    memcpy(np, p, copy);
    free(p);
    return np;
}

TEPTRIS_SHIM_WEAK void *calloc(size_t n, size_t sz) {
    if (sz && n > (size_t)-1 / sz) return NULL;
    size_t total = n * sz;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}
#endif /* TEPTRIS_SHIM_RUST_ALLOC */

#ifndef TEPTRIS_SHIM_RUST_ALLOC
/* debug: walk the block list; returns 0 when the chain tiles the heap */
TEPTRIS_SHIM_WEAK int teptris_shim_check_heap(void) {
    unsigned char *expect = NULL;
    tep_shim_blk *last = NULL;
    int i = 0;
    for (tep_shim_blk *b = g_head; b; b = b->next, i++) {
        if (expect && (unsigned char *)b != expect) return 1000 + i;
        if (b->size & (TEP_SHIM_ALIGN - 1u)) return 2000 + i;
        if ((unsigned char *)(b + 1) + b->size > g_brk) return 3000 + i;
        expect = (unsigned char *)(b + 1) + b->size;
        last = b;
    }
    if (last != g_tail) return 4000;
    if (last && expect != g_brk) return 5000;
    if (!last && g_head != NULL) return 6000;
    return 0;
}
#endif

TEPTRIS_SHIM_WEAK void abort(void) { __builtin_trap(); }

TEPTRIS_SHIM_WEAK void teptris_shim_assert_fail(const char *expr, const char *file,
                                                int line) {
    (void)expr;
    (void)file;
    (void)line;
    abort();
}

/* ------------------------------------------------------------------ */
/* string                                                              */

TEPTRIS_SHIM_WEAK void *memcpy(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    while (n--) *dd++ = *ss++;
    return d;
}

TEPTRIS_SHIM_WEAK void *memmove(void *d, const void *s, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    const unsigned char *ss = (const unsigned char *)s;
    if (dd < ss) {
        while (n--) *dd++ = *ss++;
    } else if (dd > ss) {
        dd += n;
        ss += n;
        while (n--) *--dd = *--ss;
    }
    return d;
}

TEPTRIS_SHIM_WEAK void *memset(void *d, int c, size_t n) {
    unsigned char *dd = (unsigned char *)d;
    while (n--) *dd++ = (unsigned char)c;
    return d;
}

TEPTRIS_SHIM_WEAK int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    for (; n; n--, pa++, pb++) {
        if (*pa != *pb) return *pa < *pb ? -1 : 1;
    }
    return 0;
}

TEPTRIS_SHIM_WEAK void *memchr(const void *s, int c, size_t n) {
    const unsigned char *p = (const unsigned char *)s;
    for (; n; n--, p++) {
        if (*p == (unsigned char)c) return (void *)p;
    }
    return NULL;
}

TEPTRIS_SHIM_WEAK size_t strlen(const char *s) {
    const char *p = s;
    while (*p) p++;
    return (size_t)(p - s);
}

TEPTRIS_SHIM_WEAK char *strcpy(char *d, const char *s) {
    char *r = d;
    while ((*d++ = *s++)) {}
    return r;
}

TEPTRIS_SHIM_WEAK char *strncpy(char *d, const char *s, size_t n) {
    char *r = d;
    while (n && *s) {
        *d++ = *s++;
        n--;
    }
    while (n--) *d++ = '\0';
    return r;
}

TEPTRIS_SHIM_WEAK char *strcat(char *d, const char *s) {
    char *r = d;
    while (*d) d++;
    while ((*d++ = *s++)) {}
    return r;
}

TEPTRIS_SHIM_WEAK int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

TEPTRIS_SHIM_WEAK int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        if (*a != *b) return (unsigned char)*a - (unsigned char)*b;
        if (!*a) break;
    }
    return 0;
}

TEPTRIS_SHIM_WEAK char *strchr(const char *s, int c) {
    for (;; s++) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return NULL;
    }
}

TEPTRIS_SHIM_WEAK char *strchrnul(const char *s, int c) {
    for (;; s++) {
        if (*s == (char)c || !*s) return (char *)s;
    }
}

TEPTRIS_SHIM_WEAK char *strrchr(const char *s, int c) {
    const char *last = NULL;
    for (;; s++) {
        if (*s == (char)c) last = s;
        if (!*s) return (char *)last;
    }
}

TEPTRIS_SHIM_WEAK char *strstr(const char *h, const char *n) {
    if (!*n) return (char *)h;
    for (; *h; h++) {
        const char *a = h;
        const char *b = n;
        while (*a && *b && *a == *b) {
            a++;
            b++;
        }
        if (!*b) return (char *)h;
    }
    return NULL;
}

static char lc(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c;
}

TEPTRIS_SHIM_WEAK int strcasecmp(const char *a, const char *b) {
    while (*a && lc((unsigned char)*a) == lc((unsigned char)*b)) {
        a++;
        b++;
    }
    return (unsigned char)lc((unsigned char)*a) - (unsigned char)lc((unsigned char)*b);
}

TEPTRIS_SHIM_WEAK int strncasecmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        int d = (unsigned char)lc((unsigned char)*a) - (unsigned char)lc((unsigned char)*b);
        if (d) return d;
        if (!*a) break;
    }
    return 0;
}

TEPTRIS_SHIM_WEAK char *strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

TEPTRIS_SHIM_WEAK char *strndup(const char *s, size_t n) {
    size_t l = 0;
    while (l < n && s[l]) l++;
    char *p = (char *)malloc(l + 1);
    if (p) {
        memcpy(p, s, l);
        p[l] = '\0';
    }
    return p;
}

TEPTRIS_SHIM_WEAK char *strpbrk(const char *s, const char *accept) {
    for (; *s; s++) {
        for (const char *a = accept; *a; a++) {
            if (*s == *a) return (char *)s;
        }
    }
    return NULL;
}

TEPTRIS_SHIM_WEAK size_t strspn(const char *s, const char *accept) {
    size_t n = 0;
    for (; *s; s++, n++) {
        int found = 0;
        for (const char *a = accept; *a; a++) {
            if (*s == *a) {
                found = 1;
                break;
            }
        }
        if (!found) break;
    }
    return n;
}

TEPTRIS_SHIM_WEAK size_t strcspn(const char *s, const char *reject) {
    size_t n = 0;
    for (; *s; s++, n++) {
        for (const char *r = reject; *r; r++) {
            if (*s == *r) return n;
        }
    }
    return n;
}

static char *g_strtok_save = NULL;

TEPTRIS_SHIM_WEAK char *strtok_r(char *s, const char *delim, char **save) {
    char *p = s ? s : *save;
    if (!p) return NULL;
    while (*p && strchr(delim, *p)) p++;
    if (!*p) {
        *save = NULL;
        return NULL;
    }
    char *tok = p;
    while (*p && !strchr(delim, *p)) p++;
    if (*p) {
        *p = '\0';
        *save = p + 1;
    } else {
        *save = NULL;
    }
    return tok;
}

TEPTRIS_SHIM_WEAK char *strtok(char *s, const char *delim) {
    return strtok_r(s, delim, &g_strtok_save);
}

/* ------------------------------------------------------------------ */
/* stdlib                                                              */

TEPTRIS_SHIM_WEAK int errno = 0;

TEPTRIS_SHIM_WEAK char *getenv(const char *name) {
    (void)name;
    return NULL;
}

static int shim_digit(int c, int base) {
    int d;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
    else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
    else return -1;
    return d < base ? d : -1;
}

/* Scan an optionally signed integer. Returns 1 when a digit was
 * consumed (endptr set past it), 0 when not (endptr = nptr, per C).
 * *overflow marks a magnitude past ULLONG_MAX; *mag then holds the
 * last value before overflow and callers clamp. */
static int shim_int_scan(const char *s, char **end, int base, int *neg,
                         unsigned long long *mag, int *overflow) {
    *neg = 0;
    *mag = 0;
    *overflow = 0;
    const char *nptr = s;
    if (base != 0 && (base < 2 || base > 36)) {
        if (end) *end = (char *)s;
        errno = EINVAL;
        return 0;
    }
    while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
    if (*s == '+' || *s == '-') {
        *neg = (*s == '-');
        s++;
    }
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (shim_digit((unsigned char)s[2], 16) >= 0) {
            s += 2;
            base = 16;
        } else if (base == 0) {
            base = 8; /* "0x" with no hex digit: the subject is "0" */
        }
    }
    if (base == 0) base = (*s == '0') ? 8 : 10;
    const char *digits = s;
    while (1) {
        int d = shim_digit((unsigned char)*s, base);
        if (d < 0) break;
        if (*mag > (0xffffffffffffffffULL - (unsigned)d) / (unsigned)base) {
            *overflow = 1;
        } else {
            *mag = *mag * (unsigned)base + (unsigned)d;
        }
        s++;
    }
    if (s == digits) {
        if (end) *end = (char *)nptr;
        return 0;
    }
    if (end) *end = (char *)s;
    return 1;
}

TEPTRIS_SHIM_WEAK long long strtoll(const char *s, char **end, int base) {
    int neg, ov;
    unsigned long long mag;
    if (!shim_int_scan(s, end, base, &neg, &mag, &ov)) return 0;
    if (neg) {
        if (ov || mag > 9223372036854775808ULL) {
            errno = ERANGE;
            return (-9223372036854775807LL - 1);
        }
        return (long long)(0ULL - mag);
    }
    if (ov || mag > 9223372036854775807ULL) {
        errno = ERANGE;
        return 9223372036854775807LL;
    }
    return (long long)mag;
}

TEPTRIS_SHIM_WEAK unsigned long long strtoull(const char *s, char **end, int base) {
    int neg, ov;
    unsigned long long mag;
    if (!shim_int_scan(s, end, base, &neg, &mag, &ov)) return 0;
    if (ov) {
        errno = ERANGE;
        return 0xffffffffffffffffULL;
    }
    return neg ? (0ULL - mag) : mag;
}

/* wasm32: long is 32 bits, long long is 64. */
TEPTRIS_SHIM_WEAK long strtol(const char *s, char **end, int base) {
    int neg, ov;
    unsigned long long mag;
    if (!shim_int_scan(s, end, base, &neg, &mag, &ov)) return 0;
    if (neg) {
        if (ov || mag > 2147483648ULL) {
            errno = ERANGE;
            return (-2147483647L - 1);
        }
        return (long)(0UL - (unsigned long)mag);
    }
    if (ov || mag > 2147483647ULL) {
        errno = ERANGE;
        return 2147483647L;
    }
    return (long)mag;
}

TEPTRIS_SHIM_WEAK unsigned long strtoul(const char *s, char **end, int base) {
    int neg, ov;
    unsigned long long mag;
    if (!shim_int_scan(s, end, base, &neg, &mag, &ov)) return 0;
    if (ov || mag > 0xffffffffULL) {
        errno = ERANGE;
        return 0xffffffffUL;
    }
    unsigned long v = (unsigned long)mag;
    return neg ? (0UL - v) : v;
}

TEPTRIS_SHIM_WEAK int atoi(const char *s) { return (int)strtol(s, NULL, 10); }
TEPTRIS_SHIM_WEAK long atol(const char *s) { return strtol(s, NULL, 10); }
TEPTRIS_SHIM_WEAK double atof(const char *s) { return strtod(s, NULL); }

/* Decimal -> double. The engine's TOML float path is ryu s2d (correctly
 * rounded) and only falls back to strtod for >17 significant digits or
 * 5+ digit exponents; schema JSON integers use the ryu path too. */
TEPTRIS_SHIM_WEAK double strtod(const char *s, char **end) {
    const char *nptr = s;
    while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
    int neg = 0;
    if (*s == '+' || *s == '-') neg = (*s == '-'), s++;
    double v = 0.0;
    int any = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10.0 + (*s - '0');
        s++;
        any = 1;
    }
    if (*s == '.') {
        const char *dot = s;
        s++;
        double frac = 1.0;
        while (*s >= '0' && *s <= '9') {
            frac /= 10.0;
            v += (*s - '0') * frac;
            s++;
            any = 1;
        }
        if (!any) s = dot; /* "." with no digits anywhere: no conversion */
    }
    if (any && (*s == 'e' || *s == 'E')) {
        const char *save = s;
        s++;
        int eneg = 0;
        if (*s == '+' || *s == '-') eneg = (*s == '-'), s++;
        if (*s >= '0' && *s <= '9') {
            int e = 0;
            int eoverflow = 0;
            while (*s >= '0' && *s <= '9') {
                if (e < 100000) e = e * 10 + (*s - '0');
                else eoverflow = 1;
                s++;
            }
            if (eoverflow || e > 400) {
                /* past the double range in either direction */
                v = (eneg || v == 0.0) ? 0.0 : INFINITY;
            } else {
                double mul = 1.0;
                while (e--) mul *= 10.0;
                v = eneg ? v / mul : v * mul;
            }
        } else {
            s = save;
        }
    }
    if (end) *end = (char *)(any ? s : nptr);
    return neg ? -v : v;
}

TEPTRIS_SHIM_WEAK float strtof(const char *s, char **end) {
    return (float)strtod(s, end);
}

TEPTRIS_SHIM_WEAK int abs(int x) { return x < 0 ? -x : x; }
TEPTRIS_SHIM_WEAK long labs(long x) { return x < 0 ? -x : x; }

static unsigned long g_rand = 1;
TEPTRIS_SHIM_WEAK void srand(unsigned seed) { g_rand = seed; }
TEPTRIS_SHIM_WEAK int rand(void) {
    g_rand = g_rand * 1103515245u + 12345u;
    return (int)((g_rand >> 16) & 0x7fffu);
}

/* Heapsort: in-place, no allocation (an edit list can be large; the
 * O(n^2) insertion sort is the wrong shape here). */
static void sift_down(char *a, size_t start, size_t end, size_t sz,
                      int (*cmp)(const void *, const void *)) {
    size_t root = start;
    while (2 * root + 1 <= end) {
        size_t child = 2 * root + 1;
        if (child + 1 <= end && cmp(a + child * sz, a + (child + 1) * sz) < 0) child++;
        if (cmp(a + root * sz, a + child * sz) < 0) {
            char *x = a + root * sz;
            char *y = a + child * sz;
            for (size_t i = 0; i < sz; i++) {
                char t = x[i];
                x[i] = y[i];
                y[i] = t;
            }
            root = child;
        } else {
            return;
        }
    }
}

TEPTRIS_SHIM_WEAK void qsort(void *base, size_t n, size_t sz,
                             int (*cmp)(const void *, const void *)) {
    if (n < 2 || sz == 0) return;
    char *a = (char *)base;
    for (size_t start = n / 2; start-- > 0;) sift_down(a, start, n - 1, sz, cmp);
    for (size_t end = n - 1; end > 0; end--) {
        char *x = a;
        char *y = a + end * sz;
        for (size_t i = 0; i < sz; i++) {
            char t = x[i];
            x[i] = y[i];
            y[i] = t;
        }
        sift_down(a, 0, end - 1, sz, cmp);
    }
}

TEPTRIS_SHIM_WEAK void *bsearch(const void *key, const void *base, size_t n, size_t sz,
                                int (*cmp)(const void *, const void *)) {
    const char *a = (const char *)base;
    while (n) {
        size_t mid = n / 2;
        const void *p = a + mid * sz;
        int c = cmp(key, p);
        if (c == 0) return (void *)p;
        if (c < 0) {
            n = mid;
        } else {
            a = (const char *)p + sz;
            n -= mid + 1;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* math predicates                                                     */

TEPTRIS_SHIM_WEAK int isnan(double x) { return x != x; }
TEPTRIS_SHIM_WEAK int isinf(double x) { return __builtin_isinf(x); }
TEPTRIS_SHIM_WEAK int isfinite(double x) { return __builtin_isfinite(x); }
TEPTRIS_SHIM_WEAK int signbit(double x) { return __builtin_signbit(x); }
TEPTRIS_SHIM_WEAK double fabs(double x) { return __builtin_fabs(x); }
TEPTRIS_SHIM_WEAK double floor(double x) { return __builtin_floor(x); }
TEPTRIS_SHIM_WEAK double ceil(double x) { return __builtin_ceil(x); }

/* ------------------------------------------------------------------ */
/* printf core (bounded: the verbs the engine's diagnostics use)       */

typedef struct outbuf {
    char *p;
    size_t left;
    int overflow;
    size_t count; /* would-be length, like ISO C *printf */
} outbuf;

static void ob_putc(outbuf *ob, char c) {
    ob->count++;
    if (ob->left > 1) {
        *ob->p++ = c;
        ob->left--;
    } else if (ob->left == 1) {
        *ob->p = '\0';
        ob->left = 0;
        ob->overflow = 1;
    }
}

static void ob_puts_n(outbuf *ob, const char *s, size_t n) {
    while (n--) ob_putc(ob, *s++);
}

static void ob_pad(outbuf *ob, char c, int n) {
    while (n-- > 0) ob_putc(ob, c);
}

static void emit_uchar(outbuf *ob, const char *pref, int zero_pad, int width,
                       int precision, int upper, unsigned long long v, unsigned base) {
    char digits[64];
    const char *ds = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    if (v == 0) {
        digits[n++] = '0';
    } else {
        while (v) {
            digits[n++] = ds[v % base];
            v /= base;
        }
    }
    while (precision > n) digits[n++] = '0';
    int total = n + (pref[0] ? 2 : 0);
    int pad = width > total ? width - total : 0;
    if (!zero_pad) ob_pad(ob, ' ', pad);
    if (pref[0]) {
        ob_putc(ob, '0');
        ob_putc(ob, pref[0]);
    }
    if (zero_pad) ob_pad(ob, '0', pad);
    while (n--) ob_putc(ob, digits[n]);
}

static void emit_int(outbuf *ob, char sign, int zero_pad, int width, int precision,
                     unsigned long long mag, int neg) {
    char digits[24];
    int n = 0;
    if (mag == 0) digits[n++] = '0';
    while (mag) {
        digits[n++] = (char)('0' + (mag % 10));
        mag /= 10;
    }
    while (precision > n) digits[n++] = '0';
    if (neg && precision > 0) sign = '-';
    int total = n + (sign ? 1 : 0);
    int pad = width > total ? width - total : 0;
    if (!zero_pad) ob_pad(ob, ' ', pad);
    if (sign) ob_putc(ob, sign);
    if (zero_pad) ob_pad(ob, '0', pad);
    while (n--) ob_putc(ob, digits[n]);
}

/* Fixed-point %f path (the engine spells diagnostics, not floats, so
 * only simple magnitudes reach it; %e/%g ride it too). */
static void emit_double(outbuf *ob, double v, int width, int precision, int alt) {
    char tmp[360];
    size_t used = 0;
    if (isnan(v)) {
        memcpy(tmp, signbit(v) ? "-nan" : "nan", 4);
        used = 3 + (signbit(v) ? 1 : 0);
    } else if (isinf(v)) {
        if (signbit(v)) {
            memcpy(tmp, "-inf", 4);
            used = 4;
        } else {
            memcpy(tmp, "inf", 3);
            used = 3;
        }
    } else {
        int neg = signbit(v);
        if (neg) v = -v;
        double scale = 1.0;
        for (int i = 0; i < precision; i++) scale *= 10.0;
        double r = v * scale;
        double ip = floor(r + 0.5);
        unsigned long long i0 = (unsigned long long)ip;
        char digs[340];
        int dn = 0;
        if (i0 == 0) digs[dn++] = '0';
        while (i0) {
            digs[dn++] = (char)('0' + (i0 % 10));
            i0 /= 10;
        }
        if (neg) tmp[used++] = '-';
        if (dn <= precision) {
            tmp[used++] = '0';
        } else {
            for (int i = dn - 1; i >= precision; i--) tmp[used++] = digs[i];
        }
        if (precision > 0 || alt) tmp[used++] = '.';
        for (int i = precision - 1; i >= 0; i--) tmp[used++] = digs[i];
        tmp[used] = '\0';
    }
    int len = (int)used;
    int pad = width > len ? width - len : 0;
    ob_pad(ob, ' ', pad);
    ob_puts_n(ob, tmp, (size_t)len);
}

static int format_one(outbuf *ob, const char **fmtp, va_list *ap) {
    const char *f = *fmtp;
    int minus = 0, plus = 0, space = 0, alt = 0, zero = 0;
    while (1) {
        if (*f == '-') minus = 1;
        else if (*f == '+') plus = 1;
        else if (*f == ' ') space = 1;
        else if (*f == '#') alt = 1;
        else if (*f == '0') zero = 1;
        else break;
        f++;
    }
    int width = -1, precision = -1;
    if (*f == '*') {
        width = va_arg(*ap, int);
        f++;
    } else {
        while (*f >= '0' && *f <= '9') width = (width < 0 ? 0 : width) * 10 + (*f++ - '0');
    }
    if (*f == '.') {
        f++;
        precision = 0;
        if (*f == '*') {
            precision = va_arg(*ap, int);
            f++;
        } else {
            while (*f >= '0' && *f <= '9') precision = precision * 10 + (*f++ - '0');
        }
    }
    int lmod = 0; /* 1 = l, 2 = ll, 3 = z, 4 = h */
    for (;; f++) {
        if (*f == 'l') lmod = lmod == 1 ? 2 : 1;
        else if (*f == 'z') lmod = 3;
        else if (*f == 'h') lmod = 4;
        else break;
    }
    char conv = *f;
    if (!conv) {
        *fmtp = f;
        return -1;
    }
    *fmtp = f + 1;
    char sign = 0;
    int zero_pad = zero && !minus && width > 0;
    switch (conv) {
        case 'd':
        case 'i': {
            long long v = lmod == 2   ? (long long)va_arg(*ap, long long)
                          : lmod == 1 ? (long long)va_arg(*ap, long)
                          : lmod == 3 ? (long long)va_arg(*ap, size_t)
                                      : (long long)va_arg(*ap, int);
            int neg = v < 0;
            unsigned long long mag =
                neg ? (unsigned long long)(-(v + 1)) + 1u : (unsigned long long)v;
            if (plus && !neg) sign = '+';
            else if (space && !neg) sign = ' ';
            else if (neg) sign = '-';
            emit_int(ob, sign, zero_pad, width, precision, mag, neg);
            break;
        }
        case 'u':
        case 'o':
        case 'x':
        case 'X': {
            unsigned long long v = lmod == 2   ? va_arg(*ap, unsigned long long)
                                   : lmod == 1 ? va_arg(*ap, unsigned long)
                                   : lmod == 3 ? va_arg(*ap, size_t)
                                               : (unsigned int)va_arg(*ap, unsigned int);
            if (conv == 'u') {
                emit_int(ob, 0, zero_pad, width, precision, v, 0);
            } else if (conv == 'o') {
                emit_uchar(ob, alt ? "0" : "", zero_pad, width, precision, 0, v, 8);
            } else {
                emit_uchar(ob, (alt && v) ? "x" : "", zero_pad, width, precision,
                           conv == 'X', v, 16);
            }
            break;
        }
        case 'c':
            ob_pad(ob, ' ', width > 1 ? width - 1 : 0);
            ob_putc(ob, (char)va_arg(*ap, int));
            break;
        case 's': {
            const char *s = va_arg(*ap, const char *);
            if (!s) s = "(null)";
            size_t len = strlen(s);
            if (precision >= 0 && (size_t)precision < len) len = (size_t)precision;
            int pad = width > (int)len ? width - (int)len : 0;
            if (!minus) ob_pad(ob, ' ', pad);
            ob_puts_n(ob, s, len);
            if (minus) ob_pad(ob, ' ', pad);
            break;
        }
        case 'p': {
            void *p = va_arg(*ap, void *);
            ob_putc(ob, '0');
            ob_putc(ob, 'x');
            emit_uchar(ob, "", 0, 0, -1, 0, (unsigned long long)(uintptr_t)p, 16);
            break;
        }
        case 'f':
        case 'F':
        case 'e':
        case 'E':
        case 'g':
        case 'G': {
            double v = va_arg(*ap, double);
            if (plus && !signbit(v) && !isnan(v)) sign = '+';
            if (sign) ob_putc(ob, sign);
            (void)minus;
            emit_double(ob, v, width, precision < 0 ? 6 : precision, alt);
            break;
        }
        case '%':
            ob_putc(ob, '%');
            break;
        default:
            ob_putc(ob, '%');
            ob_putc(ob, conv);
            break;
    }
    return 0;
}

static int vsnprintf_core(char *out, size_t n, const char *fmt, va_list ap) {
    outbuf ob;
    ob.p = out;
    ob.left = n ? n : 1;
    ob.overflow = 0;
    ob.count = 0;
    if (n) *out = '\0';
    const char *f = fmt;
    while (*f) {
        if (*f != '%') {
            ob_putc(&ob, *f++);
            continue;
        }
        f++;
        if (*f == '%') {
            ob_putc(&ob, '%');
            f++;
            continue;
        }
        if (format_one(&ob, &f, &ap) < 0) break;
    }
    if (!ob.overflow && n) *ob.p = '\0';
    return (int)ob.count;
}

TEPTRIS_SHIM_WEAK int vsnprintf(char *out, size_t n, const char *fmt, va_list ap) {
    return vsnprintf_core(out, n, fmt, ap);
}

TEPTRIS_SHIM_WEAK int snprintf(char *out, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf_core(out, n, fmt, ap);
    va_end(ap);
    return r;
}

TEPTRIS_SHIM_WEAK int vsprintf(char *out, const char *fmt, va_list ap) {
    return vsnprintf_core(out, (size_t)-1 / 2, fmt, ap);
}

TEPTRIS_SHIM_WEAK int sprintf(char *out, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf_core(out, (size_t)-1 / 2, fmt, ap);
    va_end(ap);
    return r;
}

/* Streams: the wasm module has no OS file system or console. Writes
 * are discarded; reads fail cleanly. */
static int dummy_file[4];
TEPTRIS_SHIM_WEAK FILE *stdin = (FILE *)&dummy_file[0];
TEPTRIS_SHIM_WEAK FILE *stdout = (FILE *)&dummy_file[1];
TEPTRIS_SHIM_WEAK FILE *stderr = (FILE *)&dummy_file[2];

TEPTRIS_SHIM_WEAK int printf(const char *fmt, ...) {
    (void)fmt;
    return 0;
}
TEPTRIS_SHIM_WEAK int fprintf(FILE *f, const char *fmt, ...) {
    (void)f;
    (void)fmt;
    return 0;
}
TEPTRIS_SHIM_WEAK int puts(const char *s) {
    (void)s;
    return 0;
}
TEPTRIS_SHIM_WEAK int fflush(FILE *f) {
    (void)f;
    return 0;
}
TEPTRIS_SHIM_WEAK FILE *fopen(const char *path, const char *mode) {
    (void)path;
    (void)mode;
    return NULL;
}
TEPTRIS_SHIM_WEAK size_t fread(void *p, size_t sz, size_t n, FILE *f) {
    (void)p;
    (void)sz;
    (void)n;
    (void)f;
    return 0;
}
TEPTRIS_SHIM_WEAK size_t fwrite(const void *p, size_t sz, size_t n, FILE *f) {
    (void)p;
    (void)f;
    return sz * n;
}
TEPTRIS_SHIM_WEAK int fclose(FILE *f) {
    (void)f;
    return -1;
}
TEPTRIS_SHIM_WEAK int fseek(FILE *f, long off, int whence) {
    (void)f;
    (void)off;
    (void)whence;
    return -1;
}
TEPTRIS_SHIM_WEAK long ftell(FILE *f) {
    (void)f;
    return -1;
}
TEPTRIS_SHIM_WEAK int feof(FILE *f) {
    (void)f;
    return 1;
}
TEPTRIS_SHIM_WEAK char *fgets(char *s, int n, FILE *f) {
    (void)s;
    (void)n;
    (void)f;
    return NULL;
}
