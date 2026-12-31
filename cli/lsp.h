#ifndef TEPTRIS_LSP_H
#define TEPTRIS_LSP_H

/* `teptris lsp` — the stdio JSON-RPC 2.0 language server (issue #278).
 * Internal to the CLI; no public ABI. */

#ifdef __cplusplus
extern "C" {
#endif

/* Run the language server over stdin/stdout. Returns the process exit
 * code: 0 after a clean shutdown + exit, 1 when exit arrived without
 * shutdown (LSP convention), 2 on a usage or unusable-schema error. */
int teptris_lsp_main(int argc, char** argv);

#ifdef __cplusplus
}
#endif

#endif /* TEPTRIS_LSP_H */
