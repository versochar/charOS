/* Faz 3.3: mevcut U_GUI_ARG_VA tabanli GUI yardimcilarini standart
 * argc/argv alan dinamik PIE olarak calistirmak icin _start shim'i.
 * -D_start=legacy_start ile eski _start yeniden adlandirilir. */
extern const char *g_dyn_argline;
static char g_dyn_line_buf[512];
const char *g_dyn_argline = g_dyn_line_buf;
extern void legacy_start(void);
void _start(long argc, char **argv, char **envp) {
    (void)envp;
    int o = 0;
    for (long i = 0; i < argc && argv; i++) {
        if (i && o < 511) g_dyn_line_buf[o++] = ' ';
        const char *s = argv[i];
        if (!s) continue;
        while (*s && o < 511) g_dyn_line_buf[o++] = *s++;
    }
    g_dyn_line_buf[o] = 0;
    legacy_start();
}
