#ifndef TEPTRIS_CLI_COMMON_H
#define TEPTRIS_CLI_COMMON_H

/* Helpers shared by the CLI commands (main.c) and the LSP server
 * (lsp.c). Internal to the CLI; no public ABI. */

#include "teptris/teptris.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Natural JSON of one node, rendered through the engine emitter: the
 * node is rebuilt under the fixed wrapper key "v" and the wrapper is
 * stripped from the result. *buf is malloc'd; caller frees. */
teptris_status teptris_cli_emit_node_json_natural(const teptris_node* node, char** buf,
                                                  size_t* len);

#ifdef __cplusplus
}
#endif

#endif /* TEPTRIS_CLI_COMMON_H */
