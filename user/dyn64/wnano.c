/* Faz 3.4: wnano — betiklenebilir satir editoru (alt kume).
 * -w FILE metin...  : dosyayi verilen satirlarla yaz
 * -a FILE metin...  : dosyaya satir ekle
 * -r FILE eski yeni : tum literal eski -> yeni degistir
 * -s FILE           : satir numarali goster
 * Sinir: ham TUI/termios etkilesimli editor henuz yoktur. */
#include "user64/charos64.h"

#define NANO_CAP 16384

static int read_buf(const char *path, char *buf, int cap, int *out_len)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int n = (int)fread(buf, 1, (usize)(cap - 1), f);
    int err = ferror(f);
    fclose(f);
    if (err) return -1;
    buf[n] = 0;
    *out_len = n;
    return 0;
}

static int write_buf(const char *path, const char *buf, int len)
{
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    usize w = fwrite(buf, 1, (usize)len, f);
    int err = ferror(f);
    fclose(f);
    return (w == (usize)len && !err) ? 0 : -1;
}

static int append_lines(char *buf, int *len, int cap, char **texts, int nt)
{
    int o = *len;
    for (int i = 0; i < nt; i++) {
        const char *s = texts[i];
        while (*s) {
            if (o + 1 >= cap) return -1;
            buf[o++] = *s++;
        }
        if (o + 1 >= cap) return -1;
        buf[o++] = '\n';
    }
    buf[o] = 0;
    *len = o;
    return 0;
}

static int show_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512];
    int no = 1;
    while (fgets(line, sizeof(line), f)) {
        printf("%4d  %s", no++, line);
        if (!strchr(line, '\n')) putchar('\n');
    }
    fclose(f);
    return 0;
}

static int replace_file(const char *path, const char *old, const char *nw)
{
    static char in[NANO_CAP], out[NANO_CAP * 2];
    int len = 0;
    if (read_buf(path, in, sizeof(in), &len) != 0) return -2;
    int ol = (int)strlen(old), nl = (int)strlen(nw);
    if (ol == 0) return -3;
    int o = 0, count = 0;
    const char *p = in;
    while (*p) {
        const char *m = strstr(p, old);
        if (!m) break;
        int n = (int)(m - p);
        if (o + n + nl >= (int)sizeof(out) - 1) return -4;
        memcpy(out + o, p, (usize)n); o += n;
        memcpy(out + o, nw, (usize)nl); o += nl;
        p = m + ol;
        count++;
    }
    int rest = (int)strlen(p);
    if (o + rest >= (int)sizeof(out) - 1) return -4;
    memcpy(out + o, p, (usize)rest); o += rest;
    out[o] = 0;
    if (write_buf(path, out, o) != 0) return -5;
    printf("[NANO] replace count=%d file=%s\n", count, path);
    return 0;
}

int nano_main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "wnano: kullanim: -w|-a|-r|-s FILE ...\n");
        return 2;
    }
    const char *op = argv[1];
    if (!strcmp(op, "-s")) {
        if (argc != 3) { fprintf(stderr, "wnano: -s FILE\n"); return 2; }
        if (show_file(argv[2]) != 0) {
            fprintf(stderr, "wnano: %s acilamadi\n", argv[2]);
            return 1;
        }
        return 0;
    }
    if (!strcmp(op, "-w") || !strcmp(op, "-a")) {
        if (argc < 3) { fprintf(stderr, "wnano: dosya yok\n"); return 2; }
        static char buf[NANO_CAP];
        int len = 0;
        if (op[1] == 'a') {
            if (read_buf(argv[2], buf, sizeof(buf), &len) != 0) {
                fprintf(stderr, "wnano: %s acilamadi\n", argv[2]);
                return 1;
            }
        }
        if (append_lines(buf, &len, sizeof(buf), argv + 3, argc - 3) != 0) {
            fprintf(stderr, "wnano: dosya cok buyuk\n");
            return 2;
        }
        if (write_buf(argv[2], buf, len) != 0) {
            fprintf(stderr, "wnano: %s yazilamadi\n", argv[2]);
            return 1;
        }
        printf("[NANO] %s bytes=%d file=%s\n",
               op[1] == 'a' ? "append" : "write", len, argv[2]);
        return 0;
    }
    if (!strcmp(op, "-r")) {
        if (argc != 5) { fprintf(stderr, "wnano: -r FILE eski yeni\n"); return 2; }
        int rc = replace_file(argv[2], argv[3], argv[4]);
        if (rc != 0) {
            fprintf(stderr, "wnano: replace FAIL rc=%d\n", rc);
            return 1;
        }
        return 0;
    }
    fprintf(stderr, "wnano: bilinmeyen komut %s\n", op);
    return 2;
}

void _start(long argc, char **argv, char **envp)
{
    (void)envp;
    u_exit(nano_main((int)argc, argv));
}
