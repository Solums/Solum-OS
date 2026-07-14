/* libc/math.c — math stubs (use compiler builtins where possible) */
#include <math.h>

double sin(double x) { return __builtin_sin(x); }
double cos(double x) { return __builtin_cos(x); }
double tan(double x) { return __builtin_tan(x); }
double sqrt(double x) { return __builtin_sqrt(x); }
double pow(double x, double y) { return __builtin_pow(x, y); }
double exp(double x) { return __builtin_exp(x); }
double log(double x) { return __builtin_log(x); }
double log10(double x) { return __builtin_log10(x); }
double floor(double x) { return __builtin_floor(x); }
double ceil(double x) { return __builtin_ceil(x); }
double fabs(double x) { return __builtin_fabs(x); }
double fmod(double x, double y) { return __builtin_fmod(x, y); }
double atan2(double y, double x) { return __builtin_atan2(y, x); }
double scalbn(double x, int n) { return __builtin_scalbn(x, n); }
