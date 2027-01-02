/* wasm freestanding shim: stdio.h (formatted output into caller
 * buffers; the wasm module has no filesystem, so fopen fails cleanly
 * and stream writes are discarded). */
#ifndef TEPTRIS_WASM_SHIM_STDIO_H
#define TEPTRIS_WASM_SHIM_STDIO_H
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
typedef struct teptris_shim_FILE FILE;
extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
int snprintf(char *, size_t, const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list);
int sprintf(char *, const char *, ...);
int vsprintf(char *, const char *, va_list);
int printf(const char *, ...);
int fprintf(FILE *, const char *, ...);
int puts(const char *);
int fflush(FILE *);
FILE *fopen(const char *, const char *);
size_t fread(void *, size_t, size_t, FILE *);
size_t fwrite(const void *, size_t, size_t, FILE *);
int fclose(FILE *);
int fseek(FILE *, long, int);
long ftell(FILE *);
int feof(FILE *);
char *fgets(char *, int, FILE *);
#endif
