/* Faz 3.3: FPU/SSE context + paylasimli libm.so testi. */
#include "user64/charos64.h"
#include "user64/math.h"

static void die(int c) { u_exit(c); }
void _start(long argc, char **argv, char **envp) {
    (void)argc; (void)argv; (void)envp;
    if ((int)sqrt(4.0) != 2 || sqrt(9.0) != 3.0) { printf("[MATH] sqrt FAIL\n"); die(2); }
    if (floor(2.7) != 2.0 || ceil(2.1) != 3.0 || trunc(-2.9) != -2.0) { printf("[MATH] round FAIL\n"); die(3); }
    if (fabs(-3.5) != 3.5 || copysign(2.0, -1.0) != -2.0) { printf("[MATH] sign FAIL\n"); die(4); }
    if (fmin(2.0, 3.0) != 2.0 || fmax(2.0, 3.0) != 3.0) { printf("[MATH] minmax FAIL\n"); die(5); }
    if (fabs(exp(0.0) - 1.0) > 1e-12 || fabs(log(1.0)) > 1e-12) {
        printf("[MATH] exp0/log1 FAIL\n"); die(8);
    }
    if (fabs(exp(1.0) - 2.718281828459045) > 1e-9 ||
        fabs(log(2.718281828459045) - 1.0) > 1e-9) {
        printf("[MATH] exp1/loge FAIL\n"); die(9);
    }
    if (fabs(pow(2.0, 10.0) - 1024.0) > 1e-6 ||
        fabs(pow(9.0, 0.5) - 3.0) > 1e-9 ||
        fabs(pow(2.0, -1.0) - 0.5) > 1e-12) {
        printf("[MATH] pow FAIL\n"); die(10);
    }
    const double pi = 3.14159265358979323846;
    if (fabs(sin(0.0)) > 1e-12 || fabs(cos(0.0) - 1.0) > 1e-12 ||
        fabs(tan(0.0)) > 1e-12 || fabs(sin(pi / 6.0) - 0.5) > 1e-9 ||
        fabs(cos(pi / 3.0) - 0.5) > 1e-9 ||
        fabs(sin(pi / 2.0) - 1.0) > 1e-9 ||
        fabs(tan(pi / 4.0) - 1.0) > 1e-9) {
        printf("[MATH] trig FAIL\n"); die(11);
    }
    if (fabs(fmod(5.5, 2.0) - 1.5) > 1e-12 ||
        fabs(fmod(-5.5, 2.0) + 1.5) > 1e-12 ||
        round(2.5) != 3.0 || round(-2.5) != -3.0) {
        printf("[MATH] fmod/round FAIL\n"); die(12);
    }
    errno = 0; double sq = sqrt(-1.0);
    if (!isnan(sq) || errno != EDOM) { printf("[MATH] IEEE sqrt/EDOM FAIL\n"); die(13); }
    errno = 0; double lg = log(0.0);
    if (!isinf(lg) || lg > 0.0 || errno != ERANGE) { printf("[MATH] IEEE log/ERANGE FAIL\n"); die(14); }
    errno = 0; double ex = exp(1000.0);
    if (!isinf(ex) || errno != ERANGE) { printf("[MATH] IEEE exp/ERANGE FAIL\n"); die(15); }
    if (fmin(nan(""), 3.0) != 3.0 || fmax(nan(""), 3.0) != 3.0 ||
        !signbit(fmin(0.0, -0.0)) || !signbit(-0.0)) {
        printf("[MATH] IEEE fmin/fmax/signbit FAIL\n"); die(16);
    }
    if (fabs(hypot(3.0, 4.0) - 5.0) > 1e-12 ||
        fabs(atan2(1.0, 1.0) - pi / 4.0) > 1e-6 ||
        fabs(log10(100.0) - 2.0) > 1e-9 || ldexp(1.5, 3) != 12.0) {
        printf("[MATH] ek libm FAIL\n"); die(17);
    }
    /* zamanlayici preemption'lari arasinda XMM/FPU durumu korunuyor mu? */
    for (int i = 1; i <= 2000; i++) {
        double v = sqrt((double)i * (double)i);
        if ((int)v != i) { printf("[MATH] preempt context FAIL i=%d v=%d\n", i, (int)v); die(6); }
        double f = floor((double)i + 0.75);
        if ((int)f != i) { printf("[MATH] floor loop FAIL i=%d\n", i); die(7); }
    }
    printf("[MATH] libm+SSE ALL PASS\n");
    u_exit(0);
}
