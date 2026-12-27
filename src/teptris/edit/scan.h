#ifndef TEPTRIS_EDIT_SCAN_H
#define TEPTRIS_EDIT_SCAN_H

#include <stddef.h>

/* Source-text scanning helpers shared by the format-preserving editor
 * (edit.c) and the source-map scanner (sourcemap.c). All functions work
 * on raw source bytes; "ws" is space/tab only. */

int edit_is_ws(char c);
const char *edit_skip_ws(const char *p, const char *end);

/* Match a full dotted path at p; returns the pointer past the path,
 * else NULL. Dots inside quotes do not split; components compare
 * textually (the source's quoting must match the path's spelling). */
const char *edit_match_path(const char *p, const char *end,
                            const char *path, size_t path_len);

/* The value span of a keyval line from p (past '='): absolute [start,
 * end) of the value bytes. *verified is set for string/inline spans
 * whose splice must be parse-verified. Returns 0, or -1 for a
 * malformed span. */
int edit_value_span(const char *p, const char *end,
                    const char **vstart, const char **vend, int *verified);

/* Split a target keypath at its LAST unquoted '.': the prefix is the
 * table path, the last component is the key written on the line. */
void edit_split_target(const char *keypath, size_t klen,
                       const char **prefix, size_t *prefix_len,
                       const char **last, size_t *last_len);

/* Raw textual comparison of an open [section] against a target's table
 * prefix. */
int edit_section_matches(const char *prefix, size_t prefix_len,
                         const char *sec, size_t sec_len);

/* Does the target keypath, after its trimmed section prefix, continue
 * the open section? */
int edit_strip_section_prefix(const char *keypath, size_t klen,
                              const char *sec, size_t sec_len,
                              const char **rest, size_t *rest_len);

/* ---------------------------------------------------- statement scanner --
 * One pass over a parse input yielding every top-level statement in
 * source order (stmts.c): the single scanner behind the source map
 * (sourcemap.c) and the concrete syntax tree (cst.c). Blank lines are
 * not statements — everything outside a statement's [start, end) is
 * trivia the CST copies verbatim. */
#include <stdint.h>

typedef struct edit_stmt {
    uint8_t kind;        /* teptris_span_kind: KEYVALUE / TABLE /
                          * TABLE_ARRAY / COMMENT */
    uint8_t is_aot;      /* TABLE_ARRAY header */
    size_t start;        /* [start, end): the statement's bytes */
    size_t end;
    size_t line;         /* 1-based line/column of `start` */
    size_t column;
    size_t key_start;    /* [key_start, key_end): header path text or the
                          * key text before '=' (trimmed) */
    size_t key_end;
    size_t value_start;  /* KEYVALUE: [value_start, value_end) */
    size_t value_end;
    size_t sec_start;    /* the open [section] path text; sec_len 0 = root */
    size_t sec_end;
    size_t line_start;   /* first byte of the statement's first line
                          * (indentation included) */
    size_t line_end;     /* just past the '\n' ending the statement's last
                          * line (or the input length) */
} edit_stmt;

/* Returns 0 to continue, nonzero to stop (the scan stops and returns
 * that value). */
typedef int (*edit_stmt_cb)(void *ctx, const edit_stmt *st);

/* Scan src[0, len) and report every statement through cb. Returns the
 * callback's stop value, or 0 when the input was consumed. */
int edit_scan_statements(const char *src, size_t len, edit_stmt_cb cb,
                         void *ctx);

#endif /* TEPTRIS_EDIT_SCAN_H */
