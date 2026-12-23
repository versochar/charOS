/* Faz 3.3: libm.so alt kumesi — SSE2/x86_64 double ABI.
 * Tam libm degil; yaygin temel fonksiyonlar (ayrinti docs/KNOWN_ISSUES). */
#include "user64/math.h"
typedef unsigned long long u64;
double fabs(double x) {
    union { double d; u64 u; } v; v.d = x; v.u &= ~(1ULL << 63); return v.d;
}
double copysign(double x, double y) {
    union { double d; u64 u; } vx, vy;
    vx.d = x; vy.d = y;
    vx.u = (vx.u & ~(1ULL << 63)) | (vy.u & (1ULL << 63));
    return vx.d;
}
double trunc(double x) {
    if (x != x) return x;
    if (x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;
    return (double)(long long)x;
}
double floor(double x) {
    if (x != x || x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;
    double t = (double)(long long)x;
    return (t > x) ? t - 1.0 : t;
}
double ceil(double x) {
    if (x != x || x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;
    double t = (double)(long long)x;
    return (t < x) ? t + 1.0 : t;
}
static double m_nan(void) {
    union { double d; u64 u; } v;
    v.u = 0x7ff8000000000000ULL;
    return v.d;
}
static double m_inf(int neg) {
    union { double d; u64 u; } v;
    v.u = 0x7ff0000000000000ULL | (neg ? (1ULL << 63) : 0ULL);
    return v.d;
}
double sqrt(double x) {
    if (x < 0.0) { errno = EDOM; return m_nan(); }
    double r;
    __asm__ volatile("sqrtsd %1, %0" : "=x"(r) : "x"(x));
    return r;
}
double fmin(double a, double b) {
    if (a != a) return b;
    if (b != b) return a;
    if (a == 0.0 && b == 0.0) return signbit(a) ? a : b;
    return (a < b) ? a : b;
}
double fmax(double a, double b) {
    if (a != a) return b;
    if (b != b) return a;
    if (a == 0.0 && b == 0.0) return signbit(a) ? b : a;
    return (a > b) ? a : b;
}
int isnan(double x) { return x != x; }
int isinf(double x) { return x == m_inf(0) || x == m_inf(1); }
int isfinite(double x) { return x == x && x != m_inf(0) && x != m_inf(1); }
int signbit(double x) { union { double d; u64 u; } v; v.d = x; return (int)(v.u >> 63); }
double nan(const char *tagp) { (void)tagp; return m_nan(); }

double round(double x) {
    if (x != x) return x;
    if (x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;
    return (x >= 0.0) ? floor(x + 0.5) : ceil(x - 0.5);
}
double fmod(double x, double y) {
    if (x != x) return x;
    if (y != y) return y;
    if (y == 0.0 || x == m_inf(0) || x == m_inf(1)) { errno = EDOM; return m_nan(); }
    if (y == m_inf(0) || y == m_inf(1)) return x;
    if (y < 0.0) y = -y;
    double q = trunc(x / y);
    return x - q * y;
}
double exp(double x) {
    if (x != x) return x;
    if (x > 709.782712893384) { errno = ERANGE; return m_inf(0); }
    if (x < -745.1332191019411) { errno = ERANGE; return 0.0; }
    const double inv_ln2 = 1.44269504088896340736;
    const double ln2_hi = 0.69314718036912381649;
    const double ln2_lo = 1.90821492927058770002e-10;
    int k = (int)(x * inv_ln2 + (x >= 0.0 ? 0.5 : -0.5));
    double r = (x - (double)k * ln2_hi) - (double)k * ln2_lo;
    double sum = 1.0, term = 1.0;
    for (int i = 1; i <= 14; i++) {
        term *= r / (double)i;
        sum += term;
    }
    if (k > 1023) return m_inf(0);
    if (k < -1022) return 0.0;
    union { double d; u64 u; } sc;
    sc.u = (u64)(k + 1023) << 52;
    return sum * sc.d;
}
double log(double x) {
    if (x != x) return x;
    if (x < 0.0) { errno = EDOM; return m_nan(); }
    if (x == 0.0) { errno = ERANGE; return m_inf(1); }
    union { double d; u64 u; } v;
    v.d = x;
    int e = (int)((v.u >> 52) & 0x7ffULL) - 1023;
    if (e == -1023) {
        v.d = x * 18014398509481984.0; /* 2^54: subnormal normalize */
        v.u = v.u;
        e = (int)((v.u >> 52) & 0x7ffULL) - 1023 - 54;
    }
    v.u = (v.u & 0x000fffffffffffffULL) | (1023ULL << 52);
    double m = v.d;
    if (m > 1.4142135623730951) { m *= 0.5; e++; }
    double z = (m - 1.0) / (m + 1.0);
    double z2 = z * z;
    double p = 1.0 / 17.0;
    p = 1.0 / 15.0 + z2 * p;
    p = 1.0 / 13.0 + z2 * p;
    p = 1.0 / 11.0 + z2 * p;
    p = 1.0 / 9.0 + z2 * p;
    p = 1.0 / 7.0 + z2 * p;
    p = 1.0 / 5.0 + z2 * p;
    p = 1.0 / 3.0 + z2 * p;
    p = 1.0 + z2 * p;
    return 2.0 * z * p + (double)e * 0.69314718055994530942;
}
double pow(double x, double y) {
    if (y == 0.0) return 1.0;
    if (x != x || y != y) return m_nan();
    if (x == 0.0) {
        if (y > 0.0) return 0.0;
        errno = ERANGE; return m_inf(0);
    }
    int neg = 0;
    if (x < 0.0) {
        if (trunc(y) != y) { errno = EDOM; return m_nan(); }
        long long iy = (long long)y;
        if (iy & 1LL) neg = 1;
        x = -x;
    }
    double r = exp(y * log(x));
    return neg ? -r : r;
}
static void sin_cos_impl(double x, double *sout, double *cout) {
    if (x != x) { *sout = x; *cout = x; return; }
    if (x == m_inf(0) || x == m_inf(1)) { errno = EDOM; *sout = m_nan(); *cout = m_nan(); return; }
    const double PI = 3.14159265358979323846;
    const double TWO_PI = 6.28318530717958647692;
    if (x > 1.0e9 || x < -1.0e9) {
        /* buyuk aci: basit kalan (sinirlamali dogruluk) */
        x = fmod(x, TWO_PI);
    }
    long long k = (long long)(x / TWO_PI);
    double y = x - (double)k * TWO_PI;
    if (y > PI) y -= TWO_PI;
    else if (y < -PI) y += TWO_PI;
    double csign = 1.0;
    if (y > PI / 2.0) { y = PI - y; csign = -1.0; }
    else if (y < -PI / 2.0) { y = -PI - y; csign = -1.0; }
    double y2 = y * y;
    double st = y, ss = y;
    for (int n = 1; n <= 10; n++) {
        st *= -y2 / (double)((2 * n) * (2 * n + 1));
        ss += st;
    }
    double ct = 1.0, cc = 1.0;
    for (int n = 1; n <= 10; n++) {
        ct *= -y2 / (double)((2 * n - 1) * (2 * n));
        cc += ct;
    }
    *sout = ss;
    *cout = cc * csign;
}
double sin(double x) { double s, c; sin_cos_impl(x, &s, &c); return s; }
double cos(double x) { double s, c; sin_cos_impl(x, &s, &c); return c; }
double tan(double x) { double s, c; sin_cos_impl(x, &s, &c); return s / c; }

double hypot(double x, double y) {
    if (!isfinite(x) || !isfinite(y)) {
        if (x != x || y != y) return m_nan();
        return m_inf(0);
    }
    x = fabs(x); y = fabs(y);
    if (x < y) { double t = x; x = y; y = t; }
    if (x == 0.0) return 0.0;
    double r = y / x;
    return x * sqrt(1.0 + r * r);
}
double log10(double x) { return log(x) * 0.43429448190325182765; }
double log2(double x) { return log(x) * 1.44269504088896340736; }
double exp2(double x) { return exp(x * 0.69314718055994530942); }
double ldexp(double x, int e) {
    if (x == 0.0 || x != x || x == m_inf(0) || x == m_inf(1)) return x;
    while (e > 1023) { x *= 8.98846567431158e307; e -= 1023; }
    while (e < -1022) { x *= 2.2250738585072014e-308; e += 1022; }
    union { double d; u64 u; } v; v.d = x;
    int ex = (int)((v.u >> 52) & 0x7ffULL) + e;
    if (ex >= 2047) { errno = ERANGE; return m_inf(signbit(x)); }
    if (ex <= 0) {
        if (ex < -52) { errno = ERANGE; return 0.0; }
        x = x * 2.2250738585072014e-308; /* subnormal yolu basitlestirilmis */
        return x;
    }
    v.u = (v.u & ~(0x7ffULL << 52)) | ((u64)ex << 52);
    return v.d;
}
double atan(double x) {
    if (x != x) return x;
    int neg = x < 0.0; if (neg) x = -x;
    int inv = x > 1.0; if (inv) x = 1.0 / x;
    double sum;
    if (x > 0.4142135623730950488) {
        double u = (x - 1.0) / (x + 1.0);
        double u2 = u * u, term = u; sum = u;
        for (int k = 1; k <= 24; k++) {
            term *= -u2;
            sum += term / (double)(2 * k + 1);
        }
        sum += 0.78539816339744830962;
    } else {
        double x2 = x * x, term = x; sum = x;
        for (int k = 1; k <= 24; k++) {
            term *= -x2;
            sum += term / (double)(2 * k + 1);
        }
    }
    if (inv) sum = 1.57079632679489661923 - sum;
    return neg ? -sum : sum;
}
double atan2(double y, double x) {
    if (x != x || y != y) return m_nan();
    if (x > 0.0) return atan(y / x);
    if (x < 0.0) return atan(y / x) + (y >= 0.0 ? 3.14159265358979323846 : -3.14159265358979323846);
    if (y > 0.0) return 1.57079632679489661923;
    if (y < 0.0) return -1.57079632679489661923;
    return 0.0;
}
double sinh(double x) { double e = exp(x); return (e - 1.0 / e) * 0.5; }
double cosh(double x) { double e = exp(x); return (e + 1.0 / e) * 0.5; }
double tanh(double x) { if (x > 20.0) return 1.0; if (x < -20.0) return -1.0; double e = exp(2.0 * x); return (e - 1.0) / (e + 1.0); }
