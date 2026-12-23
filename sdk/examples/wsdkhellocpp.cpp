/* charOS C++ SDK ornegi: sanal sinif, template, new/delete, paylasimli libc. */
#include "user64/charos64.h"

template <typename T>
static T addv(T a, T b) { return a + b; }

class Counter {
protected:
    int v;
public:
    explicit Counter(int start) : v(start) {}
    virtual int bump(int d) { v += d; return v; }
    virtual ~Counter() {}
};

class NamedCounter : public Counter {
    const char *name;
public:
    NamedCounter(const char *n, int s) : Counter(s), name(n) {}
    int bump(int d) override { v += d; (void)name; return v; }
};

extern "C" void _start(long argc, char **argv, char **envp)
{
    (void)argv; (void)envp;
    Counter *c = new NamedCounter("charOS", 10);
    int r = c->bump(5);
    delete c;
    int sum = addv(7, 8);
    printf("[SDKCPP] argc=%ld r=%d sum=%d\n", argc, r, sum);
    if (r == 15 && sum == 15) printf("[SDKCPP] ALL PASS\n");
    else printf("[SDKCPP] FAIL\n");
    u_exit((r == 15 && sum == 15) ? 0 : 1);
}
