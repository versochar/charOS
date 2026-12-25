/* Faz 4.2: in-image HTTPS istemcisi (libhttps64 + CA deposu).
 * HTTP/1.1 GET/POST, ozel baslik, yonlendirme takibi, --fail ve --version. */
#include "user64/charos64.h"
#include "user64/https64.h"

static int has_ci(const char *h, const char *n) {
    for (u32 i = 0; h[i]; i++) {
        u32 j = 0;
        while (n[j] && h[i+j]) {
            char a = h[i+j], b = n[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            j++;
        }
        if (!n[j]) return 1;
    }
    return 0;
}
static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int has_ci_len(const char *h, u32 len, const char *n) {
    for (u32 i = 0; i + 1 <= len; i++) {
        u32 j = 0;
        while (n[j] && i + j < len && h[i + j]) {
            char a = h[i + j], b = n[j];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
            j++;
        }
        if (!n[j]) return 1;
    }
    return 0;
}
static int parse_max_time_ms(const char *s) {
    int sec = 0, any = 0;
    while (*s >= '0' && *s <= '9') { sec = sec * 10 + (*s - '0'); s++; any = 1; }
    int ms = 0, scale = 100;
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9' && scale > 0) {
            ms += (*s - '0') * scale; scale /= 10; s++;
        }
        while (*s >= '0' && *s <= '9') s++;
    }
    int total = sec * 1000 + ms;
    return (any && total > 0) ? total : -1;
}
static int dechunk(const char *in, u32 n, char *out, u32 cap) {
    u32 p = 0, o = 0;
    while (p < n) {
        u32 sz = 0; int any = 0;
        while (p < n) {
            int v = hexval(in[p++]);
            if (v < 0) break;
            sz = sz * 16u + (u32)v; any = 1;
        }
        if (!any) return -1;
        while (p < n && in[p] != '\n') p++;
        if (p < n) p++;
        if (sz == 0) break;
        if (p + sz > n || o + sz >= cap) return -1;
        for (u32 i = 0; i < sz; i++) out[o++] = in[p++];
        if (p < n && in[p] == '\r') p++;
        if (p < n && in[p] == '\n') p++;
    }
    out[o] = 0;
    return (int)o;
}
static void usage(void) {
    printf("kullanim: wcurl [secenekler] <https://ip[:port]/yol>\n"
           "  --version          surum/yetenek raporu\n"
           "  -X <metot>         HTTP metodu (GET/POST/...)\n"
           "  -d <veri>          istek govdesi (POST varsayilan)\n"
           "  -H <Ad:deger>      ozel istek basligi (en fazla 8)\n"
           "  -L                 HTTP 301/302/303/307/308 yonlendirmesini izle\n"
           "  --fail             HTTP >=400 durumunda basarisiz don\n"
           "  --http2            ALPN h2 ile HTTP/2 dene (yoksa HTTP/1.1)\n"
           "  -b, --cookie <f>   cerez dosyasi (Netscape) veya ad=deger\n"
           "  -c, --cookie-jar <f> istek sonrasi cerezleri dosyaya yaz\n"
           "  --max-time <sn>    toplam istek zaman asimi (poll tabanli)\n"
           "  --compressed       Accept-Encoding: gzip + gzip yanitini ac\n"
           "  --ca <dosya>       CA PEM yolu (varsayilan /etc/ssl/certs/ca.pem)\n"
           "  --crl <dosya>      CRL PEM/DER dosyasi (revocation kontrolu)\n"
           "  --crl-delta <f>    delta CRL PEM/DER dosyasi (--crl ile birlikte)\n");
}
void _start(long argc, char **argv, char **envp)
{
    (void)envp;
    const char *url = 0, *ca = 0, *method = 0, *body = 0;
    const char *headers[8];
    const char *cookie_file = 0, *cookie_jar = 0, *crl = 0, *crl_delta = 0;
    int nh = 0, follow = 0, fail = 0, http2 = 0, compressed = 0, timeout_ms = 0;
    for (long i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--version") == 0 || strcmp(a, "-V") == 0) {
            printf("[CURL] wcurl64 1.0 (charOS libhttps64; TLS1.3/1.2 "
                   "AES128/AES256-GCM-SHA384/ChaCha20-Poly1305 + ECDHE-RSA/RSA-AES128-GCM-SHA256 + TLS1.2-AES256-GCM-SHA384/TLS1.2-CHACHA20-POLY1305/TLS1.2-ECDHE-ECDSA/RSA-SHA384/AES256 "
                   "+ ECDSA-P256/P-384/P-521/Ed25519/Ed448; RSA-PSS-SHA256/384/512; SNI+ALPN; "
                   "features: HTTPS, CA/X509, IPv4, GET, POST, headers, redirect, "
                   "chunked, HTTP/2 (HPACK-Huffman, dynamic-table, flow-control, "
                   "PUSH/mux), fail, cookies/jar, max-time/poll, gzip, "
                   "cert-policy(date/SAN/BC/KU/EKU/NC), CRL+delta/CDP/OCSP/KeyUpdate/PSK)\n");
            u_exit(0);
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(); u_exit(0);
        } else if (strcmp(a, "-L") == 0) {
            follow = 1;
        } else if (strcmp(a, "--fail") == 0) {
            fail = 1;
        } else if (strcmp(a, "--http2") == 0) {
            http2 = 1;
        } else if (strcmp(a, "--compressed") == 0) {
            compressed = 1;
        } else if (strcmp(a, "--max-time") == 0) {
            if (++i >= argc) { usage(); u_exit(2); }
            timeout_ms = parse_max_time_ms(argv[i]);
            if (timeout_ms <= 0) {
                printf("[CURL] FAIL gecersiz --max-time %s\n", argv[i]); u_exit(2);
            }
        } else if (strcmp(a, "-b") == 0 || strcmp(a, "--cookie") == 0) {
            if (++i >= argc) { usage(); u_exit(2); }
            cookie_file = argv[i];
        } else if (strcmp(a, "-c") == 0 || strcmp(a, "--cookie-jar") == 0) {
            if (++i >= argc) { usage(); u_exit(2); }
            cookie_jar = argv[i];
        } else if (strcmp(a, "--ca") == 0) {
            if (++i >= argc) { usage(); u_exit(2); }
            ca = argv[i];
        } else if (strcmp(a, "--crl") == 0) {
            if (++i >= argc) { usage(); u_exit(2); }
            crl = argv[i];
        } else if (strcmp(a, "--crl-delta") == 0) {
            if (++i >= argc) { usage(); u_exit(2); }
            crl_delta = argv[i];
        } else if (strcmp(a, "-X") == 0) {
            if (++i >= argc) { usage(); u_exit(2); }
            method = argv[i];
        } else if (strcmp(a, "-d") == 0) {
            if (++i >= argc) { usage(); u_exit(2); }
            body = argv[i];
            if (!method) method = "POST";
        } else if (strcmp(a, "-H") == 0) {
            if (++i >= argc || nh >= 8) { usage(); u_exit(2); }
            headers[nh++] = argv[i];
        } else if (a[0] == '-') {
            printf("[CURL] FAIL bilinmeyen secenek %s\n", a); u_exit(2);
        } else if (!url) {
            url = a;
        } else {
            printf("[CURL] FAIL fazla arguman %s\n", a); u_exit(2);
        }
    }
    if (!url) url = "https://10.0.2.2:18443/";
    static char out[8192];
    u32 n = 0;
    int status = 0;
    struct https_req_opts o;
    for (u32 i = 0; i < sizeof(o); i++) ((u8 *)&o)[i] = 0;
    o.method = method ? method : "GET";
    o.body = body;
    o.bodylen = body ? (u32)strlen(body) : 0;
    o.nheaders = nh;
    for (int i = 0; i < nh; i++) o.headers[i] = headers[i];
    o.follow_redirects = follow;
    o.max_redirects = 3;
    o.status_out = &status;
    o.http2 = http2;
    o.timeout_ms = timeout_ms;
    o.cookie_file = cookie_file;
    o.cookie_jar = cookie_jar;
    o.accept_gzip = compressed;
    o.crl_path = crl;
    o.crl_delta_path = crl_delta;
    int r = https_request(url, ca, &o, out, sizeof(out) - 1, &n);
    if (r != 0) {
        if (r == -13)
            printf("[CURL] FAIL code=-13 timeout url=%s\n", url);
        else
            printf("[CURL] FAIL code=%d url=%s\n", r, url);
        u_exit(1);
    }
    out[n] = 0;
    if (fail && status >= 400) {
        printf("[CURL] HTTP FAIL status=%d bytes=%u url=%s\n", status, n, url);
        u_exit(1);
    }
    printf("[CURL] HTTPS OK status=%d bytes=%u\n", status, n);
    char *resp = strstr(out, "\r\n\r\n");
    char *bodyp = resp ? resp + 4 : out;
    static char decoded[8192];
    static char gunz[8192];
    u32 hlen = (u32)(bodyp - out);
    u32 blen = n - hlen;
    if (resp && has_ci_len(out, hlen, "Transfer-Encoding:") &&
        has_ci_len(out, hlen, "chunked")) {
        int dn = dechunk(bodyp, blen, decoded, sizeof(decoded));
        if (dn >= 0) { bodyp = decoded; blen = (u32)dn; }
    }
    if (compressed && resp && has_ci_len(out, hlen, "Content-Encoding:") &&
        has_ci_len(out, hlen, "gzip")) {
        u32 gl = 0;
        int gr = https_gunzip((const u8 *)bodyp, blen, (u8 *)gunz,
                              sizeof(gunz) - 1, &gl);
        if (gr != 0) {
            printf("[CURL] FAIL gzip code=%d\n", gr);
            u_exit(1);
        }
        bodyp = gunz; blen = gl;
        gunz[gl] = 0;
    }
    printf("%s", bodyp);
    if (blen > 0 && bodyp[blen - 1] != '\n') printf("\n");
    u_exit(0);
}
