/* Faz 3.4: wsed — dinamik akis editoru (alt kume).
 * Destek: -n, -e SCRIPT, s/pat/rep/[g], d, p, q, coklu komut (; veya satir).
 * Sinir: adres/aralik, regex ve geri referans yoktur; literal desen degistirir. */
#include "user64/charos64.h"

#define SED_MAX_CMD 16
#define SED_LINE 1024
#define SED_OUT  2048

struct sed_cmd {
    char kind;
    char pat[96];
    char rep[96];
    int global;
};

static int append_script(char *dst, int cap, const char *src)
{
    int n = (int)strlen(dst);
    if (n) {
        if (n + 1 >= cap) return -1;
        dst[n++] = '\n';
        dst[n] = 0;
    }
    int i = 0;
    while (src && src[i]) {
        if (n + 1 >= cap) return -1;
        dst[n++] = src[i++];
    }
    dst[n] = 0;
    return 0;
}

static int parse_script(const char *s, struct sed_cmd *cmds, int max)
{
    int n = 0;
    const char *p = s;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ';' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;
        if (n >= max) return -1;
        struct sed_cmd *c = &cmds[n];
        c->kind = *p;
        c->pat[0] = 0;
        c->rep[0] = 0;
        c->global = 0;
        if (*p == 's') {
            p++;
            if (!*p) return -1;
            char delim = *p++;
            int pl = 0;
            while (*p && *p != delim) {
                if (*p == '\\' && p[1]) p++;
                if (pl >= (int)sizeof(c->pat) - 1) return -1;
                c->pat[pl++] = *p++;
            }
            if (*p != delim) return -1;
            p++;
            int rl = 0;
            while (*p && *p != delim) {
                if (*p == '\\' && p[1]) p++;
                if (rl >= (int)sizeof(c->rep) - 1) return -1;
                c->rep[rl++] = *p++;
            }
            if (*p != delim) return -1;
            p++;
            c->pat[pl] = 0;
            c->rep[rl] = 0;
            if (*p == 'g') { c->global = 1; p++; }
            if (*p && *p != ';' && *p != '\n' && *p != '\r' &&
                *p != ' ' && *p != '\t') return -1;
        } else if (*p == 'd' || *p == 'p' || *p == 'q') {
            p++;
            if (*p && *p != ';' && *p != '\n' && *p != '\r' &&
                *p != ' ' && *p != '\t') return -1;
        } else {
            return -1;
        }
        n++;
    }
    return n;
}

static int apply_sub(const char *in, char *out, int cap, const struct sed_cmd *c)
{
    int plen = (int)strlen(c->pat);
    if (plen == 0) {
        int len = (int)strlen(in);
        if (len + 1 > cap) return -1;
        memcpy(out, in, (usize)len + 1);
        return 0;
    }
    int rl = (int)strlen(c->rep);
    const char *p = in;
    int o = 0;
    while (*p) {
        const char *m = strstr(p, c->pat);
        if (!m) break;
        int n = (int)(m - p);
        if (o + n + rl >= cap) return -1;
        memcpy(out + o, p, (usize)n); o += n;
        memcpy(out + o, c->rep, (usize)rl); o += rl;
        p = m + plen;
        if (!c->global) break;
    }
    int rest = (int)strlen(p);
    if (o + rest >= cap) return -1;
    memcpy(out + o, p, (usize)rest);
    out[o + rest] = 0;
    return 0;
}

static int sed_main(int argc, char **argv)
{
    int quiet = 0;
    int have_script = 0;
    char script[512];
    script[0] = 0;
    char *files[16];
    int nfiles = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-n")) {
            quiet = 1;
        } else if (!strcmp(a, "-e")) {
            if (i + 1 >= argc || append_script(script, sizeof(script), argv[++i]) != 0) {
                fprintf(stderr, "wsed: -e betigi gecersiz\n");
                return 2;
            }
            have_script = 1;
        } else if (!strcmp(a, "--")) {
            i++;
            while (i < argc) {
                if (!have_script) {
                    if (append_script(script, sizeof(script), argv[i]) != 0) return 2;
                    have_script = 1;
                } else if (nfiles < 16) {
                    files[nfiles++] = argv[i];
                }
                i++;
            }
            break;
        } else if (a[0] == '-' && a[1] != 0) {
            fprintf(stderr, "wsed: bilinmeyen secenek %s\n", a);
            return 2;
        } else if (!have_script) {
            if (append_script(script, sizeof(script), a) != 0) return 2;
            have_script = 1;
        } else if (nfiles < 16) {
            files[nfiles++] = argv[i];
        } else {
            fprintf(stderr, "wsed: cok fazla dosya\n");
            return 2;
        }
    }
    if (!have_script) {
        fprintf(stderr, "wsed: betik yok\n");
        return 2;
    }
    struct sed_cmd cmds[SED_MAX_CMD];
    int ncmd = parse_script(script, cmds, SED_MAX_CMD);
    if (ncmd <= 0) {
        fprintf(stderr, "wsed: betik ayristirilamadi\n");
        return 2;
    }
    if (nfiles == 0) files[nfiles++] = (char *)"-";

    int rc = 0;
    int quit_all = 0;
    for (int fi = 0; fi < nfiles && !quit_all; fi++) {
        FILE *f = stdout;
        if (strcmp(files[fi], "-") != 0) {
            f = fopen(files[fi], "r");
            if (!f) {
                fprintf(stderr, "wsed: %s acilamadi\n", files[fi]);
                rc = 1;
                continue;
            }
        }
        char line[SED_LINE];
        while (fgets(line, sizeof(line), f)) {
            int len = (int)strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
                line[--len] = 0;
            char buf[SED_LINE];
            if (len >= (int)sizeof(buf)) len = (int)sizeof(buf) - 1;
            memcpy(buf, line, (usize)len);
            buf[len] = 0;
            int deleted = 0;
            int quit = 0;
            for (int i = 0; i < ncmd; i++) {
                const struct sed_cmd *c = &cmds[i];
                if (c->kind == 's') {
                    char tmp[SED_OUT];
                    if (apply_sub(buf, tmp, sizeof(tmp), c) != 0 ||
                        strlen(tmp) >= sizeof(buf)) {
                        fprintf(stderr, "wsed: satir cok uzun\n");
                        if (f != stdout) fclose(f);
                        return 3;
                    }
                    strcpy(buf, tmp);
                } else if (c->kind == 'd') {
                    deleted = 1;
                    break;
                } else if (c->kind == 'p') {
                    fputs(buf, stdout);
                    fputc('\n', stdout);
                } else if (c->kind == 'q') {
                    quit = 1;
                    break;
                }
            }
            if (!deleted && !quiet) {
                fputs(buf, stdout);
                fputc('\n', stdout);
            }
            if (quit) {
                quit_all = 1;
                break;
            }
        }
        if (f != stdout) fclose(f);
    }
    return rc;
}

void _start(long argc, char **argv, char **envp)
{
    (void)envp;
    u_exit(sed_main((int)argc, argv));
}
