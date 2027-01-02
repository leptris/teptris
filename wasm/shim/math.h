/* wasm freestanding shim: math.h (the engine's float path is ryu; the
 * emitter only asks isnan/isinf). */
#ifndef TEPTRIS_WASM_SHIM_MATH_H
#define TEPTRIS_WASM_SHIM_MATH_H
#define HUGE_VAL (__builtin_huge_val())
#define NAN (__builtin_nan(""))
#define INFINITY (__builtin_inf())
#define M_PI 3.14159265358979323846
int isnan(double);
int isinf(double);
int signbit(double);
int isfinite(double);
double fabs(double);
double floor(double);
double ceil(double);
#endif
