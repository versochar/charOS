/* Faz 3.3/3.15: paylasimli libm.so (SSE2) + IEEE errno yuzeyi. */
#ifndef CHAROS_USER_MATH_H
#define CHAROS_USER_MATH_H
extern int errno;
#ifndef EDOM
#define EDOM   33
#define ERANGE 34
#endif
int isnan(double x);
int isinf(double x);
int isfinite(double x);
int signbit(double x);
double nan(const char *tagp);
double fabs(double x);
double floor(double x);
double ceil(double x);
double trunc(double x);
double sqrt(double x);
double fmin(double a, double b);
double fmax(double a, double b);
double copysign(double x, double y);
double fmod(double x, double y);
double round(double x);
double exp(double x);
double log(double x);
double log10(double x);
double log2(double x);
double exp2(double x);
double pow(double x, double y);
double sin(double x);
double cos(double x);
double tan(double x);
double hypot(double x, double y);
double ldexp(double x, int e);
double atan(double x);
double atan2(double y, double x);
double sinh(double x);
double cosh(double x);
double tanh(double x);
#endif
