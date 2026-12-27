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

#endif /* TEPTRIS_EDIT_SCAN_H */
