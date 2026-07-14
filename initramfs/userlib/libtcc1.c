/* libtcc1.c — minimal TCC runtime library for Solum OS.
 *
 * Provides the helper functions that tcc-generated code may call.
 * Most are empty stubs; only __ashldi3/__ashrdi3/etc. are needed
 * if the code uses 64-bit shifts on 32-bit targets (not needed on
 * x86_64, but we include them for completeness). */

/* On x86_64, most arithmetic helpers are native. We provide stubs
 * for the ones tcc may reference. */

/* Empty __ashldi3/__ashrdi3/__lshrdi3 not needed on x86_64 but
 * included in case tcc references them. */
#ifdef __i386__
long long __ashldi3(long long a, int b) {
    return a << b;
}
long long __ashrdi3(long long a, int b) {
    return a >> b;
}
long long __lshrdi3(long long a, int b) {
    return (unsigned long long)a >> b;
}
#endif

/* __divdi3/__moddi3 — 64-bit divide/modulo. On x86_64 these are
 * native, but tcc may still reference them. */
long long __divdi3(long long a, long long b) {
    return a / b;
}
long long __moddi3(long long a, long long b) {
    return a % b;
}
unsigned long long __udivdi3(unsigned long long a, unsigned long long b) {
    return a / b;
}
unsigned long long __umoddi3(unsigned long long a, unsigned long long b) {
    return a % b;
}

/* __floatundisf/__floatundidf — unsigned int to float/double. */
float __floatundisf(unsigned long long a) {
    return (float)a;
}
double __floatundidf(unsigned long long a) {
    return (double)a;
}

/* __fixunssfdi/__fixunsdfdi — float/double to unsigned int. */
unsigned long long __fixunssfdi(float a) {
    return (unsigned long long)a;
}
unsigned long long __fixunsdfdi(double a) {
    return (unsigned long long)a;
}

/* __negdi2 — negate a 64-bit integer. */
long long __negdi2(long long a) {
    return -a;
}

/* __cmpdi2 — compare two 64-bit integers. */
int __cmpdi2(long long a, long long b) {
    if (a < b) return 0;
    if (a > b) return 2;
    return 1;
}

/* __ucmpdi2 — compare two unsigned 64-bit integers. */
int __ucmpdi2(unsigned long long a, unsigned long long b) {
    if (a < b) return 0;
    if (a > b) return 2;
    return 1;
}
