#pragma once
// sinf, cosf, expf, logf, powf: libc/mathf.c, the same results as glibc. The others are WebAssembly instructions or
// computed in double precision (some by JavaScript's Math, see mapview.js) and rounded, also as glibc does
#ifdef __cplusplus
extern "C" {
#endif
float sinf(float x);
float cosf(float x);
float expf(float x);
float logf(float x);
float powf(float x, float y);
float log10f(float x);
float atan2f(float y, float x);
float asinf(float x);
float acosf(float x);
float atanf(float x);
float tanf(float x);
float hypotf(float x, float y);
float fmodf(float x, float y);
float remainderf(float x, float y);
float fminf(float x, float y);
float fmaxf(float x, float y);
float roundf(float x);
long lroundf(float x);
float sqrtf(float x);
float fabsf(float x);
float floorf(float x);
float ceilf(float x);
float truncf(float x);
double sqrt(double x);
double fabs(double x);
double floor(double x);
double ceil(double x);
#ifdef __cplusplus
}
#endif
#define M_PI 3.14159265358979323846
#define NAN (__builtin_nanf(""))
#define INFINITY (__builtin_inff())
#define isnan(x) __builtin_isnan(x)
#define isfinite(x) __builtin_isfinite(x)
#define isinf(x) __builtin_isinf(x)
