/* Faz 4.2: in-image HTTPS istemcisi (libhttps64) genel istek arayuzu. */
#ifndef CHAROS_USER_HTTPS64_H
#define CHAROS_USER_HTTPS64_H

#include "user64/charos64.h"

struct https_req_opts {
    const char *method;      /* NULL => GET */
    const char *body;        /* istek govdesi */
    u32 bodylen;
    const char *headers[8];  /* "Ad: deger" satirlari (CRLF olmadan) */
    int nheaders;
    int follow_redirects;
    int max_redirects;       /* 0 ise 3 kabul edilir */
    int *status_out;         /* HTTP durum kodu (ornek 200/404) */
    int http2;               /* ALPN h2 + HTTP/2 dene (TLS1.2/1.3) */
    int timeout_ms;          /* toplam istek zamani asimi (0 = sinirsiz) */
    const char *cookie_file; /* -b: Netscape cookie dosyasi veya "ad=deger" */
    const char *cookie_jar;  /* -c: cikis Netscape cookie dosyasi */
    int accept_gzip;         /* --compressed: Accept-Encoding: gzip */
    const char *crl_path;    /* --crl: PEM/DER CRL dosyasi (revocation kontrolu) */
    const char *crl_delta_path; /* --crl-delta: delta CRL PEM/DER dosyasi */
};

int https_request(const char *url, const char *ca_path,
                  const struct https_req_opts *opt,
                  char *out, u32 cap, u32 *outlen);
int https_get(const char *url, const char *ca_path, char *out, u32 cap, u32 *outlen);
int https_gunzip(const u8 *in, u32 inlen, u8 *out, u32 cap, u32 *outlen);

#endif
