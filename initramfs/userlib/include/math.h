/* math.h — mathematics */
#ifndef _MATH_H
#define _MATH_H

#ifdef __cplusplus
extern "C" {
#endif

#define M_PI    3.14159265358979323846
#define M_E     2.71828182845904523536
#define M_SQRT2 1.41421356237309504880

#define HUGE_VAL    (__builtin_huge_val())
#define INFINITY    (__builtin_inff())
#define NAN         (__builtin_nanf(""))

double sin(double x);
double cos(double x);
double tan(double x);
double sqrt(double x);
double pow(double x, double y);
double exp(double x);
double log(double x);
double log10(double x);
double floor(double x);
double ceil(double x);
double fabs(double x);
double fmod(double x, double y);
double atan2(double y, double x);

#ifdef __cplusplus
}
#endif

#endif /* _MATH_H */

/* Long double versions (alias to double for now). */
#define ldexpl(x, e)  (__builtin_scalbn(x, e))
#define ldexp(x, e)   (__builtin_scalbn(x, e))
