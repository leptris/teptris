/* wasm freestanding shim: assert (teptris#288).
 * The engine's asserts abort through the wasm trap instruction; no
 * stdio, no message formatting — a failed assert is a link-time host
 * bug, not an input condition. */
#ifndef TEPTRIS_WASM_SHIM_ASSERT_H
#define TEPTRIS_WASM_SHIM_ASSERT_H
void teptris_shim_assert_fail(const char *expr, const char *file, int line);
#define assert(x) ((x) ? (void)0 : teptris_shim_assert_fail(#x, __FILE__, __LINE__))
#endif
