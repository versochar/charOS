/* Faz 3.3: paylasimli libdl iskeleti; gercek durum ldso64 icindeki
 * __ldso_* built-in sembollerindedir. */
extern void *__ldso_dlopen(const char *path, int flags);
extern void *__ldso_dlsym(void *h, const char *name);
extern int __ldso_dlclose(void *h);
extern char *__ldso_dlerror(void);
void *dlopen(const char *path, int flags) { return __ldso_dlopen(path, flags); }
void *dlsym(void *h, const char *name) { return __ldso_dlsym(h, name); }
int dlclose(void *h) { return __ldso_dlclose(h); }
char *dlerror(void) { return __ldso_dlerror(); }
