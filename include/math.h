#ifndef _MATH_H
#define _MATH_H

#define M_E        2.71828182845904523536
#define M_LOG2E    1.44269504088896340736
#define M_LOG10E   0.43429448190325182765
#define M_LN2      0.69314718055994530942
#define M_LN10     2.30258509299404568402
#define M_PI       3.14159265358979323846
#define M_PI_2     1.57079632679489661923
#define M_PI_4     0.78539816339744830962
#define M_1_PI     0.31830988618379067154
#define M_2_PI     0.63661977236758134308
#define M_2_SQRTPI 1.12837916709551257390
#define M_SQRT2    1.41421356237309504880
#define M_SQRT1_2  0.70710678118654752440

#define HUGE_VAL   (__builtin_huge_val())
#define HUGE_VALF  (__builtin_huge_valf())
#define HUGE_VALL  (__builtin_huge_vall())
#define INFINITY   (__builtin_inff())
#define NAN        (__builtin_nanf(""))

#define isnan(x)    __builtin_isnan(x)
#define isinf(x)    __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x)  __builtin_signbit(x)

#ifdef __cplusplus
extern "C" {
#endif

double acos(double x);
double asin(double x);
double atan(double x);
double atan2(double y, double x);
double cos(double x);
double sin(double x);
double tan(double x);
double cosh(double x);
double sinh(double x);
double tanh(double x);
double exp(double x);
double frexp(double x, int *exp);
double ldexp(double x, int exp);
long double ldexpl(long double x, int exp);
double log(double x);
double log10(double x);
double modf(double x, double *iptr);
double pow(double x, double y);
double sqrt(double x);
double ceil(double x);
double fabs(double x);
double floor(double x);
double fmod(double x, double y);
double round(double x);
double trunc(double x);
void sincos(double x, double *sin_out, double *cos_out);
double nearbyint(double x);
double log2(double x);
double expm1(double x);
double asinh(double x);
double acosh(double x);
double atanh(double x);
double erf(double x);
double erfc(double x);
double tgamma(double x);
double lgamma(double x);

float sinf(float x);
float cosf(float x);
void sincosf(float x, float *sin_out, float *cos_out);
float tanf(float x);
float sqrtf(float x);
float fabsf(float x);
float atanf(float x);
float hypotf(float x, float y);
float floorf(float x);
float ceilf(float x);
float expf(float x);
float logf(float x);
float powf(float x, float y);

double hypot(double x, double y);
double copysign(double x, double y);
float copysignf(float x, float y);
double scalbn(double x, int n);
float scalbnf(float x, int n);
double log1p(double x);
float log1pf(float x);
double cbrt(double x);
float cbrtf(float x);
double fmin(double x, double y);
float fminf(float x, float y);
double fmax(double x, double y);
float fmaxf(float x, float y);

float atan2f(float y, float x);
float asinf(float x);
float acosf(float x);
float fmodf(float x, float y);
float roundf(float x);
float truncf(float x);
float log10f(float x);
float log2f(float x);
float ldexpf(float x, int exp);
float frexpf(float x, int *exp);

long lround(double x);
long lroundf(float x);
long long llround(double x);
long long llroundf(float x);
long lrint(double x);
long lrintf(float x);
long long llrint(double x);
long long llrintf(float x);

#ifdef __cplusplus
}
#endif

#endif
