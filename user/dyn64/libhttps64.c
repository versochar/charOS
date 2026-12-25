/* Faz 4.1: charOS minimal TLS 1.2 istemcisi + CA/X.509 + HTTPS GET.
 * Secilen TLS kutuphanesi: bagimsiz libhttps64 (RSA-anahtar degisimi +
 * AES-128-GCM + SHA-256 PRF); OpenSSL portu yerine hafif hedef-ici yigin. */
#include "user64/charos64.h"
#include "user64/https64.h"

/* ---- SHA-256 ---- */
static const u32 SHA_K[64] = {0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
struct sha_ctx { u32 h[8]; u64 len; u8 buf[64]; u32 used; };
static u32 ror32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha_block(struct sha_ctx *c, const u8 *p) {
    u32 w[64];
    for (int i=0;i<16;i++) w[i]=((u32)p[i*4]<<24)|((u32)p[i*4+1]<<16)|((u32)p[i*4+2]<<8)|p[i*4+3];
    for (int i=16;i<64;i++) {
        u32 s0=ror32(w[i-15],7)^ror32(w[i-15],18)^(w[i-15]>>3);
        u32 s1=ror32(w[i-2],17)^ror32(w[i-2],19)^(w[i-2]>>10);
        w[i]=w[i-16]+s0+w[i-7]+s1;
    }
    u32 a=c->h[0],b=c->h[1],cc=c->h[2],d=c->h[3],e=c->h[4],f=c->h[5],g=c->h[6],h=c->h[7];
    for (int i=0;i<64;i++) {
        u32 S1=ror32(e,6)^ror32(e,11)^ror32(e,25);
        u32 ch=(e&f)^(~e&g);
        u32 t1=h+S1+ch+SHA_K[i]+w[i];
        u32 S0=ror32(a,2)^ror32(a,13)^ror32(a,22);
        u32 maj=(a&b)^(a&cc)^(b&cc);
        u32 t2=S0+maj;
        h=g;g=f;f=e;e=d+t1;d=cc;cc=b;b=a;a=t1+t2;
    }
    c->h[0]+=a;c->h[1]+=b;c->h[2]+=cc;c->h[3]+=d;c->h[4]+=e;c->h[5]+=f;c->h[6]+=g;c->h[7]+=h;
}
static void sha_init(struct sha_ctx *c) {
    c->h[0]=0x6a09e667;c->h[1]=0xbb67ae85;c->h[2]=0x3c6ef372;c->h[3]=0xa54ff53a;
    c->h[4]=0x510e527f;c->h[5]=0x9b05688c;c->h[6]=0x1f83d9ab;c->h[7]=0x5be0cd19;
    c->len=0;c->used=0;
}
static void sha_update(struct sha_ctx *c, const u8 *p, u32 n) {
    c->len += n;
    while (n) {
        u32 take=64-c->used; if (take>n) take=n;
        for (u32 i=0;i<take;i++) c->buf[c->used+i]=p[i];
        c->used+=take; p+=take; n-=take;
        if (c->used==64) { sha_block(c,c->buf); c->used=0; }
    }
}
static void sha_final(struct sha_ctx *c, u8 out[32]) {
    u64 bits=c->len*8ULL;
    u8 pad[72]; u32 pn=0;
    pad[pn++]=0x80;
    u32 need=(c->used<=55)?(55-c->used):(119-c->used);
    for (u32 i=0;i<need;i++) pad[pn++]=0;
    for (int i=0;i<8;i++) pad[pn++]=(u8)(bits>>(56-i*8));
    for (u32 i=0;i<pn;i++) {
        c->buf[c->used++]=pad[i];
        if (c->used==64) { sha_block(c,c->buf); c->used=0; }
    }
    for (int i=0;i<8;i++) {
        out[i*4]=(u8)(c->h[i]>>24); out[i*4+1]=(u8)(c->h[i]>>16);
        out[i*4+2]=(u8)(c->h[i]>>8); out[i*4+3]=(u8)c->h[i];
    }
}
static void sha256_buf(const u8 *p, u32 n, u8 out[32]) {
    struct sha_ctx c; sha_init(&c); sha_update(&c,p,n); sha_final(&c,out);
}
static void hmac_sha256(const u8 *key, u32 klen, const u8 *p1, u32 l1,
                        const u8 *p2, u32 l2, const u8 *p3, u32 l3, u8 out[32]) {
    u8 k[64], ipad[64], opad[64];
    for (int i=0;i<64;i++) k[i]=0;
    if (klen>64) sha256_buf(key,klen,k); else for (u32 i=0;i<klen;i++) k[i]=key[i];
    for (int i=0;i<64;i++) { ipad[i]=k[i]^0x36; opad[i]=k[i]^0x5c; }
    struct sha_ctx c; u8 ih[32];
    sha_init(&c); sha_update(&c,ipad,64);
    if (p1&&l1) sha_update(&c,p1,l1);
    if (p2&&l2) sha_update(&c,p2,l2);
    if (p3&&l3) sha_update(&c,p3,l3);
    sha_final(&c,ih);
    sha_init(&c); sha_update(&c,opad,64); sha_update(&c,ih,32); sha_final(&c,out);
}
static void hmac_sha384(const u8 *key, u32 klen, const u8 *p1, u32 l1,
                        const u8 *p2, u32 l2, const u8 *p3, u32 l3, u8 out[48]);
/* TLS 1.2 PRF: cipher suite hash'ine gore SHA-256 (32B) veya SHA-384 (48B). */
static void tls_prf12(int is384, const u8 *sec, u32 slen, const char *label,
                      const u8 *seed, u32 seedlen, u8 *out, u32 olen) {
    int hlen = is384 ? 48 : 32;
    u8 A[48], tmp[48], lseed[160];
    u32 ll=0; while(label[ll]) { lseed[ll]=(u8)label[ll]; ll++; }
    for (u32 i=0;i<seedlen && ll<sizeof(lseed);i++) lseed[ll++]=seed[i];
    if (is384) hmac_sha384(sec,slen,lseed,ll,0,0,0,0,A);
    else hmac_sha256(sec,slen,lseed,ll,0,0,0,0,A);
    u32 done=0;
    while (done<olen) {
        if (is384) hmac_sha384(sec,slen,A,(u32)hlen,lseed,ll,0,0,tmp);
        else hmac_sha256(sec,slen,A,(u32)hlen,lseed,ll,0,0,tmp);
        for (u32 i=0;i<(u32)hlen && done<olen;i++) out[done++]=tmp[i];
        if (is384) hmac_sha384(sec,slen,A,(u32)hlen,0,0,0,0,A);
        else hmac_sha256(sec,slen,A,(u32)hlen,0,0,0,0,A);
    }
}
static void tls_prf(const u8 *sec, u32 slen, const char *label, const u8 *seed, u32 seedlen, u8 *out, u32 olen) {
    tls_prf12(0,sec,slen,label,seed,seedlen,out,olen);
}

/* ---- AES-128 + GCM ---- */
static const u8 AES_SBOX[256] = {0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};
static u8 aes_mul(u8 a, u8 b) {
    u8 r=0;
    for (int i=0;i<8;i++) { if (b&1) r^=a; u8 hi=a&0x80; a=(u8)(a<<1); if (hi) a^=0x1b; b>>=1; }
    return r;
}
static void aes_expand_key(const u8 *key, u32 keylen, u8 *rk, int *rounds_out) {
    u32 nk = keylen / 4;
    int rounds = (int)nk + 6;
    u32 total = 16u * (u32)(rounds + 1);
    for (u32 i = 0; i < keylen; i++) rk[i] = key[i];
    u32 bytes = keylen; u8 rcon = 1;
    while (bytes < total) {
        u8 t[4];
        for (int i = 0; i < 4; i++) t[i] = rk[bytes - 4 + i];
        if (bytes % keylen == 0) {
            u8 tmp = t[0];
            t[0] = AES_SBOX[t[1]] ^ rcon; t[1] = AES_SBOX[t[2]];
            t[2] = AES_SBOX[t[3]]; t[3] = AES_SBOX[tmp];
            rcon = aes_mul(rcon, 2);
        } else if (keylen == 32 && (bytes % keylen) == 16) {
            for (int i = 0; i < 4; i++) t[i] = AES_SBOX[t[i]];
        }
        for (int i = 0; i < 4; i++) { rk[bytes] = (u8)(rk[bytes - keylen] ^ t[i]); bytes++; }
    }
    if (rounds_out) *rounds_out = rounds;
}
static void aes_expand(const u8 key[16], u8 rk[176]) {
    aes_expand_key(key, 16, rk, 0);
}
static void aes_encrypt_r(const u8 *rk, int rounds, const u8 in[16], u8 out[16]) {
    u8 s[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[i];
    for (int r = 1; r <= rounds; r++) {
        for (int i = 0; i < 16; i++) s[i] = AES_SBOX[s[i]];
        u8 t[16];
        t[0]=s[0]; t[1]=s[5]; t[2]=s[10]; t[3]=s[15];
        t[4]=s[4]; t[5]=s[9]; t[6]=s[14]; t[7]=s[3];
        t[8]=s[8]; t[9]=s[13]; t[10]=s[2]; t[11]=s[7];
        t[12]=s[12]; t[13]=s[1]; t[14]=s[6]; t[15]=s[11];
        for (int c = 0; c < 4; c++) {
            int o = c * 4;
            if (r < rounds) {
                u8 a0=t[o],a1=t[o+1],a2=t[o+2],a3=t[o+3];
                s[o]=aes_mul(a0,2)^aes_mul(a1,3)^a2^a3;
                s[o+1]=a0^aes_mul(a1,2)^aes_mul(a2,3)^a3;
                s[o+2]=a0^a1^aes_mul(a2,2)^aes_mul(a3,3);
                s[o+3]=aes_mul(a0,3)^a1^a2^aes_mul(a3,2);
            } else {
                s[o]=t[o]; s[o+1]=t[o+1]; s[o+2]=t[o+2]; s[o+3]=t[o+3];
            }
        }
        for (int i = 0; i < 16; i++) s[i] ^= rk[r * 16 + i];
    }
    for (int i = 0; i < 16; i++) out[i] = s[i];
}
static void aes_encrypt(const u8 rk[176], const u8 in[16], u8 out[16]) {
    aes_encrypt_r(rk, 10, in, out);
}
static void gf_mul128(u8 x[16], const u8 h[16]) {
    u8 z[16], v[16];
    for (int i=0;i<16;i++) { z[i]=0; v[i]=h[i]; }
    for (int i=0;i<128;i++) {
        if ((x[i>>3] >> (7-(i&7))) & 1) for (int j=0;j<16;j++) z[j]^=v[j];
        u8 lsb=v[15]&1;
        for (int j=15;j>0;j--) v[j]=(u8)((v[j]>>1)|(v[j-1]<<7));
        v[0]>>=1;
        if (lsb) v[0]^=0xe1;
    }
    for (int i=0;i<16;i++) x[i]=z[i];
}
static void ghash_block(u8 S[16], const u8 H[16], const u8 blk[16]) {
    for (int i=0;i<16;i++) S[i]^=blk[i];
    gf_mul128(S,H);
}
static void gcm_crypt_n(const u8 *key, u32 keylen, const u8 iv[12], const u8 *aad, u32 alen,
                        const u8 *in, u32 len, u8 *out, u8 tag[16], int is_dec) {
    u8 rk[240], H[16], J0[16], S[16], ctr[16], ks[16], zero[16];
    int rounds = 10;
    for (int i=0;i<16;i++) zero[i]=0;
    aes_expand_key(key, keylen, rk, &rounds);
    aes_encrypt_r(rk, rounds, zero, H);
    for (int i=0;i<12;i++) J0[i]=iv[i];
    J0[12]=0;J0[13]=0;J0[14]=0;J0[15]=1;
    for (int i=0;i<16;i++) ctr[i]=J0[i];
    u32 cnum=2;
    for (u32 done=0; done<len; done+=16) {
        ctr[12]=(u8)(cnum>>24); ctr[13]=(u8)(cnum>>16); ctr[14]=(u8)(cnum>>8); ctr[15]=(u8)cnum;
        aes_encrypt_r(rk, rounds, ctr, ks);
        u32 n=len-done; if (n>16) n=16;
        for (u32 i=0;i<n;i++) out[done+i]=in[done+i]^ks[i];
        cnum++;
    }
    for (int i=0;i<16;i++) S[i]=0;
    u8 blk[16];
    if (alen) {
        for (u32 done=0; done<alen; done+=16) {
            u32 n=alen-done; if (n>16) n=16;
            for (u32 i=0;i<16;i++) blk[i]=(i<n)?aad[done+i]:0;
            ghash_block(S,H,blk);
        }
    }
    const u8 *ct = is_dec ? in : out;
    for (u32 done=0; done<len; done+=16) {
        u32 n=len-done; if (n>16) n=16;
        for (u32 i=0;i<16;i++) blk[i]=(i<n)?ct[done+i]:0;
        ghash_block(S,H,blk);
    }
    for (int i=0;i<16;i++) blk[i]=0;
    u64 abits=(u64)alen*8, cbits=(u64)len*8;
    for (int i=0;i<8;i++) { blk[7-i]=(u8)(abits>>(i*8)); blk[15-i]=(u8)(cbits>>(i*8)); }
    ghash_block(S,H,blk);
    for (int i=0;i<16;i++) ctr[i]=J0[i];
    aes_encrypt_r(rk, rounds, ctr, ks);
    for (int i=0;i<16;i++) tag[i]=S[i]^ks[i];
}
static void gcm_crypt(const u8 key[16], const u8 iv[12], const u8 *aad, u32 alen,
                      const u8 *in, u32 len, u8 *out, u8 tag[16], int is_dec) {
    gcm_crypt_n(key, 16, iv, aad, alen, in, len, out, tag, is_dec);
}
static int gcm_decrypt_n(const u8 *key, u32 keylen, const u8 iv[12], const u8 *aad, u32 alen,
                         const u8 *in, u32 len, u8 tag[16], u8 *out) {
    u8 calc[16];
    gcm_crypt_n(key, keylen, iv, aad, alen, in, len, out, calc, 1);
    u8 diff=0; for (int i=0;i<16;i++) diff|=calc[i]^tag[i];
    return diff==0 ? 0 : -1;
}
static int gcm_decrypt(const u8 key[16], const u8 iv[12], const u8 *aad, u32 alen,
                       const u8 *in, u32 len, u8 tag[16], u8 *out) {
    return gcm_decrypt_n(key, 16, iv, aad, alen, in, len, tag, out);
}

/* ---- ChaCha20-Poly1305 (RFC 8439, TLS_CHACHA20_POLY1305_SHA256) ---- */
static u32 cc_rotl32(u32 x, int n) { return (x << n) | (x >> (32 - n)); }
static u32 pl_load32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void pl_store32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static void chacha20_block(const u8 key[32], u32 counter, const u8 nonce[12], u8 out[64]) {
    u32 st[16], x[16];
    st[0] = 0x61707865u; st[1] = 0x3320646eu; st[2] = 0x79622d32u; st[3] = 0x6b206574u;
    for (int i = 0; i < 8; i++) st[4 + i] = pl_load32(key + i * 4);
    st[12] = counter;
    st[13] = pl_load32(nonce); st[14] = pl_load32(nonce + 4); st[15] = pl_load32(nonce + 8);
    for (int i = 0; i < 16; i++) x[i] = st[i];
#define CC_QR(a,b,c,d) do { \
    x[a] += x[b]; x[d] ^= x[a]; x[d] = cc_rotl32(x[d], 16); \
    x[c] += x[d]; x[b] ^= x[c]; x[b] = cc_rotl32(x[b], 12); \
    x[a] += x[b]; x[d] ^= x[a]; x[d] = cc_rotl32(x[d], 8); \
    x[c] += x[d]; x[b] ^= x[c]; x[b] = cc_rotl32(x[b], 7); } while (0)
    for (int i = 0; i < 10; i++) {
        CC_QR(0, 4, 8, 12); CC_QR(1, 5, 9, 13);
        CC_QR(2, 6, 10, 14); CC_QR(3, 7, 11, 15);
        CC_QR(0, 5, 10, 15); CC_QR(1, 6, 11, 12);
        CC_QR(2, 7, 8, 13); CC_QR(3, 4, 9, 14);
    }
#undef CC_QR
    for (int i = 0; i < 16; i++) pl_store32(out + i * 4, x[i] + st[i]);
}
static void chacha20_xor(const u8 key[32], const u8 nonce[12], u32 counter,
                         const u8 *in, u8 *out, u32 len) {
    u8 block[64]; u32 off = 0, ctr = counter;
    while (off < len) {
        chacha20_block(key, ctr++, nonce, block);
        u32 n = len - off; if (n > 64) n = 64;
        for (u32 i = 0; i < n; i++) out[off + i] = in[off + i] ^ block[i];
        off += n;
    }
}
struct poly_ctx {
    u32 r0, r1, r2, r3, r4;
    u32 h0, h1, h2, h3, h4;
    u32 pad0, pad1, pad2, pad3;
    u8 buf[16]; u32 used;
};
static void poly_init(struct poly_ctx *c, const u8 key[32]) {
    c->r0 = pl_load32(key + 0) & 0x3ffffffu;
    c->r1 = (pl_load32(key + 3) >> 2) & 0x3ffff03u;
    c->r2 = (pl_load32(key + 6) >> 4) & 0x3ffc0ffu;
    c->r3 = (pl_load32(key + 9) >> 6) & 0x3f03fffu;
    c->r4 = (pl_load32(key + 12) >> 8) & 0x00fffffu;
    c->h0 = c->h1 = c->h2 = c->h3 = c->h4 = 0;
    c->pad0 = pl_load32(key + 16); c->pad1 = pl_load32(key + 20);
    c->pad2 = pl_load32(key + 24); c->pad3 = pl_load32(key + 28);
    c->used = 0;
}
static void poly_block(struct poly_ctx *c, const u8 m[16], u32 hibit) {
    u32 h0 = c->h0 + (pl_load32(m + 0) & 0x3ffffffu);
    u32 h1 = c->h1 + ((pl_load32(m + 3) >> 2) & 0x3ffffffu);
    u32 h2 = c->h2 + ((pl_load32(m + 6) >> 4) & 0x3ffffffu);
    u32 h3 = c->h3 + ((pl_load32(m + 9) >> 6) & 0x3ffffffu);
    u32 h4 = c->h4 + ((pl_load32(m + 12) >> 8) | hibit);
    u32 r0 = c->r0, r1 = c->r1, r2 = c->r2, r3 = c->r3, r4 = c->r4;
    u32 s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    u64 d0 = (u64)h0 * r0 + (u64)h1 * s4 + (u64)h2 * s3 + (u64)h3 * s2 + (u64)h4 * s1;
    u64 d1 = (u64)h0 * r1 + (u64)h1 * r0 + (u64)h2 * s4 + (u64)h3 * s3 + (u64)h4 * s2;
    u64 d2 = (u64)h0 * r2 + (u64)h1 * r1 + (u64)h2 * r0 + (u64)h3 * s4 + (u64)h4 * s3;
    u64 d3 = (u64)h0 * r3 + (u64)h1 * r2 + (u64)h2 * r1 + (u64)h3 * r0 + (u64)h4 * s4;
    u64 d4 = (u64)h0 * r4 + (u64)h1 * r3 + (u64)h2 * r2 + (u64)h3 * r1 + (u64)h4 * r0;
    u32 carry;
    carry = (u32)(d0 >> 26); h0 = (u32)d0 & 0x3ffffffu; d1 += carry;
    carry = (u32)(d1 >> 26); h1 = (u32)d1 & 0x3ffffffu; d2 += carry;
    carry = (u32)(d2 >> 26); h2 = (u32)d2 & 0x3ffffffu; d3 += carry;
    carry = (u32)(d3 >> 26); h3 = (u32)d3 & 0x3ffffffu; d4 += carry;
    carry = (u32)(d4 >> 26); h4 = (u32)d4 & 0x3ffffffu; h0 += carry * 5;
    carry = h0 >> 26; h0 &= 0x3ffffffu; h1 += carry;
    c->h0 = h0; c->h1 = h1; c->h2 = h2; c->h3 = h3; c->h4 = h4;
}
static void poly_update(struct poly_ctx *c, const u8 *m, u32 len) {
    if (c->used) {
        u32 take = 16 - c->used; if (take > len) take = len;
        for (u32 i = 0; i < take; i++) c->buf[c->used + i] = m[i];
        c->used += take; m += take; len -= take;
        if (c->used == 16) { poly_block(c, c->buf, 1u << 24); c->used = 0; }
    }
    while (len >= 16) {
        poly_block(c, m, 1u << 24);
        m += 16; len -= 16;
    }
    if (len) {
        for (u32 i = 0; i < len; i++) c->buf[i] = m[i];
        c->used = len;
    }
}
static void poly_finish(struct poly_ctx *c, u8 mac[16]) {
    if (c->used) {
        u8 blk[16];
        for (int i = 0; i < 16; i++) blk[i] = 0;
        for (u32 i = 0; i < c->used; i++) blk[i] = c->buf[i];
        blk[c->used] = 1;
        poly_block(c, blk, 0);
        c->used = 0;
    }
    u32 h0 = c->h0, h1 = c->h1, h2 = c->h2, h3 = c->h3, h4 = c->h4, carry;
    carry = h1 >> 26; h1 &= 0x3ffffffu; h2 += carry;
    carry = h2 >> 26; h2 &= 0x3ffffffu; h3 += carry;
    carry = h3 >> 26; h3 &= 0x3ffffffu; h4 += carry;
    carry = h4 >> 26; h4 &= 0x3ffffffu; h0 += carry * 5;
    carry = h0 >> 26; h0 &= 0x3ffffffu; h1 += carry;
    u32 g0 = h0 + 5; carry = g0 >> 26; g0 &= 0x3ffffffu;
    u32 g1 = h1 + carry; carry = g1 >> 26; g1 &= 0x3ffffffu;
    u32 g2 = h2 + carry; carry = g2 >> 26; g2 &= 0x3ffffffu;
    u32 g3 = h3 + carry; carry = g3 >> 26; g3 &= 0x3ffffffu;
    u32 g4 = h4 + carry - (1u << 26);
    u32 mask = (g4 >> 31) - 1u;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0; h1 = (h1 & mask) | g1; h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3; h4 = (h4 & mask) | g4;
    u32 w0 = h0 | (h1 << 26);
    u32 w1 = (h1 >> 6) | (h2 << 20);
    u32 w2 = (h2 >> 12) | (h3 << 14);
    u32 w3 = (h3 >> 18) | (h4 << 8);
    u64 f = (u64)w0 + c->pad0; w0 = (u32)f;
    f = (u64)w1 + c->pad1 + (f >> 32); w1 = (u32)f;
    f = (u64)w2 + c->pad2 + (f >> 32); w2 = (u32)f;
    f = (u64)w3 + c->pad3 + (f >> 32); w3 = (u32)f;
    pl_store32(mac + 0, w0); pl_store32(mac + 4, w1);
    pl_store32(mac + 8, w2); pl_store32(mac + 12, w3);
}
static void chacha20_poly1305_tag(const u8 key[32], const u8 nonce[12],
                                  const u8 *aad, u32 alen, const u8 *ct, u32 clen,
                                  u8 tag[16]) {
    u8 block[64]; chacha20_block(key, 0, nonce, block);
    struct poly_ctx p; poly_init(&p, block);
    u8 zeros[16]; for (int i = 0; i < 16; i++) zeros[i] = 0;
    poly_update(&p, aad, alen);
    if (alen & 15u) poly_update(&p, zeros, 16u - (alen & 15u));
    poly_update(&p, ct, clen);
    if (clen & 15u) poly_update(&p, zeros, 16u - (clen & 15u));
    u8 lens[16];
    for (int i = 0; i < 8; i++) {
        lens[i] = (u8)((u64)alen >> (i * 8));
        lens[8 + i] = (u8)((u64)clen >> (i * 8));
    }
    poly_update(&p, lens, 16);
    poly_finish(&p, tag);
}
static void chacha20_poly1305_encrypt(const u8 key[32], const u8 nonce[12],
                                      const u8 *aad, u32 alen, const u8 *pt, u32 len,
                                      u8 *ct, u8 tag[16]) {
    chacha20_xor(key, nonce, 1, pt, ct, len);
    chacha20_poly1305_tag(key, nonce, aad, alen, ct, len, tag);
}
static int chacha20_poly1305_decrypt(const u8 key[32], const u8 nonce[12],
                                     const u8 *aad, u32 alen, const u8 *ct, u32 len,
                                     const u8 tag[16], u8 *pt) {
    u8 calc[16]; chacha20_poly1305_tag(key, nonce, aad, alen, ct, len, calc);
    u8 diff = 0; for (int i = 0; i < 16; i++) diff |= (u8)(calc[i] ^ tag[i]);
    if (diff) return -1;
    chacha20_xor(key, nonce, 1, ct, pt, len);
    return 0;
}

/* ---- RSA buyuk tamsayi (4096 bit, 128 limb) ---- */
#define BN_L 128
typedef struct { u32 a[BN_L]; } bn;
static void bn_zero(bn *x) { for (int i=0;i<BN_L;i++) x->a[i]=0; }
static void bn_from_be(const u8 *in, u32 len, bn *x) {
    bn_zero(x);
    for (u32 i=0;i<len;i++) {
        u32 carry=in[i];
        for (int j=0;j<BN_L;j++) {
            u64 cur=((u64)x->a[j]<<8)|carry;
            x->a[j]=(u32)cur; carry=(u32)(cur>>32);
        }
    }
}
static void bn_to_be(const bn *x, u32 len, u8 *out) {
    for (u32 i=0;i<len;i++) out[len-1-i]=(u8)((x->a[i>>2]>>((i&3)*8))&0xff);
}
static int bn_cmp_n(const bn *x, const u32 *m, int n) {
    for (int i=n-1;i>=0;i--) { if (x->a[i]>m[i]) return 1; if (x->a[i]<m[i]) return -1; }
    return 0;
}
static void bn_mulmod(const bn *x, const bn *y, const u32 *m, int n, bn *out) {
    u32 prod[BN_L*2];
    for (int i=0;i<BN_L*2;i++) prod[i]=0;
    for (int i=0;i<n;i++) {
        u64 carry=0;
        for (int j=0;j<n;j++) {
            u64 cur=(u64)x->a[i]*y->a[j]+prod[i+j]+carry;
            prod[i+j]=(u32)cur; carry=cur>>32;
        }
        prod[i+n]=(u32)carry;
    }
    bn rem; bn_zero(&rem);
    for (int bit=2*n*32-1; bit>=0; bit--) {
        u32 inbit=(prod[bit>>5]>>(bit&31))&1u;
        u32 carry=inbit;
        for (int i=0;i<n;i++) {
            u32 nc=rem.a[i]>>31;
            rem.a[i]=(rem.a[i]<<1)|carry; carry=nc;
        }
        int ge=carry?1:0;
        if (!ge) ge=(bn_cmp_n(&rem,m,n)>=0);
        if (ge) {
            u64 borrow=0;
            for (int i=0;i<n;i++) {
                u64 d=(u64)rem.a[i]-m[i]-borrow;
                rem.a[i]=(u32)d; borrow=(d>>32)&1;
            }
        }
    }
    *out=rem;
}
static int rsa_pub_enc(const u8 *in, u32 inlen, const u8 *mod, u32 modlen,
                       u32 exp, u8 *out) {
    int n=(int)((modlen+3)/4);
    if (n<=0 || n>BN_L || exp==0) return -1;
    bn mb; bn_from_be(mod,modlen,&mb);
    bn base,res,tmp; bn_from_be(in,inlen,&base);
    if (bn_cmp_n(&base,mb.a,n)>=0) return -1;
    bn_zero(&res); res.a[0]=1;
    for (int bit=31; bit>=0; bit--) {
        bn_mulmod(&res,&res,mb.a,n,&tmp); res=tmp;
        if ((exp>>bit)&1u) { bn_mulmod(&res,&base,mb.a,n,&tmp); res=tmp; }
    }
    bn_to_be(&res,modlen,out);
    return 0;
}

static int rsa_verify_sha256_msg(const u8 *msg, u32 mlen, const u8 *sig,
                                 u32 siglen, const u8 *mod, u32 modlen, u32 exp) {
    if (!msg || !sig || !mod || modlen < 64 || modlen > 512 || siglen != modlen)
        return -1;
    u8 hash[32]; sha256_buf(msg, mlen, hash);
    u8 dec[512];
    if (rsa_pub_enc(sig, siglen, mod, modlen, exp, dec) != 0) return -1;
    static const u8 di[19] = {0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,
        0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20};
    u32 k = modlen, tlen = 19 + 32;
    if (k < 3 + tlen) return -1;
    if (dec[0] != 0 || dec[1] != 1) return -1;
    u32 ps = k - 3 - tlen;
    for (u32 i = 0; i < ps; i++) if (dec[2 + i] != 0xff) return -1;
    if (dec[2 + ps] != 0) return -1;
    const u8 *t = dec + 3 + ps;
    for (u32 i = 0; i < 19; i++) if (t[i] != di[i]) return -1;
    for (u32 i = 0; i < 32; i++) if (t[19 + i] != hash[i]) return -1;
    return 0;
}

static void sha384_buf(const u8 *p, u32 n, u8 out[48]);
static void sha512_buf(const u8 *p, u32 n, u8 out[64]);
static int rsa_verify_sha384_msg(const u8 *msg, u32 mlen, const u8 *sig,
                                 u32 siglen, const u8 *mod, u32 modlen, u32 exp) {
    if (!msg || !sig || !mod || modlen < 64 || modlen > 512 || siglen != modlen)
        return -1;
    u8 hash[48]; sha384_buf(msg, mlen, hash);
    u8 dec[512];
    if (rsa_pub_enc(sig, siglen, mod, modlen, exp, dec) != 0) return -1;
    static const u8 di[19] = {0x30,0x41,0x30,0x0d,0x06,0x09,0x60,0x86,
        0x48,0x01,0x65,0x03,0x04,0x02,0x02,0x05,0x00,0x04,0x30};
    u32 k = modlen, tlen = 19 + 48;
    if (k < 3 + tlen) return -1;
    if (dec[0] != 0 || dec[1] != 1) return -1;
    u32 ps = k - 3 - tlen;
    for (u32 i = 0; i < ps; i++) if (dec[2 + i] != 0xff) return -1;
    if (dec[2 + ps] != 0) return -1;
    const u8 *t = dec + 3 + ps;
    for (u32 i = 0; i < 19; i++) if (t[i] != di[i]) return -1;
    for (u32 i = 0; i < 48; i++) if (t[19 + i] != hash[i]) return -1;
    return 0;
}
/* Faz 4.27: X.509 sha512WithRSAEncryption (RSA-SHA512) dogrulamasi. */
static int rsa_verify_sha512_msg(const u8 *msg, u32 mlen, const u8 *sig,
                                 u32 siglen, const u8 *mod, u32 modlen, u32 exp) {
    if (!msg || !sig || !mod || modlen < 64 || modlen > 512 || siglen != modlen)
        return -1;
    u8 hash[64]; sha512_buf(msg, mlen, hash);
    u8 dec[512];
    if (rsa_pub_enc(sig, siglen, mod, modlen, exp, dec) != 0) return -1;
    static const u8 di[19] = {0x30,0x51,0x30,0x0d,0x06,0x09,0x60,0x86,
        0x48,0x01,0x65,0x03,0x04,0x02,0x03,0x05,0x00,0x04,0x40};
    u32 k = modlen, tlen = 19 + 64;
    if (k < 3 + tlen) return -1;
    if (dec[0] != 0 || dec[1] != 1) return -1;
    u32 ps = k - 3 - tlen;
    for (u32 i = 0; i < ps; i++) if (dec[2 + i] != 0xff) return -1;
    if (dec[2 + ps] != 0) return -1;
    const u8 *t = dec + 3 + ps;
    for (u32 i = 0; i < 19; i++) if (t[i] != di[i]) return -1;
    for (u32 i = 0; i < 64; i++) if (t[19 + i] != hash[i]) return -1;
    return 0;
}

static u32 pss_hash_len(int hk) { return hk == 0 ? 32 : (hk == 1 ? 48 : 64); }
static void pss_hash_buf(int hk, const u8 *p, u32 n, u8 *out) {
    if (hk == 0) sha256_buf(p, n, out);
    else if (hk == 1) sha384_buf(p, n, out);
    else sha512_buf(p, n, out);
}
static void mgf1_pss(int hk, const u8 *seed, u32 slen, u8 *out, u32 olen) {
    u8 buf[64 + 4], h[64]; u32 hlen = pss_hash_len(hk), done = 0, ctr = 0;
    if (slen > 64) return;
    for (u32 i = 0; i < slen; i++) buf[i] = seed[i];
    while (done < olen) {
        for (int i = 0; i < 4; i++) buf[slen + i] = (u8)(ctr >> (24 - i * 8));
        pss_hash_buf(hk, buf, slen + 4, h);
        u32 n = olen - done; if (n > hlen) n = hlen;
        for (u32 i = 0; i < n; i++) out[done + i] = h[i];
        done += n; ctr++;
    }
}
/* RSASSA-PSS dogrulama: hash, MGF1 hash ve salt uzunlugu parametrik. */
static int rsa_verify_pss_ex(int hk, int mgf_hk, u32 salt_len, const u8 *msg, u32 mlen,
                             const u8 *sig, u32 siglen, const u8 *mod, u32 modlen, u32 exp) {
    if (!msg || !sig || !mod || modlen < 96 || modlen > 512 || siglen != modlen ||
        hk < 0 || hk > 2 || mgf_hk < 0 || mgf_hk > 2 || salt_len > 512)
        return -1;
    int modbits = (int)modlen * 8;
    if (mod[0] & 0x80) modbits = (int)modlen * 8;
    else { int i = 0; while (i < (int)modlen && mod[i] == 0) i++; if (i >= (int)modlen) return -1; int b=(int)mod[i]; int top=0; while ((b & 0x80)==0) { b<<=1; top++; } modbits=(int)(modlen-i)*8-top; }
    int emBits = modbits - 1;
    int emLen = (emBits + 7) / 8;
    if (emLen > (int)modlen) return -1;
    static u8 dec[512];
    if (rsa_pub_enc(sig, siglen, mod, modlen, exp, dec) != 0) return -1;
    int hLen = (int)pss_hash_len(hk), sLen = (int)salt_len;
    if (emLen < 2 + hLen + sLen) return -1;
    const u8 *em = dec + (modlen - (u32)emLen);
    if (em[emLen - 1] != 0xbc) return -1;
    int dbLen = emLen - hLen - 1;
    if (em[0] & 0x80) return -1; /* emBits < emLen*8 */
    const u8 *maskedDB = em;
    const u8 *H = em + dbLen;
    static u8 dbMask[512], DB[512];
    mgf1_pss(mgf_hk, H, (u32)hLen, dbMask, (u32)dbLen);
    for (int i = 0; i < dbLen; i++) DB[i] = (u8)(maskedDB[i] ^ dbMask[i]);
    int unused = 8 * emLen - emBits;
    if (unused > 0) DB[0] &= (u8)(0xFF >> unused);
    int psLen = dbLen - sLen - 1;
    if (psLen < 0) return -1;
    for (int i = 0; i < psLen; i++) if (DB[i] != 0) return -1;
    if (DB[psLen] != 0x01) return -1;
    const u8 *salt = DB + psLen + 1;
    static u8 mHash[64], mprime[8 + 64 + 512], H2[64];
    pss_hash_buf(hk, msg, mlen, mHash);
    for (int i = 0; i < 8; i++) mprime[i] = 0;
    for (int i = 0; i < hLen; i++) mprime[8 + i] = mHash[i];
    for (int i = 0; i < sLen; i++) mprime[8 + hLen + i] = salt[i];
    pss_hash_buf(hk, mprime, (u32)(8 + hLen + sLen), H2);
    u8 diff = 0; for (int i = 0; i < hLen; i++) diff |= (u8)(H[i] ^ H2[i]);
    return diff == 0 ? 0 : -1;
}
static int rsa_verify_pss(int hk, const u8 *msg, u32 mlen, const u8 *sig,
                          u32 siglen, const u8 *mod, u32 modlen, u32 exp) {
    if (hk < 0 || hk > 2) return -1;
    return rsa_verify_pss_ex(hk, hk, pss_hash_len(hk), msg, mlen, sig, siglen,
                             mod, modlen, exp);
}

/* ---- DER / X.509 ---- */
struct x509 {
    const u8 *tbs; u32 tbs_len;
    const u8 *sig; u32 sig_len;
    const u8 *sig_oid; u32 sig_oid_len;
    const u8 *issuer; u32 issuer_len;
    const u8 *subject; u32 subject_len;
    const u8 *spki; u32 spki_len;
    const u8 *san; u32 san_len;
    const u8 *nc; u32 nc_len;
    u8 serial[20]; u32 serial_len;
    char cn[64];
    i64 not_before, not_after;
    u32 path_len;
    u16 ku_bits;
    int has_validity, has_bc, is_ca, has_pathlen, has_ku, has_san;
    int has_nc, has_eku, has_server_auth;
    int has_pss_params, pss_hash, pss_mgf_hash;
    u32 pss_salt_len;
    char cdp_uri[160];
    int has_cdp;
};
struct x509_crl {
    const u8 *tbs; u32 tbs_len;
    const u8 *sig; u32 sig_len;
    const u8 *sig_oid; u32 sig_oid_len;
    const u8 *issuer; u32 issuer_len;
    const u8 *revoked; u32 revoked_len;
    i64 this_update, next_update;
    int has_this, has_next, has_revoked;
    int has_delta, has_crl_number;
    u8 delta_base[20]; u32 delta_base_len;
    u8 crl_number[20]; u32 crl_number_len;
};
static int der_tlv(const u8 *p, const u8 *end, u8 *tag, const u8 **val, u32 *len, const u8 **raw, u32 *rawlen) {
    if (p+2>end) return -1;
    const u8 *s=p; u8 t=*p++; u32 l=*p++;
    if (l&0x80) {
        u32 nb=l&0x7f; if (nb==0||nb>4||p+nb>end) return -1;
        l=0; for (u32 i=0;i<nb;i++) l=(l<<8)|*p++;
    }
    if (p+l>end) return -1;
    if (tag) *tag=t; if (val) *val=p; if (len) *len=l;
    if (raw) *raw=s; if (rawlen) *rawlen=(u32)((p+l)-s);
    return 0;
}
static const u8 OID_RSA_ENC[9]={0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x01};
static const u8 OID_SHA256_RSA[9]={0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x0b};
static const u8 OID_SHA384_RSA[9]={0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x0c};
static const u8 OID_SHA512_RSA[9]={0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x0d};
static const u8 OID_RSASSA_PSS[9]={0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x0a};
static const u8 OID_MGF1[9]={0x2a,0x86,0x48,0x86,0xf7,0x0d,0x01,0x01,0x08};
static const u8 OID_HASH_SHA256[9]={0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x01};
static const u8 OID_HASH_SHA384[9]={0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x02};
static const u8 OID_HASH_SHA512[9]={0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x03};
static const u8 OID_OCSP_BASIC[9]={0x2b,0x06,0x01,0x05,0x05,0x07,0x30,0x01,0x01};
static const u8 OID_ECDSA_SHA256[8]={0x2a,0x86,0x48,0xce,0x3d,0x04,0x03,0x02};
static const u8 OID_ECDSA_SHA384[8]={0x2a,0x86,0x48,0xce,0x3d,0x04,0x03,0x03};
static const u8 OID_ECDSA_SHA512[8]={0x2a,0x86,0x48,0xce,0x3d,0x04,0x03,0x04};
static const u8 OID_EKU_SERVER_AUTH[8]={0x2b,0x06,0x01,0x05,0x05,0x07,0x03,0x01};
static const u8 OID_EKU_ANY[4]={0x55,0x1d,0x25,0x00};
static int bw_eq(const u8 *a, u32 al, const u8 *b, u32 bl) {
    if (al!=bl) return 0; for (u32 i=0;i<al;i++) if (a[i]!=b[i]) return 0; return 1;
}
/* Faz 4.21: X.509 gecerlilik tarihi + basicConstraints/keyUsage/SAN. */
static int x509_d2(const u8 *p) {
    if (p[0]<'0'||p[0]>'9'||p[1]<'0'||p[1]>'9') return -1;
    return (p[0]-'0')*10 + (p[1]-'0');
}
static int x509_d4(const u8 *p) {
    int a=x509_d2(p), b=x509_d2(p+2);
    return (a<0||b<0) ? -1 : a*100 + b;
}
static i64 x509_parse_time(const u8 *p, u32 len) {
    int year, mon, day, hour, min, sec;
    if (len == 13 && p[12] == 'Z') {
        int yy = x509_d2(p);
        if (yy < 0) return -1;
        year = (yy >= 50) ? 1900 + yy : 2000 + yy;
        mon = x509_d2(p+2); day = x509_d2(p+4); hour = x509_d2(p+6);
        min = x509_d2(p+8); sec = x509_d2(p+10);
    } else if (len == 15 && p[14] == 'Z') {
        year = x509_d4(p);
        mon = x509_d2(p+4); day = x509_d2(p+6); hour = x509_d2(p+8);
        min = x509_d2(p+10); sec = x509_d2(p+12);
    } else return -1;
    if (year < 1970 || mon < 1 || mon > 12 || day < 1 || day > 31 ||
        hour < 0 || hour > 23 || min < 0 || min > 59 || sec < 0 || sec > 60)
        return -1;
    int y = year - (mon <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (unsigned)(mon + (mon > 2 ? -3 : 9)) + 2u) / 5u +
                   (unsigned)day - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    long days = (long)era * 146097L + (long)doe - 719468L;
    if (days < 0) return -1;
    return (i64)days * 86400LL + (i64)hour * 3600LL + (i64)min * 60LL + sec;
}
static i64 x509_now_epoch(void) {
    struct timespec ts;
    if (u_clock_gettime(1, &ts) != 0) return -1;
    return ts.tv_sec;
}
static void x509_parse_extensions(struct x509 *c, const u8 *val, u32 len) {
    const u8 *p = val, *end = val + len, *seq; u32 seqlen; u8 tag;
    if (der_tlv(p, end, &tag, &seq, &seqlen, 0, 0) != 0 || tag != 0x30) return;
    p = seq; end = seq + seqlen;
    while (p < end) {
        const u8 *ext, *eraw; u32 extlen, erawlen;
        if (der_tlv(p, end, &tag, &ext, &extlen, &eraw, &erawlen) != 0 || tag != 0x30) return;
        p += erawlen;
        const u8 *q = ext, *qe = ext + extlen, *oid, *v; u32 oidlen, vlen;
        u8 t2; const u8 *vr; u32 vrlen;
        if (der_tlv(q, qe, &t2, &oid, &oidlen, 0, 0) != 0 || t2 != 0x06) continue;
        q = oid + oidlen;
        if (q >= qe) continue;
        if (der_tlv(q, qe, &t2, &v, &vlen, &vr, &vrlen) != 0) continue;
        if (t2 == 0x01) { /* critical BOOLEAN; yoksa dogrudan OCTET STRING */
            q += vrlen;
            if (der_tlv(q, qe, &t2, &v, &vlen, &vr, &vrlen) != 0) continue;
        }
        if (t2 != 0x04) continue;
        if (!(oidlen == 3 && oid[0] == 0x55 && oid[1] == 0x1d)) continue;
        if (oid[2] == 0x13) { /* basicConstraints */
            const u8 *bp = v, *be = v + vlen, *bs; u32 bsl; u8 bt;
            if (der_tlv(bp, be, &bt, &bs, &bsl, 0, 0) == 0 && bt == 0x30) {
                c->has_bc = 1; bp = bs; be = bs + bsl;
                if (bp < be) {
                    const u8 *bv, *br; u32 bvl, brl;
                    if (der_tlv(bp, be, &bt, &bv, &bvl, &br, &brl) == 0) {
                        if (bt == 0x01 && bvl >= 1) { c->is_ca = (bv[0] != 0); bp += brl; }
                        if (bp < be && der_tlv(bp, be, &bt, &bv, &bvl, &br, &brl) == 0 &&
                            bt == 0x02) {
                            u32 pl = 0;
                            for (u32 i = 0; i < bvl && i < 4; i++) pl = (pl << 8) | bv[i];
                            c->has_pathlen = 1; c->path_len = pl;
                        }
                    }
                }
            }
        } else if (oid[2] == 0x0f) { /* keyUsage */
            const u8 *bp = v, *be = v + vlen, *bs; u32 bsl; u8 bt;
            if (der_tlv(bp, be, &bt, &bs, &bsl, 0, 0) == 0 && bt == 0x03 && bsl >= 2) {
                c->has_ku = 1; c->ku_bits = 0;
                u32 nbits = (bsl - 1) * 8 - bs[0];
                for (u32 b = 0; b < nbits && b < 16; b++)
                    if (bs[1 + (b >> 3)] & (0x80u >> (b & 7))) c->ku_bits |= (u16)(1u << b);
            }
        } else if (oid[2] == 0x11) { /* subjectAltName */
            const u8 *bp = v, *be = v + vlen, *bs; u32 bsl; u8 bt;
            if (der_tlv(bp, be, &bt, &bs, &bsl, 0, 0) == 0 && bt == 0x30) {
                c->has_san = 1; c->san = bs; c->san_len = bsl;
            }
        } else if (oid[2] == 0x1f) { /* Faz 4.32: cRLDistributionPoints */
            const u8 *bp = v, *be = v + vlen, *bs; u32 bsl; u8 bt;
            if (der_tlv(bp, be, &bt, &bs, &bsl, 0, 0) != 0 || bt != 0x30) continue;
            const u8 *q = bs, *qe = bs + bsl;
            while (q < qe) {
                const u8 *dp, *dpraw; u32 dpl, dprl; u8 dt;
                if (der_tlv(q, qe, &dt, &dp, &dpl, &dpraw, &dprl) != 0 || dt != 0x30)
                    break;
                q += dprl;
                const u8 *r = dp, *re = dp + dpl;
                while (r < re) {
                    const u8 *f, *fraw; u32 fl, frl; u8 ft;
                    if (der_tlv(r, re, &ft, &f, &fl, &fraw, &frl) != 0) break;
                    r += frl;
                    if (ft != 0xA0) continue;
                    const u8 *dn, *dnraw; u32 dnl, dnrl; u8 dnt;
                    if (der_tlv(f, f + fl, &dnt, &dn, &dnl, &dnraw, &dnrl) != 0 ||
                        dnt != 0xA0) continue;
                    const u8 *gn = dn, *gne = dn + dnl;
                    while (gn < gne && !c->has_cdp) {
                        const u8 *g, *graw; u32 gl, grl; u8 gt;
                        if (der_tlv(gn, gne, &gt, &g, &gl, &graw, &grl) != 0) break;
                        gn += grl;
                        if (gt != 0x86 || gl == 0 || gl >= sizeof(c->cdp_uri)) continue;
                        for (u32 i = 0; i < gl; i++) c->cdp_uri[i] = (char)g[i];
                        c->cdp_uri[gl] = 0;
                        c->has_cdp = 1;
                    }
                    if (c->has_cdp) break;
                }
                if (c->has_cdp) break;
            }
        } else if (oid[2] == 0x25) { /* Faz 4.26: extKeyUsage */
            const u8 *bp = v, *be = v + vlen, *bs; u32 bsl; u8 bt;
            c->has_eku = 1; c->has_server_auth = 0;
            if (der_tlv(bp, be, &bt, &bs, &bsl, 0, 0) == 0 && bt == 0x30) {
                const u8 *q = bs, *qe = bs + bsl, *ov; u32 ovl; u8 ot;
                while (q < qe) {
                    if (der_tlv(q, qe, &ot, &ov, &ovl, 0, 0) != 0 || ot != 0x06) break;
                    if (bw_eq(ov, ovl, OID_EKU_SERVER_AUTH, sizeof(OID_EKU_SERVER_AUTH)) ||
                        bw_eq(ov, ovl, OID_EKU_ANY, sizeof(OID_EKU_ANY)))
                        c->has_server_auth = 1;
                    q = ov + ovl;
                }
            }
        } else if (oid[2] == 0x1e) { /* Faz 4.26: nameConstraints */
            c->has_nc = 1; c->nc = v; c->nc_len = vlen;
        }
    }
}
/* Faz 4.30: X.509 RSASSA-PSS-params (SHA-256/384/512 + MGF1 + salt/trailer). */
static int x509_hash_algid(const u8 *alg, u32 len) {
    const u8 *p = alg, *end = alg + len, *v, *oid; u32 vl, ol; u8 tag;
    if (der_tlv(p, end, &tag, &v, &vl, 0, 0) != 0 || tag != 0x30) return -1;
    p = v; end = v + vl;
    if (der_tlv(p, end, &tag, &oid, &ol, 0, 0) != 0 || tag != 0x06) return -1;
    if (bw_eq(oid, ol, OID_HASH_SHA256, sizeof(OID_HASH_SHA256))) return 0;
    if (bw_eq(oid, ol, OID_HASH_SHA384, sizeof(OID_HASH_SHA384))) return 1;
    if (bw_eq(oid, ol, OID_HASH_SHA512, sizeof(OID_HASH_SHA512))) return 2;
    return -1;
}
static int x509_parse_pss_params(struct x509 *c, const u8 *params, u32 plen) {
    const u8 *p = params, *end = params + plen, *outer, *oraw;
    u32 outerlen, orawlen; u8 tag;
    if (der_tlv(p, end, &tag, &outer, &outerlen, &oraw, &orawlen) != 0 ||
        tag != 0x30 || oraw + orawlen != end) return -1;
    const u8 *q = outer, *qe = outer + outerlen;
    int hash_id = -1, mgf_hash = -1;
    u32 salt = 20; /* RFC 8017 varsayilani; SHA-1 desteklenmedigi icin hash zorunlu */
    while (q < qe) {
        const u8 *f, *raw; u32 fl, rawlen;
        if (der_tlv(q, qe, &tag, &f, &fl, &raw, &rawlen) != 0) return -1;
        q += rawlen;
        if (tag == 0xA0) {
            const u8 *ival, *iraw; u32 ivl, irawlen; u8 it;
            if (der_tlv(f, f + fl, &it, &ival, &ivl, &iraw, &irawlen) != 0 || it != 0x30)
                return -1;
            hash_id = x509_hash_algid(iraw, irawlen);
            if (hash_id < 0) return -1;
        } else if (tag == 0xA1) {
            const u8 *val, *mraw, *moid; u32 vl, mrawlen, mol; u8 mt;
            if (der_tlv(f, f + fl, &mt, &val, &vl, &mraw, &mrawlen) != 0 || mt != 0x30)
                return -1;
            const u8 *mp = val, *me = val + vl;
            if (der_tlv(mp, me, &mt, &moid, &mol, &mraw, &mrawlen) != 0 || mt != 0x06)
                return -1;
            if (!bw_eq(moid, mol, OID_MGF1, sizeof(OID_MGF1))) return -1;
            mp += mrawlen;
            if (der_tlv(mp, me, &mt, &val, &vl, &mraw, &mrawlen) != 0 || mt != 0x30)
                return -1;
            mgf_hash = x509_hash_algid(mraw, mrawlen);
            if (mgf_hash < 0) return -1;
        } else if (tag == 0xA2) {
            const u8 *iv, *iraw; u32 ivl, irawlen; u8 it;
            if (der_tlv(f, f + fl, &it, &iv, &ivl, &iraw, &irawlen) != 0 ||
                it != 0x02 || ivl < 1 || ivl > 4) return -1;
            u32 sv = 0;
            for (u32 i = 0; i < ivl; i++) sv = (sv << 8) | iv[i];
            if (sv > 512) return -1;
            salt = sv;
        } else if (tag == 0xA3) {
            const u8 *iv, *iraw; u32 ivl, irawlen; u8 it;
            if (der_tlv(f, f + fl, &it, &iv, &ivl, &iraw, &irawlen) != 0 ||
                it != 0x02 || ivl != 1 || iv[0] != 1) return -1;
        } else {
            return -1;
        }
    }
    if (hash_id < 0 || mgf_hash < 0) return -1;
    c->pss_hash = hash_id;
    c->pss_mgf_hash = mgf_hash;
    c->pss_salt_len = salt;
    c->has_pss_params = 1;
    return 0;
}
static int x509_parse(const u8 *der, u32 len, struct x509 *c) {
    for (u32 i=0;i<sizeof(*c);i++) ((u8*)c)[i]=0;
    const u8 *outer; u32 olen; u8 tag;
    if (der_tlv(der,der+len,&tag,&outer,&olen,0,0)!=0 || tag!=0x30) return -1;
    const u8 *p=outer, *end=outer+olen;
    const u8 *tbs_raw; u32 tbs_rawlen, tbslen;
    if (der_tlv(p,end,&tag,&c->tbs,&tbslen,&tbs_raw,&tbs_rawlen)!=0 || tag!=0x30) return -1;
    c->tbs=tbs_raw; c->tbs_len=tbs_rawlen; p=c->tbs+tbs_rawlen; /* re-evaluate tbs content */
    const u8 *tbs_val=c->tbs; u32 tbs_hdr=(u32)(tbslen?0:0);
    (void)tbs_hdr;
    /* tbs raw = tag/len + content; content pointer from der_tlv was overwritten; recompute */
    const u8 *dummy_val; u32 dummy_len;
    der_tlv(tbs_raw, end, &tag, &dummy_val, &dummy_len, 0, 0);
    tbs_val=dummy_val; (void)tbs_val;
    /* parse algorithm */
    const u8 *alg, *sigbits; u32 alglen, sblen;
    if (der_tlv(p,end,&tag,&alg,&alglen,0,0)!=0 || tag!=0x30) return -1;
    p=alg+alglen;
    {
        const u8 *q=alg, *qe=alg+alglen, *oid; u32 oidlen;
        if (der_tlv(q,qe,&tag,&oid,&oidlen,0,0)!=0 || tag!=0x06) return -1;
        c->sig_oid=oid; c->sig_oid_len=oidlen;
        q = oid + oidlen;
        if (bw_eq(oid,oidlen,OID_RSASSA_PSS,sizeof(OID_RSASSA_PSS)) && q < qe)
            (void)x509_parse_pss_params(c, q, (u32)(qe - q));
    }
    if (der_tlv(p,end,&tag,&sigbits,&sblen,0,0)!=0 || tag!=0x03 || sblen<2) return -1;
    c->sig=sigbits+1; c->sig_len=sblen-1;
    /* tbs fields */
    const u8 *q; u32 qlen;
    const u8 *tv; u32 tlen;
    der_tlv(tbs_raw, end, &tag, &tv, &tlen, 0, 0);
    q=tv; const u8 *qe=tv+tlen;
    const u8 *fval; u32 flen, frawlen; const u8 *fraw;
    int idx=0;
    while (q<qe) {
        if (der_tlv(q,qe,&tag,&fval,&flen,&fraw,&frawlen)!=0) return -1;
        q+=frawlen;
        if (idx==0 && tag==0xA0) continue; /* version */
        if (idx==0) { idx=1; continue; } /* serial (after version count) */
        /* simplest: identify by field count after optional version */
        break;
    }
    /* redo with explicit counters: 0 serial,1 sigalg,2 issuer,3 validity,4 subject,5 spki */
    q=tv; int fld=0; int seen_ver=0;
    while (q<qe) {
        if (der_tlv(q,qe,&tag,&fval,&flen,&fraw,&frawlen)!=0) return -1;
        q+=frawlen;
        if (!seen_ver && tag==0xA0) { seen_ver=1; continue; }
        if (fld==0) {
            const u8 *sv=fval; u32 svl=flen;
            while (svl>1 && *sv==0) { sv++; svl--; }
            if (svl<=sizeof(c->serial)) {
                for (u32 si=0; si<svl; si++) c->serial[si]=sv[si];
                c->serial_len=svl;
            }
        }
        else if (fld==2) { c->issuer=fraw; c->issuer_len=frawlen; }
        else if (fld==3) {
            const u8 *vp,*ve,*t1,*t2; u32 vpl,t1l,t2l; u8 vt;
            if (der_tlv(fraw,fraw+frawlen,&vt,&vp,&vpl,0,0)==0 && vt==0x30) {
                ve=vp+vpl;
                if (der_tlv(vp,ve,&vt,&t1,&t1l,0,0)==0 && (vt==0x17||vt==0x18)) {
                    const u8 *p2=t1+t1l;
                    if (der_tlv(p2,ve,&vt,&t2,&t2l,0,0)==0 && (vt==0x17||vt==0x18)) {
                        i64 nb=x509_parse_time(t1,t1l), na=x509_parse_time(t2,t2l);
                        if (nb>=0 && na>=0) { c->not_before=nb; c->not_after=na; c->has_validity=1; }
                    }
                }
            }
        }
        else if (fld==4) { c->subject=fraw; c->subject_len=frawlen; }
        else if (fld==5) { c->spki=fraw; c->spki_len=frawlen; }
        if (tag==0xA3) x509_parse_extensions(c,fval,flen);
        fld++;
    }
    if (!c->subject || !c->spki) return -1;
    /* subject CN = OID 55 04 03 */
    {
        const u8 *s=fval; (void)s;
        const u8 *sp=c->subject + 2; const u8 *spe=c->subject+c->subject_len;
        for (const u8 *x=sp; x+9<spe; x++) {
            if (x[0]==0x06 && x[1]==0x03 && x[2]==0x55 && x[3]==0x04 && x[4]==0x03) {
                const u8 *v=x+5; u8 vt=v[0]; u32 vl=v[1];
                if ((vt==0x0c||vt==0x13||vt==0x16) && v+2+vl<=spe) {
                    u32 n=vl<63?vl:63; for (u32 i=0;i<n;i++) c->cn[i]=(char)v[2+i];
                    c->cn[n]=0; break;
                }
            }
        }
    }
    return 0;
}
/* Faz 4.31: X.509 CRL (DER) ayrıştırıcı. */
static int x509_parse_crl(const u8 *der, u32 len, struct x509_crl *c) {
    for (u32 i = 0; i < sizeof(*c); i++) ((u8 *)c)[i] = 0;
    const u8 *outer, *tbs_val, *tbs_raw, *alg, *sigbits; u8 tag;
    const u8 *outer_alg; u32 outer_alg_len;
    u32 olen, tbslen, tbsrawlen, alglen, sblen;
    if (der_tlv(der, der + len, &tag, &outer, &olen, 0, 0) != 0 || tag != 0x30)
        return -1;
    const u8 *p = outer, *end = outer + olen;
    if (der_tlv(p, end, &tag, &tbs_val, &tbslen, &tbs_raw, &tbsrawlen) != 0 || tag != 0x30)
        return -1;
    c->tbs = tbs_raw; c->tbs_len = tbsrawlen;
    p += tbsrawlen;
    if (der_tlv(p, end, &tag, &alg, &alglen, &outer_alg, &outer_alg_len) != 0 || tag != 0x30)
        return -1;
    p += outer_alg_len;
    {
        const u8 *q = alg, *qe = alg + alglen, *oid; u32 ol;
        if (der_tlv(q, qe, &tag, &oid, &ol, 0, 0) != 0 || tag != 0x06) return -1;
        c->sig_oid = oid; c->sig_oid_len = ol;
    }
    if (der_tlv(p, end, &tag, &sigbits, &sblen, 0, 0) != 0 || tag != 0x03 || sblen < 2 ||
        sigbits[0] != 0) return -1;
    c->sig = sigbits + 1; c->sig_len = sblen - 1;
    /* TBSCertList */
    p = tbs_val; end = tbs_val + tbslen;
    const u8 *v, *raw; u32 vl, rawlen;
    if (der_tlv(p, end, &tag, &v, &vl, &raw, &rawlen) != 0) return -1;
    p += rawlen;
    if (tag == 0x02) { /* optional version INTEGER */
        if (der_tlv(p, end, &tag, &v, &vl, &raw, &rawlen) != 0) return -1;
        p += rawlen;
    }
    if (tag != 0x30) return -1; /* signature AlgorithmIdentifier */
    if (!bw_eq(raw, rawlen, outer_alg, outer_alg_len)) return -1;
    if (der_tlv(p, end, &tag, &v, &vl, &raw, &rawlen) != 0 || tag != 0x30) return -1;
    c->issuer = raw; c->issuer_len = rawlen; p += rawlen;
    if (der_tlv(p, end, &tag, &v, &vl, &raw, &rawlen) != 0 ||
        (tag != 0x17 && tag != 0x18)) return -1;
    c->this_update = x509_parse_time(v, vl);
    if (c->this_update < 0) return -1;
    c->has_this = 1; p += rawlen;
    if (p < end) {
        const u8 *v2, *r2; u32 vl2, rl2; u8 t2;
        if (der_tlv(p, end, &t2, &v2, &vl2, &r2, &rl2) != 0) return -1;
        if (t2 == 0x17 || t2 == 0x18) {
            c->next_update = x509_parse_time(v2, vl2);
            if (c->next_update < 0) return -1;
            c->has_next = 1; p += rl2;
        }
    }
    if (p < end) {
        const u8 *v3, *r3; u32 vl3, rl3; u8 t3;
        if (der_tlv(p, end, &t3, &v3, &vl3, &r3, &rl3) != 0) return -1;
        if (t3 == 0x30) {
            c->revoked = v3; c->revoked_len = vl3; c->has_revoked = 1; p += rl3;
        }
    }
    while (p < end) { /* crlExtensions [0] EXPLICIT */
        const u8 *v4, *r4; u32 vl4, rl4; u8 t4;
        if (der_tlv(p, end, &t4, &v4, &vl4, &r4, &rl4) != 0 || t4 != 0xA0) return -1;
        p += rl4;
        const u8 *es, *esraw; u32 esl, esrawl; u8 et;
        if (der_tlv(v4, v4+vl4, &et, &es, &esl, &esraw, &esrawl) != 0 || et != 0x30)
            return -1;
        const u8 *ep = es, *epe = es + esl;
        while (ep < epe) {
            const u8 *ext, *extraw; u32 extl, extrawl;
            if (der_tlv(ep, epe, &et, &ext, &extl, &extraw, &extrawl) != 0 || et != 0x30)
                return -1;
            ep += extrawl;
            const u8 *q2 = ext, *qe2 = ext + extl, *oid2, *vv; u32 oid2l, vvl; u8 tt;
            const u8 *vvraw; u32 vvrawl;
            if (der_tlv(q2, qe2, &tt, &oid2, &oid2l, 0, 0) != 0 || tt != 0x06) return -1;
            q2 = oid2 + oid2l;
            if (der_tlv(q2, qe2, &tt, &vv, &vvl, &vvraw, &vvrawl) != 0) return -1;
            if (tt == 0x01) { /* critical BOOLEAN */
                q2 += vvrawl;
                if (der_tlv(q2, qe2, &tt, &vv, &vvl, &vvraw, &vvrawl) != 0) return -1;
            }
            if (tt != 0x04) continue;
            int is_num = (oid2l==3 && oid2[0]==0x55 && oid2[1]==0x1d && oid2[2]==0x14);
            int is_delta = (oid2l==3 && oid2[0]==0x55 && oid2[1]==0x1d && oid2[2]==0x1b);
            if (!is_num && !is_delta) continue;
            const u8 *iv, *iraw; u32 ivl, irawl; u8 it;
            if (der_tlv(vv, vv+vvl, &it, &iv, &ivl, &iraw, &irawl) != 0 || it != 0x02)
                return -1;
            while (ivl > 1 && *iv == 0) { iv++; ivl--; }
            if (ivl > 20) return -1;
            if (is_num) {
                for (u32 i = 0; i < ivl; i++) c->crl_number[i] = iv[i];
                c->crl_number_len = ivl; c->has_crl_number = 1;
            } else {
                for (u32 i = 0; i < ivl; i++) c->delta_base[i] = iv[i];
                c->delta_base_len = ivl; c->has_delta = 1;
            }
        }
    }
    return 0;
}
static int x509_ci_eq(const char *a, const char *b) {
    while (*a && *b) {
        char x=*a++, y=*b++;
        if (x>='A'&&x<='Z') x=(char)(x+32);
        if (y>='A'&&y<='Z') y=(char)(y+32);
        if (x!=y) return 0;
    }
    return *a==0 && *b==0;
}
static int x509_ipv4(const char *s, u8 out[4]) {
    for (int part=0; part<4; part++) {
        int v=0, any=0;
        while (*s>='0'&&*s<='9') { v=v*10+(*s-'0'); if (v>255) return 0; s++; any=1; }
        if (!any) return 0;
        out[part]=(u8)v;
        if (part<3) { if (*s!='.') return 0; s++; }
        else if (*s) return 0;
    }
    return 1;
}
static int x509_host_match(const struct x509 *leaf, const char *host) {
    if (!host || !host[0]) return 0;
    if (leaf->has_san) {
        u8 ip[4]; int is_ip = x509_ipv4(host, ip);
        const u8 *p=leaf->san, *end=p+leaf->san_len;
        while (p<end) {
            const u8 *gn, *raw; u32 gnl, rawlen; u8 gt;
            if (der_tlv(p,end,&gt,&gn,&gnl,&raw,&rawlen)!=0) break;
            p += rawlen;
            if (is_ip && gt==0x87 && gnl==4) {
                if (gn[0]==ip[0]&&gn[1]==ip[1]&&gn[2]==ip[2]&&gn[3]==ip[3]) return 1;
            } else if (!is_ip && gt==0x82 && gnl>0 && gnl<128) {
                char name[128];
                for (u32 i=0;i<gnl;i++) name[i]=(char)gn[i];
                name[gnl]=0;
                if (name[0]=='*' && name[1]=='.' && strlen(name)>2) {
                    const char *suf=name+1;
                    u32 hl=(u32)strlen(host), sl=(u32)strlen(suf);
                    if (hl>sl && x509_ci_eq(host+hl-sl, suf)) {
                        int ok=1;
                        for (u32 k=0;k<hl-sl;k++) if (host[k]=='.') { ok=0; break; }
                        if (ok) return 1;
                    }
                } else if (x509_ci_eq(host, name)) return 1;
            }
        }
        return 0; /* SAN varsa CN'e geri donulmez */
    }
    return leaf->cn[0] && x509_ci_eq(host, leaf->cn);
}
static int x509_pubkey(const struct x509 *c, const u8 **n_out, u32 *n_len, u32 *exp_out) {
    const u8 *p=c->spki, *end=p+c->spki_len, *v; u32 vl; u8 tag;
    if (der_tlv(p,end,&tag,&v,&vl,0,0)!=0 || tag!=0x30) return -1;
    p=v; end=v+vl;
    const u8 *alg; u32 alglen;
    if (der_tlv(p,end,&tag,&alg,&alglen,0,0)!=0 || tag!=0x30) return -1;
    p=alg+alglen;
    {
        const u8 *q=alg, *qe=alg+alglen, *oid; u32 oidlen;
        if (der_tlv(q,qe,&tag,&oid,&oidlen,0,0)!=0 || tag!=0x06) return -1;
        if (!bw_eq(oid,oidlen,OID_RSA_ENC,sizeof(OID_RSA_ENC))) return -1;
    }
    const u8 *bs; u32 bsl;
    if (der_tlv(p,end,&tag,&bs,&bsl,0,0)!=0 || tag!=0x03 || bsl<3) return -1;
    p=bs+1; end=bs+bsl;
    const u8 *rs; u32 rsl;
    if (der_tlv(p,end,&tag,&rs,&rsl,0,0)!=0 || tag!=0x30) return -1;
    p=rs; end=rs+rsl;
    const u8 *nv; u32 nl;
    if (der_tlv(p,end,&tag,&nv,&nl,0,0)!=0 || tag!=0x02) return -1;
    p=nv+nl;
    const u8 *ev; u32 el;
    if (der_tlv(p,end,&tag,&ev,&el,0,0)!=0 || tag!=0x02) return -1;
    while (nl>1 && *nv==0) { nv++; nl--; }
    u32 e=0; for (u32 i=0;i<el;i++) e=(e<<8)|ev[i];
    *n_out=nv; *n_len=nl; *exp_out=e;
    return 0;
}
static int rsa_verify_cert(const struct x509 *child, const struct x509 *ca) {
    const u8 *mn; u32 mlen; u32 exp=0;
    if (x509_pubkey(ca,&mn,&mlen,&exp)!=0) return -1;
    /* Faz 4.27: SHA-256/384/512 PKCS#1 v1.5 sertifika imzalari. */
    if (bw_eq(child->sig_oid,child->sig_oid_len,OID_SHA256_RSA,sizeof(OID_SHA256_RSA)))
        return rsa_verify_sha256_msg(child->tbs,child->tbs_len,child->sig,child->sig_len,mn,mlen,exp);
    if (bw_eq(child->sig_oid,child->sig_oid_len,OID_SHA384_RSA,sizeof(OID_SHA384_RSA)))
        return rsa_verify_sha384_msg(child->tbs,child->tbs_len,child->sig,child->sig_len,mn,mlen,exp);
    if (bw_eq(child->sig_oid,child->sig_oid_len,OID_SHA512_RSA,sizeof(OID_SHA512_RSA)))
        return rsa_verify_sha512_msg(child->tbs,child->tbs_len,child->sig,child->sig_len,mn,mlen,exp);
    return -1;
}

/* ---- ECDSA P-256 (prime256v1) dogrulama (TLS 1.3 CertificateVerify) ---- */
static const u32 P256_P[8] = {
    0xffffffffu,0xffffffffu,0xffffffffu,0x00000000u,
    0x00000000u,0x00000000u,0x00000001u,0xffffffffu
};
static const u32 P256_PM2[8] = {
    0xfffffffdu,0xffffffffu,0xffffffffu,0x00000000u,
    0x00000000u,0x00000000u,0x00000001u,0xffffffffu
};
static const u32 P256_N[8] = {
    0xfc632551u,0xf3b9cac2u,0xa7179e84u,0xbce6faadu,
    0xffffffffu,0xffffffffu,0x00000000u,0xffffffffu
};
static const u32 P256_NM2[8] = {
    0xfc63254fu,0xf3b9cac2u,0xa7179e84u,0xbce6faadu,
    0xffffffffu,0xffffffffu,0x00000000u,0xffffffffu
};
static const u32 P256_B[8] = {
    0x27d2604bu,0x3bce3c3eu,0xcc53b0f6u,0x651d06b0u,
    0x769886bcu,0xb3ebbd55u,0xaa3a93e7u,0x5ac635d8u
};
static const u32 P256_GX[8] = {
    0xd898c296u,0xf4a13945u,0x2deb33a0u,0x77037d81u,
    0x63a440f2u,0xf8bce6e5u,0xe12c4247u,0x6b17d1f2u
};
static const u32 P256_GY[8] = {
    0x37bf51f5u,0xcbb64068u,0x6b315eceu,0x2bce3357u,
    0x7c0f9e16u,0x8ee7eb4au,0xfe1a7f9bu,0x4fe342e2u
};
static void bn8_set_limbs(bn *x, const u32 l[8]) {
    bn_zero(x);
    for (int i=0;i<8;i++) x->a[i]=l[i];
}
static void bn8_copy(bn *out, const bn *in) {
    bn_zero(out);
    for (int i=0;i<8;i++) out->a[i]=in->a[i];
}
static int bn8_is_zero(const bn *x) {
    for (int i=0;i<8;i++) if (x->a[i]) return 0;
    return 1;
}
static int bn8_cmp(const bn *a, const bn *b) { return bn_cmp_n(a,b->a,8); }
static void bn8_sub_raw(bn *out, const bn *a, const u32 *m) {
    u64 borrow=0;
    for (int i=0;i<8;i++) {
        u64 d=(u64)a->a[i]-(u64)m[i]-borrow;
        out->a[i]=(u32)d;
        borrow=(d>>32)&1ULL;
    }
    for (int i=8;i<BN_L;i++) out->a[i]=0;
}
static void f256_add(bn *out, const bn *a, const bn *b) {
    bn t; bn_zero(&t);
    u64 carry=0;
    for (int i=0;i<8;i++) {
        u64 s=(u64)a->a[i]+(u64)b->a[i]+carry;
        t.a[i]=(u32)s; carry=s>>32;
    }
    if (carry || bn_cmp_n(&t,P256_P,8)>=0) {
        bn r; bn8_sub_raw(&r,&t,P256_P); t=r;
    }
    bn8_copy(out,&t);
}
static void f256_sub(bn *out, const bn *a, const bn *b) {
    bn t; bn_zero(&t);
    u64 borrow=0;
    for (int i=0;i<8;i++) {
        u64 d=(u64)a->a[i]-(u64)b->a[i]-borrow;
        t.a[i]=(u32)d; borrow=(d>>32)&1ULL;
    }
    if (borrow) {
        u64 carry=0;
        for (int i=0;i<8;i++) {
            u64 s=(u64)t.a[i]+(u64)P256_P[i]+carry;
            t.a[i]=(u32)s; carry=s>>32;
        }
    }
    bn8_copy(out,&t);
}
static void f256_mul(bn *out, const bn *a, const bn *b) {
    bn_mulmod(a,b,P256_P,8,out);
}
static void f256_sqr(bn *out, const bn *a) { f256_mul(out,a,a); }
static void f256_dbl(bn *out, const bn *a) { f256_add(out,a,a); }
static void bn8_pow_mod(bn *out, const bn *base, const u32 *exp, const u32 *mod) {
    /* Faz 4.20: genis bn gecicileri BSS'e tasindi (yigin tasmasini onler). */
    static bn res, b, tmp;
    bn_zero(&res); res.a[0]=1;
    bn8_set_limbs(&b, base->a);
    for (int bit=255; bit>=0; bit--) {
        bn_mulmod(&res,&res,mod,8,&tmp); res=tmp;
        if ((exp[bit>>5]>>(bit&31))&1u) {
            bn_mulmod(&res,&b,mod,8,&tmp); res=tmp;
        }
    }
    bn8_copy(out,&res);
}
static int p256_on_curve(const bn *x, const bn *y) {
    if (bn_cmp_n(x,P256_P,8)>=0 || bn_cmp_n(y,P256_P,8)>=0) return 0;
    static bn y2, x2, x3, t, rhs, b;
    f256_sqr(&y2,y);
    f256_sqr(&x2,x);
    f256_mul(&x3,&x2,x);
    f256_dbl(&t,x); f256_add(&t,&t,x); /* 3*x */
    f256_sub(&rhs,&x3,&t);
    bn8_set_limbs(&b,P256_B);
    f256_add(&rhs,&rhs,&b);
    return bn8_cmp(&y2,&rhs)==0;
}
typedef struct { bn x, y, z; int inf; } p256_jac;
static void p256_set_inf(p256_jac *p) {
    bn_zero(&p->x); bn_zero(&p->y); bn_zero(&p->z); p->inf=1;
}
static void p256_set_affine(p256_jac *p, const bn *x, const bn *y) {
    bn8_copy(&p->x,x); bn8_copy(&p->y,y); bn_zero(&p->z); p->z.a[0]=1; p->inf=0;
}
static void p256_double(p256_jac *out, const p256_jac *in) {
    if (in->inf || bn8_is_zero(&in->y)) { p256_set_inf(out); return; }
    static bn delta,gamma,beta,alpha,t1,t2,tmp;
    static bn x3,y3,z3,a2,b2,b4,b8,g2,g4,g8;
    f256_sqr(&delta,&in->z);
    f256_sqr(&gamma,&in->y);
    f256_mul(&beta,&in->x,&gamma);
    f256_sub(&t1,&in->x,&delta);
    f256_add(&t2,&in->x,&delta);
    f256_mul(&alpha,&t1,&t2);
    f256_dbl(&tmp,&alpha); f256_add(&alpha,&tmp,&alpha);
    f256_sqr(&a2,&alpha);
    f256_dbl(&b2,&beta); f256_dbl(&b4,&b2); f256_dbl(&b8,&b4);
    f256_sub(&x3,&a2,&b8);
    f256_mul(&tmp,&in->y,&in->z); f256_dbl(&z3,&tmp);
    f256_sub(&tmp,&b4,&x3);
    f256_mul(&y3,&alpha,&tmp);
    f256_sqr(&g2,&gamma); f256_dbl(&g4,&g2); f256_dbl(&g8,&g4); f256_dbl(&g4,&g8);
    f256_sub(&y3,&y3,&g4);
    out->x=x3; out->y=y3; out->z=z3; out->inf=0;
}
static void p256_add_affine(p256_jac *out, const p256_jac *in,
                            const bn *x2, const bn *y2) {
    if (in->inf) { p256_set_affine(out,x2,y2); return; }
    static bn z1z1,u2,tmp,s2,h,r,hh,hhh,v,x3,y3,z3,r2,two_v;
    f256_sqr(&z1z1,&in->z);
    f256_mul(&u2,x2,&z1z1);
    f256_mul(&tmp,&in->z,&z1z1);
    f256_mul(&s2,y2,&tmp);
    f256_sub(&h,&u2,&in->x);
    f256_sub(&r,&s2,&in->y);
    if (bn8_is_zero(&h)) {
        if (bn8_is_zero(&r)) p256_double(out,in);
        else p256_set_inf(out);
        return;
    }
    f256_sqr(&hh,&h);
    f256_mul(&hhh,&h,&hh);
    f256_mul(&v,&in->x,&hh);
    f256_sqr(&r2,&r);
    f256_dbl(&two_v,&v);
    f256_sub(&x3,&r2,&hhh); f256_sub(&x3,&x3,&two_v);
    f256_sub(&tmp,&v,&x3);
    f256_mul(&y3,&r,&tmp);
    f256_mul(&tmp,&in->y,&hhh);
    f256_sub(&y3,&y3,&tmp);
    f256_mul(&z3,&in->z,&h);
    out->x=x3; out->y=y3; out->z=z3; out->inf=0;
}
static void p256_add_jac(p256_jac *out, const p256_jac *p, const p256_jac *q) {
    if (p->inf) { *out=*q; return; }
    if (q->inf) { *out=*p; return; }
    static bn z1z1,z2z2,u1,u2,s1,s2,tmp,h,i,j,r,v,x3,y3,z3,r2,t2;
    f256_sqr(&z1z1,&p->z);
    f256_sqr(&z2z2,&q->z);
    f256_mul(&u1,&p->x,&z2z2);
    f256_mul(&u2,&q->x,&z1z1);
    f256_mul(&tmp,&q->z,&z2z2);
    f256_mul(&s1,&p->y,&tmp);
    f256_mul(&tmp,&p->z,&z1z1);
    f256_mul(&s2,&q->y,&tmp);
    f256_sub(&h,&u2,&u1);
    f256_sub(&r,&s2,&s1);
    if (bn8_is_zero(&h)) {
        if (bn8_is_zero(&r)) p256_double(out,p);
        else p256_set_inf(out);
        return;
    }
    f256_dbl(&tmp,&h); f256_sqr(&i,&tmp);
    f256_mul(&j,&h,&i);
    f256_dbl(&r,&r);
    f256_mul(&v,&u1,&i);
    f256_sqr(&r2,&r);
    f256_sub(&x3,&r2,&j);
    f256_dbl(&t2,&v);
    f256_sub(&x3,&x3,&t2);
    f256_sub(&tmp,&v,&x3);
    f256_mul(&y3,&r,&tmp);
    f256_mul(&tmp,&s1,&j); f256_dbl(&tmp,&tmp);
    f256_sub(&y3,&y3,&tmp);
    static bn zsum,zsum2,z1z2;
    f256_add(&zsum,&p->z,&q->z);
    f256_sqr(&zsum2,&zsum);
    f256_sub(&z1z2,&zsum2,&z1z1);
    f256_sub(&z1z2,&z1z2,&z2z2);
    f256_mul(&z3,&z1z2,&h);
    out->x=x3; out->y=y3; out->z=z3; out->inf=0;
}
static void p256_scalar_mul_affine(p256_jac *out, const bn *px,
                                   const bn *py, const bn *k) {
    static p256_jac r; p256_set_inf(&r);
    for (int bit=255; bit>=0; bit--) {
        p256_double(&r,&r);
        if ((k->a[bit>>5]>>(bit&31))&1u) p256_add_affine(&r,&r,px,py);
    }
    *out=r;
}
static int ecdsa_der_int(const u8 **pp, const u8 *end, bn *out) {
    const u8 *v, *raw; u32 vl, rawlen; u8 tag;
    if (der_tlv(*pp,end,&tag,&v,&vl,&raw,&rawlen)!=0 || tag!=0x02 || vl<1)
        return -1;
    *pp = raw + rawlen;
    while (vl>1 && *v==0) { v++; vl--; }
    if (vl>32) return -1;
    bn_from_be(v,vl,out);
    return 0;
}
static int ecdsa_parse_sig(const u8 *sig, u32 siglen, bn *r, bn *s) {
    const u8 *p=sig, *end=sig+siglen, *v; u32 vl; u8 tag;
    if (der_tlv(p,end,&tag,&v,&vl,0,0)!=0 || tag!=0x30) return -1;
    p=v; end=v+vl;
    if (ecdsa_der_int(&p,end,r)!=0) return -1;
    if (ecdsa_der_int(&p,end,s)!=0) return -1;
    if (p!=end) return -1;
    if (bn8_is_zero(r) || bn8_is_zero(s)) return -1;
    if (bn_cmp_n(r,P256_N,8)>=0 || bn_cmp_n(s,P256_N,8)>=0) return -1;
    return 0;
}
static int ecdsa_p256_verify_digest(const u8 digest[32], const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!digest || !sig || !pub || publen!=65 || pub[0]!=4) return -1;
    static bn qx,qy;
    bn_from_be(pub+1,32,&qx); bn_from_be(pub+33,32,&qy);
    if (!p256_on_curve(&qx,&qy)) return -1;
    static bn r,s;
    if (ecdsa_parse_sig(sig,siglen,&r,&s)!=0) return -1;
    static bn z,zn,w,u1,u2,tmp;
    bn_from_be(digest,32,&z); bn8_copy(&zn,&z);
    if (bn_cmp_n(&zn,P256_N,8)>=0) bn8_sub_raw(&zn,&zn,P256_N);
    bn8_pow_mod(&w,&s,P256_NM2,P256_N);
    bn_mulmod(&zn,&w,P256_N,8,&tmp); bn8_copy(&u1,&tmp);
    bn_mulmod(&r,&w,P256_N,8,&tmp); bn8_copy(&u2,&tmp);
    static bn gx,gy; bn8_set_limbs(&gx,P256_GX); bn8_set_limbs(&gy,P256_GY);
    static p256_jac pg,pq,sum;
    p256_scalar_mul_affine(&pg,&gx,&gy,&u1);
    p256_scalar_mul_affine(&pq,&qx,&qy,&u2);
    p256_add_jac(&sum,&pg,&pq);
    if (sum.inf || bn8_is_zero(&sum.z)) return -1;
    /* affine x = X / Z^2 */
    static bn zinv,zinv2,ax,xm;
    bn8_pow_mod(&zinv,&sum.z,P256_PM2,P256_P);
    f256_sqr(&zinv2,&zinv);
    f256_mul(&ax,&sum.x,&zinv2);
    bn8_copy(&xm,&ax);
    if (bn_cmp_n(&xm,P256_N,8)>=0) bn8_sub_raw(&xm,&xm,P256_N);
    return bn8_cmp(&xm,&r)==0 ? 0 : -1;
}
static int ecdsa_p256_verify_sha256(const u8 *msg, u32 mlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!msg) return -1;
    u8 digest[32]; sha256_buf(msg,mlen,digest);
    return ecdsa_p256_verify_digest(digest,sig,siglen,pub,publen);
}
/* P-256 + SHA-384 (TLS 1.2 ecdsa_secp256r1_sha384): sol 32 bayt kullanilir. */
static int ecdsa_p256_verify_sha384(const u8 *msg, u32 mlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!msg) return -1;
    u8 digest[48]; sha384_buf(msg,mlen,digest);
    return ecdsa_p256_verify_digest(digest,sig,siglen,pub,publen);
}
/* Faz 4.27: X.509 ecdsa-with-SHA512 P-256 (sol 32 bayt). */
static int ecdsa_p256_verify_sha512(const u8 *msg, u32 mlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!msg) return -1;
    u8 digest[64]; sha512_buf(msg,mlen,digest);
    return ecdsa_p256_verify_digest(digest,sig,siglen,pub,publen);
}
/* Faz 4.24: P-256 ECDHE anahtar degisimi (TLS 1.2 ECDHE-ECDSA). */
static int p256_random_scalar(u8 priv[32]) {
    static bn k;
    for (int t = 0; t < 16; t++) {
        if (u_getrandom(priv, 32) < 0) return -1;
        bn_from_be(priv, 32, &k);
        if (!bn8_is_zero(&k) && bn_cmp_n(&k, P256_N, 8) < 0) return 0;
    }
    return -1;
}
static int p256_affine_point(p256_jac *p, u8 xb[32], u8 yb[32]) {
    if (p->inf || bn8_is_zero(&p->z)) return -1;
    static bn zinv, zinv2, zinv3, ax, ay;
    bn8_pow_mod(&zinv, &p->z, P256_PM2, P256_P);
    f256_sqr(&zinv2, &zinv);
    f256_mul(&ax, &p->x, &zinv2);
    f256_mul(&zinv3, &zinv2, &zinv);
    f256_mul(&ay, &p->y, &zinv3);
    bn_to_be(&ax, 32, xb);
    bn_to_be(&ay, 32, yb);
    return 0;
}
static int p256_ecdh_pubkey(const u8 priv[32], u8 pub[65]) {
    static bn k, gx, gy;
    static p256_jac p;
    bn_from_be(priv, 32, &k);
    bn8_set_limbs(&gx, P256_GX); bn8_set_limbs(&gy, P256_GY);
    p256_scalar_mul_affine(&p, &gx, &gy, &k);
    u8 xb[32], yb[32];
    if (p256_affine_point(&p, xb, yb) != 0) return -1;
    pub[0] = 4;
    for (int i = 0; i < 32; i++) { pub[1+i] = xb[i]; pub[33+i] = yb[i]; }
    return 0;
}
static int p256_ecdh_shared(const u8 priv[32], const u8 peer[65], u8 out[32]) {
    if (!priv || !peer || !out || peer[0] != 4) return -1;
    static bn k, px, py;
    static p256_jac p;
    bn_from_be(priv, 32, &k);
    bn_from_be(peer+1, 32, &px); bn_from_be(peer+33, 32, &py);
    if (!p256_on_curve(&px, &py)) return -1;
    p256_scalar_mul_affine(&p, &px, &py, &k);
    u8 xb[32], yb[32];
    if (p256_affine_point(&p, xb, yb) != 0) return -1;
    for (int i = 0; i < 32; i++) out[i] = xb[i];
    return 0;
}
/* ---- Faz 4.28: ECDSA P-384 (secp384r1) dogrulama ---- */
static const u32 P384_P[12] = {
    0xffffffffu,0x00000000u,0x00000000u,0xffffffffu,
    0xfffffffeu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu
};
static const u32 P384_PM2[12] = {
    0xfffffffdu,0x00000000u,0x00000000u,0xffffffffu,
    0xfffffffeu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu
};
static const u32 P384_N[12] = {
    0xccc52973u,0xecec196au,0x48b0a77au,0x581a0db2u,
    0xf4372ddfu,0xc7634d81u,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu
};
static const u32 P384_NM2[12] = {
    0xccc52971u,0xecec196au,0x48b0a77au,0x581a0db2u,
    0xf4372ddfu,0xc7634d81u,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu
};
static const u32 P384_B[12] = {
    0xd3ec2aefu,0x2a85c8edu,0x8a2ed19du,0xc656398du,
    0x5013875au,0x0314088fu,0xfe814112u,0x181d9c6eu,
    0xe3f82d19u,0x988e056bu,0xe23ee7e4u,0xb3312fa7u
};
static const u32 P384_GX[12] = {
    0x72760ab7u,0x3a545e38u,0xbf55296cu,0x5502f25du,
    0x82542a38u,0x59f741e0u,0x8ba79b98u,0x6e1d3b62u,
    0xf320ad74u,0x8eb1c71eu,0xbe8b0537u,0xaa87ca22u
};
static const u32 P384_GY[12] = {
    0x90ea0e5fu,0x7a431d7cu,0x1d7e819du,0x0a60b1ceu,
    0xb5f0b8c0u,0xe9da3113u,0x289a147cu,0xf8f41dbdu,
    0x9292dc29u,0x5d9e98bfu,0x96262c6fu,0x3617de4au
};
static void bn12_set(bn *x, const u32 l[12]) {
    bn_zero(x);
    for (int i = 0; i < 12; i++) x->a[i] = l[i];
}
static void bn12_copy(bn *out, const bn *in) {
    bn_zero(out);
    for (int i = 0; i < 12; i++) out->a[i] = in->a[i];
}
static int bn12_is_zero(const bn *x) {
    for (int i = 0; i < 12; i++) if (x->a[i]) return 0;
    return 1;
}
static int bn12_cmp(const bn *a, const bn *b) { return bn_cmp_n(a, b->a, 12); }
static void bn12_sub_raw(bn *out, const bn *a, const u32 *m) {
    u64 borrow = 0;
    for (int i = 0; i < 12; i++) {
        u64 d = (u64)a->a[i] - (u64)m[i] - borrow;
        out->a[i] = (u32)d;
        borrow = (d >> 32) & 1ULL;
    }
    for (int i = 12; i < BN_L; i++) out->a[i] = 0;
}
static void f384_add(bn *out, const bn *a, const bn *b) {
    static bn t, r;
    bn_zero(&t);
    u64 carry = 0;
    for (int i = 0; i < 12; i++) {
        u64 s = (u64)a->a[i] + (u64)b->a[i] + carry;
        t.a[i] = (u32)s; carry = s >> 32;
    }
    if (carry || bn_cmp_n(&t, P384_P, 12) >= 0) {
        bn12_sub_raw(&r, &t, P384_P); bn12_copy(out, &r);
    } else {
        bn12_copy(out, &t);
    }
}
static void f384_sub(bn *out, const bn *a, const bn *b) {
    static bn t;
    bn_zero(&t);
    u64 borrow = 0;
    for (int i = 0; i < 12; i++) {
        u64 d = (u64)a->a[i] - (u64)b->a[i] - borrow;
        t.a[i] = (u32)d; borrow = (d >> 32) & 1ULL;
    }
    if (borrow) {
        u64 carry = 0;
        for (int i = 0; i < 12; i++) {
            u64 s = (u64)t.a[i] + (u64)P384_P[i] + carry;
            t.a[i] = (u32)s; carry = s >> 32;
        }
    }
    bn12_copy(out, &t);
}
static void f384_mul(bn *out, const bn *a, const bn *b) {
    bn_mulmod(a, b, P384_P, 12, out);
}
static void f384_sqr(bn *out, const bn *a) { f384_mul(out, a, a); }
static void f384_dbl(bn *out, const bn *a) { f384_add(out, a, a); }
static void bn12_pow_mod(bn *out, const bn *base, const u32 *exp, const u32 *mod) {
    static bn res, b, tmp;
    bn_zero(&res); res.a[0] = 1;
    bn12_copy(&b, base);
    for (int bit = 383; bit >= 0; bit--) {
        bn_mulmod(&res, &res, mod, 12, &tmp); bn12_copy(&res, &tmp);
        if ((exp[bit >> 5] >> (bit & 31)) & 1u) {
            bn_mulmod(&res, &b, mod, 12, &tmp); bn12_copy(&res, &tmp);
        }
    }
    bn12_copy(out, &res);
}
static int p384_on_curve(const bn *x, const bn *y) {
    if (bn_cmp_n(x, P384_P, 12) >= 0 || bn_cmp_n(y, P384_P, 12) >= 0) return 0;
    static bn y2, x2, x3, t, rhs, b;
    f384_sqr(&y2, y);
    f384_sqr(&x2, x);
    f384_mul(&x3, &x2, x);
    f384_dbl(&t, x); f384_add(&t, &t, x);
    f384_sub(&rhs, &x3, &t);
    bn12_set(&b, P384_B);
    f384_add(&rhs, &rhs, &b);
    return bn12_cmp(&y2, &rhs) == 0;
}
typedef struct { bn x, y, z; int inf; } p384_jac;
static void p384_set_inf(p384_jac *p) {
    bn_zero(&p->x); bn_zero(&p->y); bn_zero(&p->z); p->inf = 1;
}
static void p384_set_affine(p384_jac *p, const bn *x, const bn *y) {
    bn12_copy(&p->x, x); bn12_copy(&p->y, y);
    bn_zero(&p->z); p->z.a[0] = 1; p->inf = 0;
}
static void p384_double(p384_jac *out, const p384_jac *in) {
    if (in->inf || bn12_is_zero(&in->y)) { p384_set_inf(out); return; }
    static bn delta, gamma, beta, alpha, t1, t2, tmp;
    static bn x3, y3, z3, a2, b2, b4, b8, g2, g4, g8;
    f384_sqr(&delta, &in->z);
    f384_sqr(&gamma, &in->y);
    f384_mul(&beta, &in->x, &gamma);
    f384_sub(&t1, &in->x, &delta);
    f384_add(&t2, &in->x, &delta);
    f384_mul(&alpha, &t1, &t2);
    f384_dbl(&tmp, &alpha); f384_add(&alpha, &tmp, &alpha);
    f384_sqr(&a2, &alpha);
    f384_dbl(&b2, &beta); f384_dbl(&b4, &b2); f384_dbl(&b8, &b4);
    f384_sub(&x3, &a2, &b8);
    f384_mul(&tmp, &in->y, &in->z); f384_dbl(&z3, &tmp);
    f384_sub(&tmp, &b4, &x3);
    f384_mul(&y3, &alpha, &tmp);
    f384_sqr(&g2, &gamma); f384_dbl(&g4, &g2); f384_dbl(&g8, &g4); f384_dbl(&g4, &g8);
    f384_sub(&y3, &y3, &g4);
    out->x = x3; out->y = y3; out->z = z3; out->inf = 0;
}
static void p384_add_affine(p384_jac *out, const p384_jac *in,
                            const bn *x2, const bn *y2) {
    if (in->inf) { p384_set_affine(out, x2, y2); return; }
    static bn z1z1, u2, tmp, s2, h, r, hh, hhh, v, x3, y3, z3, r2, two_v;
    f384_sqr(&z1z1, &in->z);
    f384_mul(&u2, x2, &z1z1);
    f384_mul(&tmp, &in->z, &z1z1);
    f384_mul(&s2, y2, &tmp);
    f384_sub(&h, &u2, &in->x);
    f384_sub(&r, &s2, &in->y);
    if (bn12_is_zero(&h)) {
        if (bn12_is_zero(&r)) p384_double(out, in);
        else p384_set_inf(out);
        return;
    }
    f384_sqr(&hh, &h);
    f384_mul(&hhh, &h, &hh);
    f384_mul(&v, &in->x, &hh);
    f384_sqr(&r2, &r);
    f384_dbl(&two_v, &v);
    f384_sub(&x3, &r2, &hhh); f384_sub(&x3, &x3, &two_v);
    f384_sub(&tmp, &v, &x3);
    f384_mul(&y3, &r, &tmp);
    f384_mul(&tmp, &in->y, &hhh);
    f384_sub(&y3, &y3, &tmp);
    f384_mul(&z3, &in->z, &h);
    out->x = x3; out->y = y3; out->z = z3; out->inf = 0;
}
static void p384_add_jac(p384_jac *out, const p384_jac *p, const p384_jac *q) {
    if (p->inf) { *out = *q; return; }
    if (q->inf) { *out = *p; return; }
    static bn z1z1, z2z2, u1, u2, s1, s2, tmp, h, i, j, r, v, x3, y3, z3, r2, t2;
    f384_sqr(&z1z1, &p->z);
    f384_sqr(&z2z2, &q->z);
    f384_mul(&u1, &p->x, &z2z2);
    f384_mul(&u2, &q->x, &z1z1);
    f384_mul(&tmp, &q->z, &z2z2);
    f384_mul(&s1, &p->y, &tmp);
    f384_mul(&tmp, &p->z, &z1z1);
    f384_mul(&s2, &q->y, &tmp);
    f384_sub(&h, &u2, &u1);
    f384_sub(&r, &s2, &s1);
    if (bn12_is_zero(&h)) {
        if (bn12_is_zero(&r)) p384_double(out, p);
        else p384_set_inf(out);
        return;
    }
    f384_dbl(&tmp, &h); f384_sqr(&i, &tmp);
    f384_mul(&j, &h, &i);
    f384_dbl(&r, &r);
    f384_mul(&v, &u1, &i);
    f384_sqr(&r2, &r);
    f384_sub(&x3, &r2, &j);
    f384_dbl(&t2, &v);
    f384_sub(&x3, &x3, &t2);
    f384_sub(&tmp, &v, &x3);
    f384_mul(&y3, &r, &tmp);
    f384_mul(&tmp, &s1, &j); f384_dbl(&tmp, &tmp);
    f384_sub(&y3, &y3, &tmp);
    static bn zsum, zsum2, z1z2;
    f384_add(&zsum, &p->z, &q->z);
    f384_sqr(&zsum2, &zsum);
    f384_sub(&z1z2, &zsum2, &z1z1);
    f384_sub(&z1z2, &z1z2, &z2z2);
    f384_mul(&z3, &z1z2, &h);
    out->x = x3; out->y = y3; out->z = z3; out->inf = 0;
}
static void p384_scalar_mul_affine(p384_jac *out, const bn *px,
                                   const bn *py, const bn *k) {
    static p384_jac r; p384_set_inf(&r);
    for (int bit = 383; bit >= 0; bit--) {
        p384_double(&r, &r);
        if ((k->a[bit >> 5] >> (bit & 31)) & 1u) p384_add_affine(&r, &r, px, py);
    }
    *out = r;
}
static int ecdsa_der_int384(const u8 **pp, const u8 *end, bn *out) {
    const u8 *v, *raw; u32 vl, rawlen; u8 tag;
    if (der_tlv(*pp, end, &tag, &v, &vl, &raw, &rawlen) != 0 || tag != 0x02 || vl < 1)
        return -1;
    *pp = raw + rawlen;
    while (vl > 1 && *v == 0) { v++; vl--; }
    if (vl > 48) return -1;
    bn_from_be(v, vl, out);
    return 0;
}
static int ecdsa_parse_sig384(const u8 *sig, u32 siglen, bn *r, bn *s) {
    const u8 *p = sig, *end = sig + siglen, *v; u32 vl; u8 tag;
    if (der_tlv(p, end, &tag, &v, &vl, 0, 0) != 0 || tag != 0x30) return -1;
    p = v; end = v + vl;
    if (ecdsa_der_int384(&p, end, r) != 0) return -1;
    if (ecdsa_der_int384(&p, end, s) != 0) return -1;
    if (p != end) return -1;
    if (bn12_is_zero(r) || bn12_is_zero(s)) return -1;
    if (bn_cmp_n(r, P384_N, 12) >= 0 || bn_cmp_n(s, P384_N, 12) >= 0) return -1;
    return 0;
}
static int ecdsa_p384_verify_digest(const u8 digest[48], const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!digest || !sig || !pub || publen != 97 || pub[0] != 4) return -1;
    static bn qx, qy;
    bn_from_be(pub + 1, 48, &qx);
    bn_from_be(pub + 49, 48, &qy);
    if (!p384_on_curve(&qx, &qy)) return -1;
    static bn r, s;
    if (ecdsa_parse_sig384(sig, siglen, &r, &s) != 0) return -1;
    static bn z, zn, w, u1, u2, tmp;
    bn_from_be(digest, 48, &z);
    bn12_copy(&zn, &z);
    if (bn_cmp_n(&zn, P384_N, 12) >= 0) bn12_sub_raw(&zn, &zn, P384_N);
    bn12_pow_mod(&w, &s, P384_NM2, P384_N);
    bn_mulmod(&zn, &w, P384_N, 12, &tmp); bn12_copy(&u1, &tmp);
    bn_mulmod(&r, &w, P384_N, 12, &tmp); bn12_copy(&u2, &tmp);
    static bn gx, gy;
    bn12_set(&gx, P384_GX); bn12_set(&gy, P384_GY);
    static p384_jac pg, pq, sum;
    p384_scalar_mul_affine(&pg, &gx, &gy, &u1);
    p384_scalar_mul_affine(&pq, &qx, &qy, &u2);
    p384_add_jac(&sum, &pg, &pq);
    if (sum.inf || bn12_is_zero(&sum.z)) return -1;
    static bn zinv, zinv2, ax, xm;
    bn12_pow_mod(&zinv, &sum.z, P384_PM2, P384_P);
    f384_sqr(&zinv2, &zinv);
    f384_mul(&ax, &sum.x, &zinv2);
    bn12_copy(&xm, &ax);
    if (bn_cmp_n(&xm, P384_N, 12) >= 0) bn12_sub_raw(&xm, &xm, P384_N);
    return bn12_cmp(&xm, &r) == 0 ? 0 : -1;
}
static int ecdsa_p384_verify_sha384(const u8 *msg, u32 mlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!msg) return -1;
    u8 digest[48]; sha384_buf(msg, mlen, digest);
    return ecdsa_p384_verify_digest(digest, sig, siglen, pub, publen);
}
static int ecdsa_p384_verify_sha512(const u8 *msg, u32 mlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!msg) return -1;
    u8 digest[64]; sha512_buf(msg, mlen, digest);
    return ecdsa_p384_verify_digest(digest, sig, siglen, pub, publen);
}
static int ecdsa_p521_verify_sha384(const u8 *msg, u32 mlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen);
static int ecdsa_p521_verify_sha512(const u8 *msg, u32 mlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen);
static int ecdsa_verify_sha384_any(const u8 *msg, u32 mlen, const u8 *sig,
                                   u32 siglen, const u8 *pub, u32 publen) {
    if (publen == 65) return ecdsa_p256_verify_sha384(msg, mlen, sig, siglen, pub, publen);
    if (publen == 97) return ecdsa_p384_verify_sha384(msg, mlen, sig, siglen, pub, publen);
    if (publen == 133) return ecdsa_p521_verify_sha384(msg, mlen, sig, siglen, pub, publen);
    return -1;
}
static int ecdsa_verify_sha512_any(const u8 *msg, u32 mlen, const u8 *sig,
                                   u32 siglen, const u8 *pub, u32 publen) {
    if (publen == 65) return ecdsa_p256_verify_sha512(msg, mlen, sig, siglen, pub, publen);
    if (publen == 97) return ecdsa_p384_verify_sha512(msg, mlen, sig, siglen, pub, publen);
    if (publen == 133) return ecdsa_p521_verify_sha512(msg, mlen, sig, siglen, pub, publen);
    return -1;
}
/* ---- Faz 4.34: ECDSA P-521 (secp521r1) dogrulama ---- */
static const u32 P521_P[17] = {
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0x000001ffu
};
static const u32 P521_PM2[17] = {
    0xfffffffdu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0x000001ffu
};
static const u32 P521_N[17] = {
    0x91386409u,0xbb6fb71eu,0x899c47aeu,0x3bb5c9b8u,
    0xf709a5d0u,0x7fcc0148u,0xbf2f966bu,0x51868783u,
    0xfffffffau,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0x000001ffu
};
static const u32 P521_NM2[17] = {
    0x91386407u,0xbb6fb71eu,0x899c47aeu,0x3bb5c9b8u,
    0xf709a5d0u,0x7fcc0148u,0xbf2f966bu,0x51868783u,
    0xfffffffau,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0x000001ffu
};
static const u32 P521_B[17] = {
    0x6b503f00u,0xef451fd4u,0x3d2c34f1u,0x3573df88u,
    0x3bb1bf07u,0x1652c0bdu,0xec7e937bu,0x56193951u,
    0x8ef109e1u,0xb8b48991u,0x99b315f3u,0xa2da725bu,
    0xb68540eeu,0x929a21a0u,0x8e1c9a1fu,0x953eb961u,
    0x00000051u
};
static const u32 P521_GX[17] = {
    0xc2e5bd66u,0xf97e7e31u,0x856a429bu,0x3348b3c1u,
    0xa2ffa8deu,0xfe1dc127u,0xefe75928u,0xa14b5e77u,
    0x6b4d3dbau,0xf828af60u,0x053fb521u,0x9c648139u,
    0x2395b442u,0x9e3ecb66u,0x0404e9cdu,0x858e06b7u,
    0x000000c6u
};
static const u32 P521_GY[17] = {
    0x9fd16650u,0x88be9476u,0xa272c240u,0x353c7086u,
    0x3fad0761u,0xc550b901u,0x5ef42640u,0x97ee7299u,
    0x273e662cu,0x17afbd17u,0x579b4468u,0x98f54449u,
    0x2c7d1bd9u,0x5c8a5fb4u,0x9a3bc004u,0x39296a78u,
    0x00000118u
};
static void bn17_set(bn *x, const u32 l[17]) {
    bn_zero(x);
    for (int i = 0; i < 17; i++) x->a[i] = l[i];
}
static void bn17_copy(bn *out, const bn *in) {
    bn_zero(out);
    for (int i = 0; i < 17; i++) out->a[i] = in->a[i];
}
static int bn17_is_zero(const bn *x) {
    for (int i = 0; i < 17; i++) if (x->a[i]) return 0;
    return 1;
}
static int bn17_cmp(const bn *a, const bn *b) { return bn_cmp_n(a, b->a, 17); }
static void bn17_sub_raw(bn *out, const bn *a, const u32 *m) {
    u64 borrow = 0;
    for (int i = 0; i < 17; i++) {
        u64 d = (u64)a->a[i] - (u64)m[i] - borrow;
        out->a[i] = (u32)d;
        borrow = (d >> 32) & 1ULL;
    }
    for (int i = 17; i < BN_L; i++) out->a[i] = 0;
}
static void f521_add(bn *out, const bn *a, const bn *b) {
    static bn t, r;
    bn_zero(&t);
    u64 carry = 0;
    for (int i = 0; i < 17; i++) {
        u64 s2 = (u64)a->a[i] + (u64)b->a[i] + carry;
        t.a[i] = (u32)s2; carry = s2 >> 32;
    }
    if (carry || bn_cmp_n(&t, P521_P, 17) >= 0) {
        bn17_sub_raw(&r, &t, P521_P); bn17_copy(out, &r);
    } else bn17_copy(out, &t);
}
static void f521_sub(bn *out, const bn *a, const bn *b) {
    static bn t;
    bn_zero(&t);
    u64 borrow = 0;
    for (int i = 0; i < 17; i++) {
        u64 d = (u64)a->a[i] - (u64)b->a[i] - borrow;
        t.a[i] = (u32)d; borrow = (d >> 32) & 1ULL;
    }
    if (borrow) {
        u64 carry = 0;
        for (int i = 0; i < 17; i++) {
            u64 s2 = (u64)t.a[i] + (u64)P521_P[i] + carry;
            t.a[i] = (u32)s2; carry = s2 >> 32;
        }
    }
    bn17_copy(out, &t);
}
static void f521_mul(bn *out, const bn *a, const bn *b) { bn_mulmod(a, b, P521_P, 17, out); }
static void f521_sqr(bn *out, const bn *a) { f521_mul(out, a, a); }
static void f521_dbl(bn *out, const bn *a) { f521_add(out, a, a); }
static void bn17_pow_mod(bn *out, const bn *base, const u32 *exp, const u32 *mod) {
    static bn res, b, tmp;
    bn_zero(&res); res.a[0] = 1;
    bn17_copy(&b, base);
    for (int bit = 520; bit >= 0; bit--) {
        bn_mulmod(&res, &res, mod, 17, &tmp); bn17_copy(&res, &tmp);
        if ((exp[bit >> 5] >> (bit & 31)) & 1u) {
            bn_mulmod(&res, &b, mod, 17, &tmp); bn17_copy(&res, &tmp);
        }
    }
    bn17_copy(out, &res);
}
static int p521_on_curve(const bn *x, const bn *y) {
    if (bn_cmp_n(x, P521_P, 17) >= 0 || bn_cmp_n(y, P521_P, 17) >= 0) return 0;
    static bn y2, x2, x3, t, rhs, b;
    f521_sqr(&y2, y);
    f521_sqr(&x2, x);
    f521_mul(&x3, &x2, x);
    f521_dbl(&t, x); f521_add(&t, &t, x);
    f521_sub(&rhs, &x3, &t);
    bn17_set(&b, P521_B);
    f521_add(&rhs, &rhs, &b);
    return bn17_cmp(&y2, &rhs) == 0;
}
typedef struct { bn x, y, z; int inf; } p521_jac;
static void p521_set_inf(p521_jac *p) {
    bn_zero(&p->x); bn_zero(&p->y); bn_zero(&p->z); p->inf = 1;
}
static void p521_set_affine(p521_jac *p, const bn *x, const bn *y) {
    bn17_copy(&p->x, x); bn17_copy(&p->y, y);
    bn_zero(&p->z); p->z.a[0] = 1; p->inf = 0;
}
static void p521_double(p521_jac *out, const p521_jac *in) {
    if (in->inf || bn17_is_zero(&in->y)) { p521_set_inf(out); return; }
    static bn delta, gamma, beta, alpha, t1, t2, tmp;
    static bn x3, y3, z3, a2, b2, b4, b8, g2, g4, g8;
    f521_sqr(&delta, &in->z);
    f521_sqr(&gamma, &in->y);
    f521_mul(&beta, &in->x, &gamma);
    f521_sub(&t1, &in->x, &delta);
    f521_add(&t2, &in->x, &delta);
    f521_mul(&alpha, &t1, &t2);
    f521_dbl(&tmp, &alpha); f521_add(&alpha, &tmp, &alpha);
    f521_sqr(&a2, &alpha);
    f521_dbl(&b2, &beta); f521_dbl(&b4, &b2); f521_dbl(&b8, &b4);
    f521_sub(&x3, &a2, &b8);
    f521_mul(&tmp, &in->y, &in->z); f521_dbl(&z3, &tmp);
    f521_sub(&tmp, &b4, &x3);
    f521_mul(&y3, &alpha, &tmp);
    f521_sqr(&g2, &gamma); f521_dbl(&g4, &g2); f521_dbl(&g8, &g4); f521_dbl(&g4, &g8);
    f521_sub(&y3, &y3, &g4);
    out->x = x3; out->y = y3; out->z = z3; out->inf = 0;
}
static void p521_add_affine(p521_jac *out, const p521_jac *in,
                            const bn *x2, const bn *y2) {
    if (in->inf) { p521_set_affine(out, x2, y2); return; }
    static bn z1z1, u2, tmp, s2, h, r, hh, hhh, v, x3, y3, z3, r2, two_v;
    f521_sqr(&z1z1, &in->z);
    f521_mul(&u2, x2, &z1z1);
    f521_mul(&tmp, &in->z, &z1z1);
    f521_mul(&s2, y2, &tmp);
    f521_sub(&h, &u2, &in->x);
    f521_sub(&r, &s2, &in->y);
    if (bn17_is_zero(&h)) {
        if (bn17_is_zero(&r)) p521_double(out, in);
        else p521_set_inf(out);
        return;
    }
    f521_sqr(&hh, &h);
    f521_mul(&hhh, &h, &hh);
    f521_mul(&v, &in->x, &hh);
    f521_sqr(&r2, &r);
    f521_dbl(&two_v, &v);
    f521_sub(&x3, &r2, &hhh); f521_sub(&x3, &x3, &two_v);
    f521_sub(&tmp, &v, &x3);
    f521_mul(&y3, &r, &tmp);
    f521_mul(&tmp, &in->y, &hhh);
    f521_sub(&y3, &y3, &tmp);
    f521_mul(&z3, &in->z, &h);
    out->x = x3; out->y = y3; out->z = z3; out->inf = 0;
}
static void p521_add_jac(p521_jac *out, const p521_jac *p, const p521_jac *q) {
    if (p->inf) { *out = *q; return; }
    if (q->inf) { *out = *p; return; }
    static bn z1z1, z2z2, u1, u2, s1, s2, tmp, h, i, j, r, v, x3, y3, z3, r2, t2;
    f521_sqr(&z1z1, &p->z);
    f521_sqr(&z2z2, &q->z);
    f521_mul(&u1, &p->x, &z2z2);
    f521_mul(&u2, &q->x, &z1z1);
    f521_mul(&tmp, &q->z, &z2z2);
    f521_mul(&s1, &p->y, &tmp);
    f521_mul(&tmp, &p->z, &z1z1);
    f521_mul(&s2, &q->y, &tmp);
    f521_sub(&h, &u2, &u1);
    f521_sub(&r, &s2, &s1);
    if (bn17_is_zero(&h)) {
        if (bn17_is_zero(&r)) p521_double(out, p);
        else p521_set_inf(out);
        return;
    }
    f521_dbl(&tmp, &h); f521_sqr(&i, &tmp);
    f521_mul(&j, &h, &i);
    f521_dbl(&r, &r);
    f521_mul(&v, &u1, &i);
    f521_sqr(&r2, &r);
    f521_sub(&x3, &r2, &j);
    f521_dbl(&t2, &v);
    f521_sub(&x3, &x3, &t2);
    f521_sub(&tmp, &v, &x3);
    f521_mul(&y3, &r, &tmp);
    f521_mul(&tmp, &s1, &j); f521_dbl(&tmp, &tmp);
    f521_sub(&y3, &y3, &tmp);
    static bn zsum, zsum2, z1z2;
    f521_add(&zsum, &p->z, &q->z);
    f521_sqr(&zsum2, &zsum);
    f521_sub(&z1z2, &zsum2, &z1z1);
    f521_sub(&z1z2, &z1z2, &z2z2);
    f521_mul(&z3, &z1z2, &h);
    out->x = x3; out->y = y3; out->z = z3; out->inf = 0;
}
static void p521_scalar_mul_affine(p521_jac *out, const bn *px,
                                   const bn *py, const bn *k) {
    static p521_jac r; p521_set_inf(&r);
    for (int bit = 520; bit >= 0; bit--) {
        p521_double(&r, &r);
        if ((k->a[bit >> 5] >> (bit & 31)) & 1u) p521_add_affine(&r, &r, px, py);
    }
    *out = r;
}
static int ecdsa_der_int521(const u8 **pp, const u8 *end, bn *out) {
    const u8 *v, *raw; u32 vl, rawlen; u8 tag;
    if (der_tlv(*pp, end, &tag, &v, &vl, &raw, &rawlen) != 0 || tag != 0x02 || vl < 1)
        return -1;
    *pp = raw + rawlen;
    while (vl > 1 && *v == 0) { v++; vl--; }
    if (vl > 66) return -1;
    bn_from_be(v, vl, out);
    return 0;
}
static int ecdsa_parse_sig521(const u8 *sig, u32 siglen, bn *r, bn *s) {
    const u8 *p = sig, *end = sig + siglen, *v; u32 vl; u8 tag;
    if (der_tlv(p, end, &tag, &v, &vl, 0, 0) != 0 || tag != 0x30) return -1;
    p = v; end = v + vl;
    if (ecdsa_der_int521(&p, end, r) != 0) return -1;
    if (ecdsa_der_int521(&p, end, s) != 0) return -1;
    if (p != end) return -1;
    if (bn17_is_zero(r) || bn17_is_zero(s)) return -1;
    if (bn_cmp_n(r, P521_N, 17) >= 0 || bn_cmp_n(s, P521_N, 17) >= 0) return -1;
    return 0;
}
static int ecdsa_p521_verify_digest(const u8 *digest, u32 dlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!digest || !sig || !pub || publen != 133 || pub[0] != 4 || dlen > 66) return -1;
    static bn qx, qy;
    bn_from_be(pub + 1, 66, &qx);
    bn_from_be(pub + 67, 66, &qy);
    if (!p521_on_curve(&qx, &qy)) return -1;
    static bn r, s;
    if (ecdsa_parse_sig521(sig, siglen, &r, &s) != 0) return -1;
    static bn z, zn, w, u1, u2, tmp;
    bn_from_be(digest, dlen, &z);
    bn17_copy(&zn, &z);
    if (bn_cmp_n(&zn, P521_N, 17) >= 0) bn17_sub_raw(&zn, &zn, P521_N);
    bn17_pow_mod(&w, &s, P521_NM2, P521_N);
    bn_mulmod(&zn, &w, P521_N, 17, &tmp); bn17_copy(&u1, &tmp);
    bn_mulmod(&r, &w, P521_N, 17, &tmp); bn17_copy(&u2, &tmp);
    static bn gx, gy;
    bn17_set(&gx, P521_GX); bn17_set(&gy, P521_GY);
    static p521_jac pg, pq, sum;
    p521_scalar_mul_affine(&pg, &gx, &gy, &u1);
    p521_scalar_mul_affine(&pq, &qx, &qy, &u2);
    p521_add_jac(&sum, &pg, &pq);
    if (sum.inf || bn17_is_zero(&sum.z)) return -1;
    static bn zinv, zinv2, ax, xm;
    bn17_pow_mod(&zinv, &sum.z, P521_PM2, P521_P);
    f521_sqr(&zinv2, &zinv);
    f521_mul(&ax, &sum.x, &zinv2);
    bn17_copy(&xm, &ax);
    if (bn_cmp_n(&xm, P521_N, 17) >= 0) bn17_sub_raw(&xm, &xm, P521_N);
    return bn17_cmp(&xm, &r) == 0 ? 0 : -1;
}
static int ecdsa_p521_verify_sha384(const u8 *msg, u32 mlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!msg) return -1;
    u8 digest[48]; sha384_buf(msg, mlen, digest);
    return ecdsa_p521_verify_digest(digest, 48, sig, siglen, pub, publen);
}
static int ecdsa_p521_verify_sha512(const u8 *msg, u32 mlen, const u8 *sig,
                                    u32 siglen, const u8 *pub, u32 publen) {
    if (!msg) return -1;
    u8 digest[64]; sha512_buf(msg, mlen, digest);
    return ecdsa_p521_verify_digest(digest, 64, sig, siglen, pub, publen);
}
static const u8 OID_EC_PUBKEY[7]={0x2a,0x86,0x48,0xce,0x3d,0x02,0x01};
static const u8 OID_PRIME256V1[8]={0x2a,0x86,0x48,0xce,0x3d,0x03,0x01,0x07};
static const u8 OID_SECP384R1[5]={0x2b,0x81,0x04,0x00,0x22};
static const u8 OID_SECP521R1[5]={0x2b,0x81,0x04,0x00,0x23};
static int x509_ec_pubkey(const struct x509 *c, const u8 **pub, u32 *publen) {
    const u8 *p=c->spki, *end=p+c->spki_len, *v, *alg, *bs;
    u32 vl, alglen, bsl; u8 tag;
    if (der_tlv(p,end,&tag,&v,&vl,0,0)!=0 || tag!=0x30) return -1;
    p=v; end=v+vl;
    if (der_tlv(p,end,&tag,&alg,&alglen,0,0)!=0 || tag!=0x30) return -1;
    p=alg+alglen;
    const u8 *q=alg, *qe=alg+alglen, *oid; u32 oidlen;
    if (der_tlv(q,qe,&tag,&oid,&oidlen,0,0)!=0 || tag!=0x06) return -1;
    if (!bw_eq(oid,oidlen,OID_EC_PUBKEY,sizeof(OID_EC_PUBKEY))) return -1;
    q=oid+oidlen;
    if (der_tlv(q,qe,&tag,&oid,&oidlen,0,0)!=0 || tag!=0x06) return -1;
    int is256 = bw_eq(oid,oidlen,OID_PRIME256V1,sizeof(OID_PRIME256V1));
    int is384 = bw_eq(oid,oidlen,OID_SECP384R1,sizeof(OID_SECP384R1));
    int is521 = bw_eq(oid,oidlen,OID_SECP521R1,sizeof(OID_SECP521R1));
    if (!is256 && !is384 && !is521) return -1;
    if (der_tlv(p,end,&tag,&bs,&bsl,0,0)!=0 || tag!=0x03 || bsl<3) return -1;
    if (bs[0]!=0) return -1;
    const u8 *pt=bs+1; u32 plen=bsl-1;
    if ((is256 && plen!=65) || (is384 && plen!=97) || (is521 && plen!=133) || pt[0]!=4) return -1;
    *pub=pt; *publen=plen;
    return 0;
}
static int rsa_pkcs1_encrypt(const u8 *msg, u32 mlen, const u8 *mod, u32 k, u32 exp, u8 *out) {
    if (k < mlen + 11) return -1;
    u8 em[512];
    u32 ps=k-mlen-3;
    em[0]=0; em[1]=2;
    u8 rnd[64];
    u32 got=0;
    while (got<ps) {
        u32 want=ps-got; if (want>64) want=64;
        if (u_getrandom(rnd,want)<0) return -1;
        for (u32 i=0;i<want;i++) if (rnd[i]) em[2+got++]=rnd[i];
    }
    em[2+ps]=0;
    for (u32 i=0;i<mlen;i++) em[3+ps+i]=msg[i];
    return rsa_pub_enc(em,k,mod,k,exp,out);
}

/* ---- PEM / dosya ---- */
static int b64val(int c) {
    if (c>='A'&&c<='Z') return c-'A';
    if (c>='a'&&c<='z') return c-'a'+26;
    if (c>='0'&&c<='9') return c-'0'+52;
    if (c=='+') return 62; if (c=='/') return 63; return -1;
}
static int pem_next_cert(const u8 *raw, int n, int *pos_io, u8 *out, u32 cap) {
    const char *beg="-----BEGIN CERTIFICATE-----";
    const char *endm="-----END CERTIFICATE-----";
    int pos=*pos_io;
    int blen=(int)strlen(beg), elen=(int)strlen(endm);
    while (pos + blen <= n) {
        int ok=1;
        for (int j=0;j<blen;j++) if (raw[pos+j]!=(u8)beg[j]) { ok=0; break; }
        if (ok) break;
        pos++;
    }
    if (pos + blen > n) { *pos_io=n; return -1; }
    pos += blen;
    u32 olen=0; int val=0,bits=0,ended=0;
    while (pos<n && olen<cap) {
        u8 c=raw[pos++];
        if (c=='-' && pos-1+elen<=n) {
            int ok=1;
            for (int j=0;j<elen;j++) if (raw[pos-1+j]!=(u8)endm[j]) { ok=0; break; }
            if (ok) { pos += elen-1; ended=1; break; }
        }
        if (c=='=') break;
        int v=b64val(c); if (v<0) continue;
        val=(val<<6)|v; bits+=6;
        if (bits>=8) { bits-=8; out[olen++]=(u8)(val>>bits); }
    }
    *pos_io=pos;
    if (!ended && olen==0) return -1;
    return (int)olen;
}
static int pem_next_crl(const u8 *raw, int n, int *pos_io, u8 *out, u32 cap) {
    const char *beg="-----BEGIN X509 CRL-----";
    const char *endm="-----END X509 CRL-----";
    int pos=*pos_io;
    int blen=(int)strlen(beg), elen=(int)strlen(endm);
    while (pos + blen <= n) {
        int ok=1;
        for (int j=0;j<blen;j++) if (raw[pos+j]!=(u8)beg[j]) { ok=0; break; }
        if (ok) break;
        pos++;
    }
    if (pos + blen > n) { *pos_io=n; return -1; }
    pos += blen;
    u32 olen=0; int val=0,bits=0,ended=0;
    while (pos<n && olen<cap) {
        u8 c=raw[pos++];
        if (c=='-' && pos-1+elen<=n) {
            int ok=1;
            for (int j=0;j<elen;j++) if (raw[pos-1+j]!=(u8)endm[j]) { ok=0; break; }
            if (ok) { pos += elen-1; ended=1; break; }
        }
        if (c=='=') break;
        int v=b64val(c); if (v<0) continue;
        val=(val<<6)|v; bits+=6;
        if (bits>=8) { bits-=8; out[olen++]=(u8)(val>>bits); }
    }
    *pos_io=pos;
    if (!ended && olen==0) return -1;
    return (int)olen;
}
static int load_pem_cert(const char *path, u8 *out, u32 cap) {
    int fd=open(path,O_RDONLY);
    if (fd<0) return -1;
    static u8 raw[16384]; long n=read(fd,raw,sizeof(raw)); close(fd);
    if (n<=0) return -1;
    int pos=0;
    return pem_next_cert(raw,(int)n,&pos,out,cap);
}

/* ---- X25519 (Curve25519 ECDHE, RFC 7748) ---- */
#define FE_MASK ((1ULL << 51) - 1)
typedef struct { u64 v[5]; } fe25519;
static void fe_copy(fe25519 *h, const fe25519 *f) { for (int i=0;i<5;i++) h->v[i]=f->v[i]; }
static void fe_0(fe25519 *h) { for (int i=0;i<5;i++) h->v[i]=0; }
static void fe_1(fe25519 *h) { fe_0(h); h->v[0]=1; }
static void fe_frombytes(fe25519 *h, const u8 s[32]) {
    fe_0(h);
    for (int bit=0; bit<255; bit++)
        if ((s[bit >> 3] >> (bit & 7)) & 1)
            h->v[bit / 51] |= (1ULL << (bit % 51));
}
static void fe_tobytes(u8 out[32], const fe25519 *f) {
    fe25519 h = *f;
    for (int i=0;i<32;i++) out[i]=0;
    for (int bit=0; bit<255; bit++)
        if ((h.v[bit / 51] >> (bit % 51)) & 1)
            out[bit >> 3] |= (u8)(1u << (bit & 7));
}
static void fe_carry(fe25519 *h) {
    u64 c;
    c=h->v[0]>>51; h->v[0]&=FE_MASK; h->v[1]+=c;
    c=h->v[1]>>51; h->v[1]&=FE_MASK; h->v[2]+=c;
    c=h->v[2]>>51; h->v[2]&=FE_MASK; h->v[3]+=c;
    c=h->v[3]>>51; h->v[3]&=FE_MASK; h->v[4]+=c;
    c=h->v[4]>>51; h->v[4]&=FE_MASK; h->v[0]+=19*c;
    c=h->v[0]>>51; h->v[0]&=FE_MASK; h->v[1]+=c;
}
static void fe_add(fe25519 *h, const fe25519 *f, const fe25519 *g) {
    for (int i=0;i<5;i++) h->v[i]=f->v[i]+g->v[i];
    fe_carry(h);
}
static void fe_sub(fe25519 *h, const fe25519 *f, const fe25519 *g) {
    h->v[0]=f->v[0]+((1ULL<<52)-38)-g->v[0];
    for (int i=1;i<5;i++) h->v[i]=f->v[i]+((1ULL<<52)-2)-g->v[i];
    fe_carry(h);
}
static void fe_mul(fe25519 *h, const fe25519 *f, const fe25519 *g) {
    u64 f0=f->v[0],f1=f->v[1],f2=f->v[2],f3=f->v[3],f4=f->v[4];
    u64 g0=g->v[0],g1=g->v[1],g2=g->v[2],g3=g->v[3],g4=g->v[4];
    unsigned __int128 t0=(unsigned __int128)f0*g0 + 19*((unsigned __int128)f1*g4 + (unsigned __int128)f2*g3 + (unsigned __int128)f3*g2 + (unsigned __int128)f4*g1);
    unsigned __int128 t1=(unsigned __int128)f0*g1 + (unsigned __int128)f1*g0 + 19*((unsigned __int128)f2*g4 + (unsigned __int128)f3*g3 + (unsigned __int128)f4*g2);
    unsigned __int128 t2=(unsigned __int128)f0*g2 + (unsigned __int128)f1*g1 + (unsigned __int128)f2*g0 + 19*((unsigned __int128)f3*g4 + (unsigned __int128)f4*g3);
    unsigned __int128 t3=(unsigned __int128)f0*g3 + (unsigned __int128)f1*g2 + (unsigned __int128)f2*g1 + (unsigned __int128)f3*g0 + 19*((unsigned __int128)f4*g4);
    unsigned __int128 t4=(unsigned __int128)f0*g4 + (unsigned __int128)f1*g3 + (unsigned __int128)f2*g2 + (unsigned __int128)f3*g1 + (unsigned __int128)f4*g0;
    unsigned __int128 c;
    c=t0>>51; t0&=FE_MASK; t1+=c;
    c=t1>>51; t1&=FE_MASK; t2+=c;
    c=t2>>51; t2&=FE_MASK; t3+=c;
    c=t3>>51; t3&=FE_MASK; t4+=c;
    c=t4>>51; t4&=FE_MASK; t0+=19*c;
    c=t0>>51; t0&=FE_MASK; t1+=c;
    h->v[0]=(u64)t0; h->v[1]=(u64)t1; h->v[2]=(u64)t2; h->v[3]=(u64)t3; h->v[4]=(u64)t4;
}
static void fe_sq(fe25519 *h, const fe25519 *f) { fe_mul(h,f,f); }
static void fe_cswap(fe25519 *a, fe25519 *b, int swap) {
    u64 mask = (u64)0 - (u64)(swap != 0);
    for (int i=0;i<5;i++) { u64 x=(a->v[i]^b->v[i])&mask; a->v[i]^=x; b->v[i]^=x; }
}
static void fe_inv(fe25519 *out, const fe25519 *z) {
    static const u8 exp[32] = {0xeb,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
        0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
        0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x7f};
    fe25519 r, base = *z;
    fe_1(&r);
    for (int bit=254; bit>=0; bit--) {
        fe_sq(&r,&r);
        if ((exp[bit >> 3] >> (bit & 7)) & 1) fe_mul(&r,&r,&base);
    }
    *out = r;
}
static void x25519_scalarmult(u8 out[32], const u8 scalar_in[32], const u8 point[32]) {
    u8 k[32];
    for (int i=0;i<32;i++) k[i]=scalar_in[i];
    k[0]&=248; k[31]&=127; k[31]|=64;
    fe25519 x1,x2,z2,x3,z3;
    fe_frombytes(&x1,point);
    fe_1(&x2); fe_0(&z2); fe_copy(&x3,&x1); fe_1(&z3);
    fe25519 a24; fe_0(&a24); a24.v[0]=121665;
    int swap=0;
    for (int t=254; t>=0; t--) {
        int kt = (k[t >> 3] >> (t & 7)) & 1;
        swap ^= kt;
        fe_cswap(&x2,&x3,swap); fe_cswap(&z2,&z3,swap); swap=kt;
        fe25519 A,AA,B,BB,E,C,D,DA,CB,tmp;
        fe_add(&A,&x2,&z2); fe_sq(&AA,&A);
        fe_sub(&B,&x2,&z2); fe_sq(&BB,&B);
        fe_sub(&E,&AA,&BB);
        fe_add(&C,&x3,&z3);
        fe_sub(&D,&x3,&z3);
        fe_mul(&DA,&D,&A);
        fe_mul(&CB,&C,&B);
        fe_add(&tmp,&DA,&CB); fe_sq(&x3,&tmp);
        fe_sub(&tmp,&DA,&CB); fe_sq(&tmp,&tmp); fe_mul(&z3,&x1,&tmp);
        fe_mul(&x2,&AA,&BB);
        fe_mul(&tmp,&a24,&E); fe_add(&tmp,&AA,&tmp); fe_mul(&z2,&E,&tmp);
    }
    fe_cswap(&x2,&x3,swap); fe_cswap(&z2,&z3,swap);
    fe25519 res; fe_inv(&res,&z2); fe_mul(&res,&x2,&res);
    fe_tobytes(out,&res);
}


/* ---- SHA-512 (Ed25519 icin) ---- */
static u64 ror64(u64 x, int n) { return (x >> n) | (x << (64 - n)); }
static const u64 SHA512_K[80] = {
    0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,
    0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
    0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
    0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL
};
struct sha512_ctx { u64 h[8]; u64 len; u8 buf[128]; u32 used; };
static void sha512_block(struct sha512_ctx *c, const u8 *p) {
    u64 w[80];
    for (int i=0;i<16;i++)
        w[i]=((u64)p[i*8]<<56)|((u64)p[i*8+1]<<48)|((u64)p[i*8+2]<<40)|((u64)p[i*8+3]<<32)|
             ((u64)p[i*8+4]<<24)|((u64)p[i*8+5]<<16)|((u64)p[i*8+6]<<8)|(u64)p[i*8+7];
    for (int i=16;i<80;i++) {
        u64 s0=ror64(w[i-15],1)^ror64(w[i-15],8)^(w[i-15]>>7);
        u64 s1=ror64(w[i-2],19)^ror64(w[i-2],61)^(w[i-2]>>6);
        w[i]=w[i-16]+s0+w[i-7]+s1;
    }
    u64 a=c->h[0],b=c->h[1],cc=c->h[2],d=c->h[3],e=c->h[4],f=c->h[5],g=c->h[6],h=c->h[7];
    for (int i=0;i<80;i++) {
        u64 S1=ror64(e,14)^ror64(e,18)^ror64(e,41);
        u64 ch=(e&f)^(~e&g);
        u64 t1=h+S1+ch+SHA512_K[i]+w[i];
        u64 S0=ror64(a,28)^ror64(a,34)^ror64(a,39);
        u64 maj=(a&b)^(a&cc)^(b&cc);
        u64 t2=S0+maj;
        h=g; g=f; f=e; e=d+t1; d=cc; cc=b; b=a; a=t1+t2;
    }
    c->h[0]+=a; c->h[1]+=b; c->h[2]+=cc; c->h[3]+=d;
    c->h[4]+=e; c->h[5]+=f; c->h[6]+=g; c->h[7]+=h;
}
static void sha512_update(struct sha512_ctx *c, const u8 *p, u32 n) {
    c->len += n;
    while (n) {
        u32 take=128-c->used; if (take>n) take=n;
        for (u32 i=0;i<take;i++) c->buf[c->used+i]=p[i];
        c->used+=take; p+=take; n-=take;
        if (c->used==128) { sha512_block(c,c->buf); c->used=0; }
    }
}
static void sha512_buf(const u8 *p, u32 n, u8 out[64]) {
    struct sha512_ctx c;
    c.h[0]=0x6a09e667f3bcc908ULL; c.h[1]=0xbb67ae8584caa73bULL;
    c.h[2]=0x3c6ef372fe94f82bULL; c.h[3]=0xa54ff53a5f1d36f1ULL;
    c.h[4]=0x510e527fade682d1ULL; c.h[5]=0x9b05688c2b3e6c1fULL;
    c.h[6]=0x1f83d9abfb41bd6bULL; c.h[7]=0x5be0cd19137e2179ULL;
    c.len=0; c.used=0;
    sha512_update(&c,p,n);
    u64 bits_hi=c.len>>61, bits_lo=c.len<<3;
    c.buf[c.used++]=0x80;
    if (c.used>112) {
        while (c.used<128) c.buf[c.used++]=0;
        sha512_block(&c,c.buf); c.used=0;
    }
    while (c.used<112) c.buf[c.used++]=0;
    for (int i=0;i<8;i++) c.buf[112+i]=(u8)(bits_hi>>(56-i*8));
    for (int i=0;i<8;i++) c.buf[120+i]=(u8)(bits_lo>>(56-i*8));
    sha512_block(&c,c.buf);
    for (int i=0;i<8;i++) {
        u64 v=c.h[i];
        for (int j=0;j<8;j++) out[i*8+j]=(u8)(v>>(56-j*8));
    }
}

/* ---- SHA-384 + HMAC-SHA384 (TLS_AES_256_GCM_SHA384) ---- */
static void sha384_init(struct sha512_ctx *c) {
    c->h[0]=0xcbbb9d5dc1059ed8ULL; c->h[1]=0x629a292a367cd507ULL;
    c->h[2]=0x9159015a3070dd17ULL; c->h[3]=0x152fecd8f70e5939ULL;
    c->h[4]=0x67332667ffc00b31ULL; c->h[5]=0x8eb44a8768581511ULL;
    c->h[6]=0xdb0c2e0d64f98fa7ULL; c->h[7]=0x47b5481dbefa4fa4ULL;
    c->len=0; c->used=0;
}
static void sha384_buf(const u8 *p, u32 n, u8 out[48]) {
    struct sha512_ctx c;
    sha384_init(&c);
    sha512_update(&c,p,n);
    u64 bits_hi=c.len>>61, bits_lo=c.len<<3;
    c.buf[c.used++]=0x80;
    if (c.used>112) {
        while (c.used<128) c.buf[c.used++]=0;
        sha512_block(&c,c.buf); c.used=0;
    }
    while (c.used<112) c.buf[c.used++]=0;
    for (int i=0;i<8;i++) c.buf[112+i]=(u8)(bits_hi>>(56-i*8));
    for (int i=0;i<8;i++) c.buf[120+i]=(u8)(bits_lo>>(56-i*8));
    sha512_block(&c,c.buf);
    for (int i=0;i<6;i++) {
        u64 v=c.h[i];
        for (int j=0;j<8;j++) out[i*8+j]=(u8)(v>>(56-j*8));
    }
}
static void hmac_sha384(const u8 *key, u32 klen, const u8 *p1, u32 l1,
                        const u8 *p2, u32 l2, const u8 *p3, u32 l3, u8 out[48]) {
    u8 k[128], ipad[128], opad[128];
    for (int i=0;i<128;i++) k[i]=0;
    if (klen>128) sha384_buf(key,klen,k); else for (u32 i=0;i<klen;i++) k[i]=key[i];
    for (int i=0;i<128;i++) { ipad[i]=k[i]^0x36; opad[i]=k[i]^0x5c; }
    struct sha512_ctx c; u8 ih[48];
    sha384_init(&c); sha512_update(&c,ipad,128);
    if (p1&&l1) sha512_update(&c,p1,l1);
    if (p2&&l2) sha512_update(&c,p2,l2);
    if (p3&&l3) sha512_update(&c,p3,l3);
    {
        u64 bits_hi=c.len>>61, bits_lo=c.len<<3;
        c.buf[c.used++]=0x80;
        if (c.used>112) { while (c.used<128) c.buf[c.used++]=0; sha512_block(&c,c.buf); c.used=0; }
        while (c.used<112) c.buf[c.used++]=0;
        for (int i=0;i<8;i++) c.buf[112+i]=(u8)(bits_hi>>(56-i*8));
        for (int i=0;i<8;i++) c.buf[120+i]=(u8)(bits_lo>>(56-i*8));
        sha512_block(&c,c.buf);
        for (int i=0;i<6;i++) { u64 v=c.h[i]; for (int j=0;j<8;j++) ih[i*8+j]=(u8)(v>>(56-j*8)); }
    }
    sha384_init(&c); sha512_update(&c,opad,128); sha512_update(&c,ih,48);
    {
        u64 bits_hi=c.len>>61, bits_lo=c.len<<3;
        c.buf[c.used++]=0x80;
        if (c.used>112) { while (c.used<128) c.buf[c.used++]=0; sha512_block(&c,c.buf); c.used=0; }
        while (c.used<112) c.buf[c.used++]=0;
        for (int i=0;i<8;i++) c.buf[112+i]=(u8)(bits_hi>>(56-i*8));
        for (int i=0;i<8;i++) c.buf[120+i]=(u8)(bits_lo>>(56-i*8));
        sha512_block(&c,c.buf);
        for (int i=0;i<6;i++) { u64 v=c.h[i]; for (int j=0;j<8;j++) out[i*8+j]=(u8)(v>>(56-j*8)); }
    }
}

/* ---- Ed25519 dogrulama (RFC 8032, TLS 1.3 ed25519) ---- */
static const u8 ED25519_D[32] = {0xa3,0x78,0x59,0x13,0xca,0x4d,0xeb,0x75,0xab,0xd8,0x41,0x41,0x4d,0x0a,0x70,0x00,0x98,0xe8,0x79,0x77,0x79,0x40,0xc7,0x8c,0x73,0xfe,0x6f,0x2b,0xee,0x6c,0x03,0x52};
static const u8 ED25519_D2[32] = {0x59,0xf1,0xb2,0x26,0x94,0x9b,0xd6,0xeb,0x56,0xb1,0x83,0x82,0x9a,0x14,0xe0,0x00,0x30,0xd1,0xf3,0xee,0xf2,0x80,0x8e,0x19,0xe7,0xfc,0xdf,0x56,0xdc,0xd9,0x06,0x24};
static const u8 ED25519_BX[32] = {0x1a,0xd5,0x25,0x8f,0x60,0x2d,0x56,0xc9,0xb2,0xa7,0x25,0x95,0x60,0xc7,0x2c,0x69,0x5c,0xdc,0xd6,0xfd,0x31,0xe2,0xa4,0xc0,0xfe,0x53,0x6e,0xcd,0xd3,0x36,0x69,0x21};
static const u8 ED25519_BY[32] = {0x58,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66,0x66};
static const u8 ED25519_SQRTM1[32] = {0xb0,0xa0,0x0e,0x4a,0x27,0x1b,0xee,0xc4,0x78,0xe4,0x2f,0xad,0x06,0x18,0x43,0x2f,0xa7,0xd7,0xfb,0x3d,0x99,0x00,0x4d,0x2b,0x0b,0xdf,0xc1,0x4f,0x80,0x24,0x83,0x2b};
static const u8 ED25519_P_BYTES[32] = {0xed,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x7f};
static const u8 ED25519_L_BYTES[32] = {0xed,0xd3,0xf5,0x5c,0x1a,0x63,0x12,0x58,0xd6,0x9c,0xf7,0xa2,0xde,0xf9,0xde,0x14,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x10};
static const u8 ED25519_EXP_SQRT[32] = {0xfe,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x0f};
static int le_bytes_cmp(const u8 a[32], const u8 b[32]) {
    for (int i=31;i>=0;i--) { if (a[i]>b[i]) return 1; if (a[i]<b[i]) return -1; }
    return 0;
}
static int fe_lt_p(const u8 b[32]) { return le_bytes_cmp(b,ED25519_P_BYTES)<0; }
static void le_bytes_sub(u8 a[32], const u8 b[32]) {
    u64 borrow=0;
    for (int i=0;i<32;i++) {
        u64 d=(u64)a[i]-(u64)b[i]-borrow;
        a[i]=(u8)d; borrow=(d>>8)&1ULL;
    }
}
static void fe_canon_tobytes(const fe25519 *f, u8 out[32]) {
    fe25519 t=*f;
    fe_carry(&t); fe_carry(&t);
    fe_tobytes(out,&t);
    if (le_bytes_cmp(out,ED25519_P_BYTES)>=0) le_bytes_sub(out,ED25519_P_BYTES);
}
static int fe_eq(const fe25519 *a, const fe25519 *b) {
    u8 ab[32],bb[32];
    fe_canon_tobytes(a,ab); fe_canon_tobytes(b,bb);
    return memcmp(ab,bb,32)==0;
}
static int fe_iszero(const fe25519 *a) {
    u8 ab[32]; fe_canon_tobytes(a,ab);
    for (int i=0;i<32;i++) if (ab[i]) return 0;
    return 1;
}
static int fe_isodd(const fe25519 *a) {
    u8 ab[32]; fe_canon_tobytes(a,ab); return ab[0]&1;
}
static void fe_neg(fe25519 *out, const fe25519 *a) {
    fe25519 z; fe_0(&z); fe_sub(out,&z,a);
}
static void fe_pow_u8(fe25519 *out, const fe25519 *base, const u8 exp[32]) {
    fe25519 r, b=*base; fe_1(&r);
    for (int bit=254;bit>=0;bit--) {
        fe_sq(&r,&r);
        if ((exp[bit>>3]>>(bit&7))&1) fe_mul(&r,&r,&b);
    }
    *out=r;
}
typedef struct { fe25519 X,Y,Z,T; } ed_point;
static void ed_identity(ed_point *p) {
    fe_0(&p->X); fe_1(&p->Y); fe_1(&p->Z); fe_0(&p->T);
}
static int ed_decompress(ed_point *p, const u8 enc[32]) {
    u8 yb[32];
    for (int i=0;i<32;i++) yb[i]=enc[i];
    int sign=yb[31]>>7; yb[31]&=0x7f;
    if (!fe_lt_p(yb)) return -1;
    fe25519 y,y2,one,u,v,vinv,x2,x,xsq,d,sm;
    fe_frombytes(&y,yb);
    fe_1(&one);
    fe_sq(&y2,&y);
    fe_sub(&u,&y2,&one);
    fe_frombytes(&d,ED25519_D);
    fe_mul(&v,&d,&y2); fe_add(&v,&v,&one);
    if (fe_iszero(&v)) return -1;
    fe_inv(&vinv,&v);
    fe_mul(&x2,&u,&vinv);
    fe_pow_u8(&x,&x2,ED25519_EXP_SQRT);
    fe_sq(&xsq,&x);
    if (!fe_eq(&xsq,&x2)) {
        fe_frombytes(&sm,ED25519_SQRTM1);
        fe_mul(&x,&x,&sm);
        fe_sq(&xsq,&x);
        if (!fe_eq(&xsq,&x2)) return -1;
    }
    if (fe_isodd(&x)!=sign) {
        if (fe_iszero(&x)) return -1;
        fe_neg(&x,&x);
    }
    p->X=x; p->Y=y; p->Z=one; fe_mul(&p->T,&x,&y);
    return 0;
}
static void ed_add(ed_point *out, const ed_point *p, const ed_point *q) {
    fe25519 t1,t2,a,b,c,d,e,f,g,h,d2;
    fe_sub(&t1,&p->Y,&p->X);
    fe_sub(&t2,&q->Y,&q->X);
    fe_mul(&a,&t1,&t2);
    fe_add(&t1,&p->Y,&p->X);
    fe_add(&t2,&q->Y,&q->X);
    fe_mul(&b,&t1,&t2);
    fe_mul(&t1,&p->T,&q->T);
    fe_frombytes(&d2,ED25519_D2);
    fe_mul(&c,&t1,&d2);
    fe_mul(&t1,&p->Z,&q->Z);
    fe_add(&d,&t1,&t1);
    fe_sub(&e,&b,&a);
    fe_sub(&f,&d,&c);
    fe_add(&g,&d,&c);
    fe_add(&h,&b,&a);
    fe_mul(&out->X,&e,&f);
    fe_mul(&out->Y,&g,&h);
    fe_mul(&out->T,&e,&h);
    fe_mul(&out->Z,&f,&g);
}
static void ed_scalar_mul(ed_point *out, const ed_point *base, const u8 scalar[32]) {
    ed_point r; ed_identity(&r);
    for (int bit=255;bit>=0;bit--) {
        ed_add(&r,&r,&r);
        if ((scalar[bit>>3]>>(bit&7))&1) ed_add(&r,&r,base);
    }
    *out=r;
}
static int ed_encode(const ed_point *p, u8 out[32]) {
    if (fe_iszero(&p->Z)) return -1;
    fe25519 zinv,x,y;
    fe_inv(&zinv,&p->Z);
    fe_mul(&x,&p->X,&zinv);
    fe_mul(&y,&p->Y,&zinv);
    fe_canon_tobytes(&y,out);
    if (fe_isodd(&x)) out[31]|=0x80;
    return 0;
}
static int u256_cmp_le(const u32 a[8], const u32 b[8]) {
    for (int i=7;i>=0;i--) { if (a[i]>b[i]) return 1; if (a[i]<b[i]) return -1; }
    return 0;
}
static void u256_sub_le(u32 a[8], const u32 b[8]) {
    u64 borrow=0;
    for (int i=0;i<8;i++) {
        u64 d=(u64)a[i]-(u64)b[i]-borrow;
        a[i]=(u32)d; borrow=(d>>32)&1ULL;
    }
}
static void ed_sc_reduce64(const u8 in[64], u8 out[32]) {
    static const u32 L[8]={0x5cf5d3edU,0x5812631aU,0xa2f79cd6U,0x14def9deU,
                           0,0,0,0x10000000U};
    u32 r[8]={0,0,0,0,0,0,0,0};
    for (int bit=511;bit>=0;bit--) {
        u32 carry=(in[bit>>3]>>(bit&7))&1U;
        for (int i=0;i<8;i++) {
            u32 nc=r[i]>>31;
            r[i]=(r[i]<<1)|carry;
            carry=nc;
        }
        if (u256_cmp_le(r,L)>=0) u256_sub_le(r,L);
    }
    for (int i=0;i<8;i++) {
        out[i*4]=(u8)(r[i]&0xff); out[i*4+1]=(u8)((r[i]>>8)&0xff);
        out[i*4+2]=(u8)((r[i]>>16)&0xff); out[i*4+3]=(u8)((r[i]>>24)&0xff);
    }
}
static int ed25519_verify(const u8 *msg, u32 mlen, const u8 *sig, u32 siglen,
                          const u8 *pub, u32 publen) {
    if (!msg || !sig || !pub || siglen!=64 || publen!=32) return -1;
    /* S < L zorunlu (RFC 8032) */
    if (le_bytes_cmp(sig+32,ED25519_L_BYTES)>=0) return -1;
    ed_point A,negA,base,SB,kA,sum;
    if (ed_decompress(&A,pub)!=0) return -1;
    fe_frombytes(&base.X,ED25519_BX); fe_frombytes(&base.Y,ED25519_BY);
    fe_1(&base.Z); fe_mul(&base.T,&base.X,&base.Y);
    negA.X=A.X; negA.Y=A.Y; negA.Z=A.Z;
    fe_neg(&negA.X,&A.X); fe_neg(&negA.T,&A.T);
    /* k = SHA512(R || A || M) mod L */
    struct sha512_ctx sc;
    sc.h[0]=0x6a09e667f3bcc908ULL; sc.h[1]=0xbb67ae8584caa73bULL;
    sc.h[2]=0x3c6ef372fe94f82bULL; sc.h[3]=0xa54ff53a5f1d36f1ULL;
    sc.h[4]=0x510e527fade682d1ULL; sc.h[5]=0x9b05688c2b3e6c1fULL;
    sc.h[6]=0x1f83d9abfb41bd6bULL; sc.h[7]=0x5be0cd19137e2179ULL;
    sc.len=0; sc.used=0;
    sha512_update(&sc,sig,32);
    sha512_update(&sc,pub,32);
    sha512_update(&sc,msg,mlen);
    u8 digest[64];
    {
        u64 bits_hi=sc.len>>61, bits_lo=sc.len<<3;
        sc.buf[sc.used++]=0x80;
        if (sc.used>112) { while(sc.used<128) sc.buf[sc.used++]=0; sha512_block(&sc,sc.buf); sc.used=0; }
        while (sc.used<112) sc.buf[sc.used++]=0;
        for (int i=0;i<8;i++) sc.buf[112+i]=(u8)(bits_hi>>(56-i*8));
        for (int i=0;i<8;i++) sc.buf[120+i]=(u8)(bits_lo>>(56-i*8));
        sha512_block(&sc,sc.buf);
        for (int i=0;i<8;i++) { u64 v=sc.h[i]; for (int j=0;j<8;j++) digest[i*8+j]=(u8)(v>>(56-j*8)); }
    }
    u8 k[32]; ed_sc_reduce64(digest,k);
    ed_scalar_mul(&SB,&base,sig+32);
    ed_scalar_mul(&kA,&negA,k);
    ed_add(&sum,&SB,&kA);
    u8 enc[32];
    if (ed_encode(&sum,enc)!=0) return -1;
    return memcmp(enc,sig,32)==0 ? 0 : -1;
}
/* ---- Faz 4.35: SHAKE-256 (Ed448 icin) ---- */
static const u64 KECCAK_RC[24]={
    0x0000000000000001ULL,0x0000000000008082ULL,0x800000000000808aULL,0x8000000080008000ULL,
    0x000000000000808bULL,0x0000000080000001ULL,0x8000000080008081ULL,0x8000000000008009ULL,
    0x000000000000008aULL,0x0000000000000088ULL,0x0000000080008009ULL,0x000000008000000aULL,
    0x000000008000808bULL,0x800000000000008bULL,0x8000000000008089ULL,0x8000000000008003ULL,
    0x8000000000008002ULL,0x8000000000000080ULL,0x000000000000800aULL,0x800000008000000aULL,
    0x8000000080008081ULL,0x8000000000008080ULL,0x0000000080000001ULL,0x8000000080008008ULL};
static const u8 KECCAK_ROT[25]={
    0,1,62,28,27, 36,44,6,55,20, 3,10,43,25,39, 41,45,15,21,8, 18,2,61,56,14};
static void keccak_f1600(u64 st[25]) {
    for (int round = 0; round < 24; round++) {
        u64 C[5], D[5], B[25];
        for (int x = 0; x < 5; x++) C[x] = st[x] ^ st[x+5] ^ st[x+10] ^ st[x+15] ^ st[x+20];
        for (int x = 0; x < 5; x++) D[x] = C[(x+4)%5] ^ ((C[(x+1)%5] << 1) | (C[(x+1)%5] >> 63));
        for (int y = 0; y < 5; y++) for (int x = 0; x < 5; x++) st[x+5*y] ^= D[x];
        for (int y = 0; y < 5; y++) for (int x = 0; x < 5; x++) {
            int idx = x + 5*y;
            int nx = y, ny = (2*x + 3*y) % 5;
            int n = KECCAK_ROT[idx];
            u64 v = st[idx];
            B[nx+5*ny] = n ? ((v << n) | (v >> (64-n))) : v;
        }
        for (int y = 0; y < 5; y++) for (int x = 0; x < 5; x++) {
            int idx = x + 5*y;
            st[idx] = B[idx] ^ (~B[((x+1)%5)+5*y] & B[((x+2)%5)+5*y]);
        }
        st[0] ^= KECCAK_RC[round];
    }
}
struct shake_ctx { u64 st[25]; u8 buf[136]; u32 pos; };
static void shake_init(struct shake_ctx *c) {
    for (int i = 0; i < 25; i++) c->st[i] = 0;
    c->pos = 0;
}
static void shake_absorb_block(struct shake_ctx *c, const u8 *in) {
    for (int i = 0; i < 17; i++) {
        u64 lane = 0;
        for (int j = 7; j >= 0; j--) lane = (lane << 8) | in[i*8+j];
        c->st[i] ^= lane;
    }
    keccak_f1600(c->st);
}
static void shake_update(struct shake_ctx *c, const u8 *in, u32 len) {
    while (len) {
        u32 take = 136 - c->pos;
        if (take > len) take = len;
        for (u32 i = 0; i < take; i++) c->buf[c->pos+i] = in[i];
        c->pos += take; in += take; len -= take;
        if (c->pos == 136) { shake_absorb_block(c, c->buf); c->pos = 0; }
    }
}
static void shake_final(struct shake_ctx *c, u8 *out, u32 outlen) {
    for (u32 i = c->pos; i < 136; i++) c->buf[i] = 0;
    c->buf[c->pos] ^= 0x1F;
    c->buf[135] ^= 0x80;
    shake_absorb_block(c, c->buf);
    u32 done = 0;
    while (done < outlen) {
        u32 take = 136;
        if (take > outlen - done) take = outlen - done;
        for (u32 i = 0; i < take; i++) {
            u32 o = done + i;
            out[o] = (u8)(c->st[o >> 3] >> ((o & 7) * 8));
        }
        done += take;
        if (done < outlen) keccak_f1600(c->st);
    }
}
static void shake256_buf(const u8 *in, u32 inlen, u8 *out, u32 outlen) {
    struct shake_ctx c; shake_init(&c); shake_update(&c, in, inlen); shake_final(&c, out, outlen);
}

/* ---- Faz 4.35: Ed448 (Goldilocks) dogrulama ---- */
static const u32 ED448_P[14] = {
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xfffffffeu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu
};
static const u32 ED448_PM2[14] = {
    0xfffffffdu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xfffffffeu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu
};
static const u32 ED448_L[14] = {
    0xab5844f3u,0x2378c292u,0x8dc58f55u,0x216cc272u,
    0xaed63690u,0xc44edb49u,0x7cca23e9u,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0x3fffffffu
};
static const u32 ED448_D[14] = {
    0xffff6756u,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xfffffffeu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0xffffffffu
};
static const u32 ED448_GX[14] = {
    0xc70cc05eu,0x2626a82bu,0x8b00938eu,0x433b80e1u,
    0x2ab66511u,0x12ae1af7u,0xa3d3a464u,0xea6de324u,
    0x470f1767u,0x9e146570u,0x22bf36dau,0x221d15a6u,
    0x6bed0dedu,0x4f1970c6u
};
static const u32 ED448_GY[14] = {
    0xf230fa14u,0x9808795bu,0x4ed7c8adu,0xfdbd132cu,
    0xe67c39c4u,0x3ad3ff1cu,0x05a0c2d7u,0x87789c1eu,
    0x6ca39840u,0x4bea7373u,0x56c9c762u,0x88762037u,
    0x6eb6bc24u,0x693f4671u
};
static const u32 ED448_EXP[14] = {
    0x00000000u,0x00000000u,0x00000000u,0x00000000u,
    0x00000000u,0x00000000u,0xc0000000u,0xffffffffu,
    0xffffffffu,0xffffffffu,0xffffffffu,0xffffffffu,
    0xffffffffu,0x3fffffffu
};
static void bn14_set(bn *x, const u32 l[14]) {
    bn_zero(x);
    for (int i = 0; i < 14; i++) x->a[i] = l[i];
}
static void bn14_copy(bn *out, const bn *in) {
    bn_zero(out);
    for (int i = 0; i < 14; i++) out->a[i] = in->a[i];
}
static int bn14_is_zero(const bn *x) {
    for (int i = 0; i < 14; i++) if (x->a[i]) return 0;
    return 1;
}
static int bn14_cmp(const bn *a, const bn *b) { return bn_cmp_n(a, b->a, 14); }
static void bn14_sub_raw(bn *out, const bn *a, const u32 *m) {
    u64 borrow = 0;
    for (int i = 0; i < 14; i++) {
        u64 d = (u64)a->a[i] - (u64)m[i] - borrow;
        out->a[i] = (u32)d;
        borrow = (d >> 32) & 1ULL;
    }
    for (int i = 14; i < BN_L; i++) out->a[i] = 0;
}
static void f448_add(bn *out, const bn *a, const bn *b) {
    static bn t, r;
    bn_zero(&t);
    u64 carry = 0;
    for (int i = 0; i < 14; i++) {
        u64 s2 = (u64)a->a[i] + (u64)b->a[i] + carry;
        t.a[i] = (u32)s2; carry = s2 >> 32;
    }
    if (carry || bn_cmp_n(&t, ED448_P, 14) >= 0) {
        bn14_sub_raw(&r, &t, ED448_P); bn14_copy(out, &r);
    } else bn14_copy(out, &t);
}
static void f448_sub(bn *out, const bn *a, const bn *b) {
    static bn t;
    bn_zero(&t);
    u64 borrow = 0;
    for (int i = 0; i < 14; i++) {
        u64 d = (u64)a->a[i] - (u64)b->a[i] - borrow;
        t.a[i] = (u32)d; borrow = (d >> 32) & 1ULL;
    }
    if (borrow) {
        u64 carry = 0;
        for (int i = 0; i < 14; i++) {
            u64 s2 = (u64)t.a[i] + (u64)ED448_P[i] + carry;
            t.a[i] = (u32)s2; carry = s2 >> 32;
        }
    }
    bn14_copy(out, &t);
}
static void f448_mul(bn *out, const bn *a, const bn *b) { bn_mulmod(a, b, ED448_P, 14, out); }
static void f448_sqr(bn *out, const bn *a) { f448_mul(out, a, a); }
static void f448_dbl(bn *out, const bn *a) { f448_add(out, a, a); }
static void bn14_pow_mod(bn *out, const bn *base, const u32 *exp, const u32 *mod) {
    static bn res, b, tmp;
    bn_zero(&res); res.a[0] = 1;
    bn14_copy(&b, base);
    for (int bit = 447; bit >= 0; bit--) {
        bn_mulmod(&res, &res, mod, 14, &tmp); bn14_copy(&res, &tmp);
        if ((exp[bit >> 5] >> (bit & 31)) & 1u) {
            bn_mulmod(&res, &b, mod, 14, &tmp); bn14_copy(&res, &tmp);
        }
    }
    bn14_copy(out, &res);
}
typedef struct { bn x, y, z, t; } ed448_pt;
static void ed448_add(ed448_pt *out, const ed448_pt *P, const ed448_pt *Q) {
    static bn A, B, C, D, E, F, G, H, tmp, tmp2;
    f448_sub(&tmp, &P->y, &P->x); f448_sub(&tmp2, &Q->y, &Q->x); f448_mul(&A, &tmp, &tmp2);
    f448_add(&tmp, &P->y, &P->x); f448_add(&tmp2, &Q->y, &Q->x); f448_mul(&B, &tmp, &tmp2);
    bn14_set(&tmp, ED448_D); f448_dbl(&tmp, &tmp);
    /* C = T1 * (2d) * T2 */
    f448_mul(&C, &P->t, &tmp); f448_mul(&C, &C, &Q->t);
    f448_mul(&D, &P->z, &Q->z); f448_dbl(&D, &D);
    f448_sub(&E, &B, &A);
    f448_sub(&F, &D, &C);
    f448_add(&G, &D, &C);
    f448_sub(&tmp, &P->y, &P->x); f448_add(&tmp2, &Q->y, &Q->x); f448_mul(&H, &tmp, &tmp2);
    f448_add(&tmp, &P->y, &P->x); f448_sub(&tmp2, &Q->y, &Q->x); f448_mul(&tmp, &tmp, &tmp2);
    f448_add(&H, &H, &tmp);
    f448_mul(&out->x, &E, &F);
    f448_mul(&out->y, &G, &H);
    f448_mul(&out->z, &F, &G);
    f448_mul(&out->t, &E, &H);
}
static void ed448_scalar_mul(ed448_pt *out, const bn *k, const ed448_pt *pt) {
    static ed448_pt res, tmp;
    bn_zero(&res.x); bn_zero(&res.y); bn_zero(&res.z); bn_zero(&res.t);
    res.y.a[0] = 1; res.z.a[0] = 1;
    for (int bit = 447; bit >= 0; bit--) {
        ed448_add(&tmp, &res, &res); res = tmp;
        if ((k->a[bit >> 5] >> (bit & 31)) & 1u) {
            ed448_add(&tmp, &res, pt); res = tmp;
        }
    }
    *out = res;
}
static int ed448_decode(const u8 enc[57], ed448_pt *out) {
    if ((enc[56] & 0x7F) != 0) return -1;
    int sign = (enc[56] >> 7) & 1;
    u8 tmp_enc[57];
    for (int i = 0; i < 57; i++) tmp_enc[i] = enc[i];
    tmp_enc[56] &= 0x7F;
    static bn y, y2, u, v, dy2, ratio, x, inv_v, one, tt;
    bn_zero(&one); one.a[0] = 1;
    bn_from_be(tmp_enc, 0, &y); /* once sifirla */
    {
        bn_zero(&y);
        /* little-endian 57 bayt: bn_from_be ile ayni degeri kur */
        for (int i = 56; i >= 0; i--) {
            u32 carry = tmp_enc[i];
            for (int j = 0; j < BN_L; j++) {
                u64 cur = ((u64)y.a[j] << 8) | carry;
                y.a[j] = (u32)cur; carry = (u32)(cur >> 32);
            }
        }
    }
    if (bn_cmp_n(&y, ED448_P, 14) >= 0) return -1;
    f448_sqr(&y2, &y);
    f448_sub(&u, &one, &y2);
    bn14_set(&dy2, ED448_D); f448_mul(&dy2, &dy2, &y2);
    f448_sub(&v, &one, &dy2);
    bn14_pow_mod(&inv_v, &v, ED448_PM2, ED448_P);
    f448_mul(&ratio, &u, &inv_v);
    bn14_pow_mod(&x, &ratio, ED448_EXP, ED448_P);
    f448_sqr(&tt, &x);
    if (bn14_cmp(&tt, &ratio) != 0) return -1;
    if (((x.a[0] & 1) != (u32)sign)) {
        if (bn14_is_zero(&x)) return -1;
        bn14_sub_raw(&tt, &x, ED448_P); /* tt = x-P (negatif) -> p-x: */
        static bn negx;
        bn_zero(&negx); u64 borrow = 0;
        for (int i = 0; i < 14; i++) {
            u64 dd = (u64)ED448_P[i] - (u64)x.a[i] - borrow;
            negx.a[i] = (u32)dd; borrow = (dd >> 32) & 1ULL;
        }
        bn14_copy(&x, &negx);
        (void)tt;
    }
    bn14_copy(&out->x, &x);
    bn14_copy(&out->y, &y);
    bn_zero(&out->z); out->z.a[0] = 1;
    f448_mul(&out->t, &x, &y);
    return 0;
}
static void bn_reduce_mod_l(bn *x) {
    static bn rem;
    bn_zero(&rem);
    for (int bit = 911; bit >= 0; bit--) {
        u32 carry = (x->a[bit >> 5] >> (bit & 31)) & 1u;
        for (int i = 0; i < 14; i++) {
            u32 nc = rem.a[i] >> 31;
            rem.a[i] = (rem.a[i] << 1) | carry; carry = nc;
        }
        if (bn_cmp_n(&rem, ED448_L, 14) >= 0) {
            static bn tmp;
            bn14_sub_raw(&tmp, &rem, ED448_L); bn14_copy(&rem, &tmp);
        }
    }
    bn14_copy(x, &rem);
}
static int ed448_verify(const u8 *msg, u32 mlen, const u8 *sig, u32 siglen,
                        const u8 *pub, u32 publen) {
    if (!msg || !sig || !pub || siglen != 114 || publen != 57) return -1;
    static bn S;
    bn_zero(&S);
    for (int i = 56; i >= 0; i--) {
        u32 carry = sig[57+i];
        for (int j = 0; j < BN_L; j++) {
            u64 cur = ((u64)S.a[j] << 8) | carry;
            S.a[j] = (u32)cur; carry = (u32)(cur >> 32);
        }
    }
    for (int i = 14; i < BN_L; i++) if (S.a[i]) return -1;
    if (bn_cmp_n(&S, ED448_L, 14) >= 0) return -1;
    static ed448_pt A, R, SB, kA, RHS, tmp;
    if (ed448_decode(pub, &A) != 0) return -1;
    if (ed448_decode(sig, &R) != 0) return -1;
    static u8 hbuf[114];
    {
        struct shake_ctx c; shake_init(&c);
        static const u8 dom[10] = {'S','i','g','E','d','4','4','8',0,0};
        shake_update(&c, dom, 10);
        shake_update(&c, sig, 57);
        shake_update(&c, pub, 57);
        shake_update(&c, msg, mlen);
        shake_final(&c, hbuf, 114);
    }
    static bn kbn;
    bn_zero(&kbn);
    for (int i = 113; i >= 0; i--) {
        u32 carry = hbuf[i];
        for (int j = 0; j < BN_L; j++) {
            u64 cur = ((u64)kbn.a[j] << 8) | carry;
            kbn.a[j] = (u32)cur; carry = (u32)(cur >> 32);
        }
    }
    bn_reduce_mod_l(&kbn);
    static ed448_pt Bpt;
    bn14_set(&Bpt.x, ED448_GX); bn14_set(&Bpt.y, ED448_GY);
    bn_zero(&Bpt.z); Bpt.z.a[0] = 1;
    f448_mul(&Bpt.t, &Bpt.x, &Bpt.y);
    ed448_scalar_mul(&SB, &S, &Bpt);
    ed448_scalar_mul(&kA, &kbn, &A);
    ed448_add(&RHS, &R, &kA);
    static bn lhs1, lhs2;
    f448_mul(&lhs1, &SB.x, &RHS.z);
    f448_mul(&lhs2, &RHS.x, &SB.z);
    if (bn14_cmp(&lhs1, &lhs2) != 0) return -1;
    f448_mul(&lhs1, &SB.y, &RHS.z);
    f448_mul(&lhs2, &RHS.y, &SB.z);
    return bn14_cmp(&lhs1, &lhs2) == 0 ? 0 : -1;
}
static const u8 OID_ED25519[3]={0x2b,0x65,0x70};
static const u8 OID_ED448[3]={0x2b,0x65,0x71};
static int x509_ed_pubkey(const struct x509 *c, const u8 **pub, u32 *publen) {
    const u8 *p=c->spki, *end=p+c->spki_len, *v, *alg, *bs;
    u32 vl, alglen, bsl; u8 tag;
    if (der_tlv(p,end,&tag,&v,&vl,0,0)!=0 || tag!=0x30) return -1;
    p=v; end=v+vl;
    if (der_tlv(p,end,&tag,&alg,&alglen,0,0)!=0 || tag!=0x30) return -1;
    p=alg+alglen;
    const u8 *q=alg, *qe=alg+alglen, *oid; u32 oidlen;
    if (der_tlv(q,qe,&tag,&oid,&oidlen,0,0)!=0 || tag!=0x06) return -1;
    if (!bw_eq(oid,oidlen,OID_ED25519,sizeof(OID_ED25519))) return -1;
    if (der_tlv(p,end,&tag,&bs,&bsl,0,0)!=0 || tag!=0x03 || bsl<2 || bs[0]!=0)
        return -1;
    if (bsl-1 != 32) return -1;
    *pub=bs+1; *publen=32;
    return 0;
}

static int x509_ed448_pubkey(const struct x509 *c, const u8 **pub, u32 *publen) {
    const u8 *p=c->spki, *end=p+c->spki_len, *v, *alg, *bs;
    u32 vl, alglen, bsl; u8 tag;
    if (der_tlv(p,end,&tag,&v,&vl,0,0)!=0 || tag!=0x30) return -1;
    p=v; end=v+vl;
    if (der_tlv(p,end,&tag,&alg,&alglen,0,0)!=0 || tag!=0x30) return -1;
    p=alg+alglen;
    const u8 *q=alg, *qe=alg+alglen, *oid; u32 oidlen;
    if (der_tlv(q,qe,&tag,&oid,&oidlen,0,0)!=0 || tag!=0x06) return -1;
    if (!bw_eq(oid,oidlen,OID_ED448,sizeof(OID_ED448))) return -1;
    if (der_tlv(p,end,&tag,&bs,&bsl,0,0)!=0 || tag!=0x03 || bsl<2 || bs[0]!=0)
        return -1;
    if (bsl-1 != 57) return -1;
    *pub=bs+1; *publen=57;
    return 0;
}
/* Faz 4.20: coklu PEM guven deposu + tam sertifika zinciri dogrulamasi. */
static int x509_verify_signed(const struct x509 *child, const struct x509 *issuer) {
    if (bw_eq(child->sig_oid, child->sig_oid_len, OID_SHA256_RSA, sizeof(OID_SHA256_RSA)) ||
        bw_eq(child->sig_oid, child->sig_oid_len, OID_SHA384_RSA, sizeof(OID_SHA384_RSA)) ||
        bw_eq(child->sig_oid, child->sig_oid_len, OID_SHA512_RSA, sizeof(OID_SHA512_RSA)))
        return rsa_verify_cert(child, issuer);
    if (bw_eq(child->sig_oid, child->sig_oid_len, OID_RSASSA_PSS, sizeof(OID_RSASSA_PSS))) {
        if (!child->has_pss_params) return -1;
        const u8 *mn=0; u32 mlen=0, exp=0;
        if (x509_pubkey(issuer, &mn, &mlen, &exp) != 0) return -1;
        return rsa_verify_pss_ex(child->pss_hash, child->pss_mgf_hash, child->pss_salt_len,
                                 child->tbs, child->tbs_len, child->sig, child->sig_len,
                                 mn, mlen, exp);
    }
    if (bw_eq(child->sig_oid, child->sig_oid_len, OID_ECDSA_SHA256, sizeof(OID_ECDSA_SHA256))) {
        const u8 *pub=0; u32 publen=0;
        if (x509_ec_pubkey(issuer, &pub, &publen) != 0) return -1;
        return ecdsa_p256_verify_sha256(child->tbs, child->tbs_len,
                                        child->sig, child->sig_len, pub, publen);
    }
    if (bw_eq(child->sig_oid, child->sig_oid_len, OID_ECDSA_SHA384, sizeof(OID_ECDSA_SHA384))) {
        const u8 *pub=0; u32 publen=0;
        if (x509_ec_pubkey(issuer, &pub, &publen) != 0) return -1;
        return ecdsa_verify_sha384_any(child->tbs, child->tbs_len,
                                       child->sig, child->sig_len, pub, publen);
    }
    if (bw_eq(child->sig_oid, child->sig_oid_len, OID_ECDSA_SHA512, sizeof(OID_ECDSA_SHA512))) {
        const u8 *pub=0; u32 publen=0;
        if (x509_ec_pubkey(issuer, &pub, &publen) != 0) return -1;
        return ecdsa_verify_sha512_any(child->tbs, child->tbs_len,
                                       child->sig, child->sig_len, pub, publen);
    }
    if (bw_eq(child->sig_oid, child->sig_oid_len, OID_ED25519, sizeof(OID_ED25519))) {
        const u8 *pub=0; u32 publen=0;
        if (x509_ed_pubkey(issuer, &pub, &publen) != 0) return -1;
        return ed25519_verify(child->tbs, child->tbs_len,
                              child->sig, child->sig_len, pub, publen);
    }
    if (bw_eq(child->sig_oid, child->sig_oid_len, OID_ED448, sizeof(OID_ED448))) {
        const u8 *pub=0; u32 publen=0;
        if (x509_ed448_pubkey(issuer, &pub, &publen) != 0) return -1;
        return ed448_verify(child->tbs, child->tbs_len,
                            child->sig, child->sig_len, pub, publen);
    }
    return -1;
}
#define X509_MAX_TRUST 8
#define X509_MAX_CHAIN 4
#define X509_MAX_DER 2048
static u8 g_trust_der[X509_MAX_TRUST][X509_MAX_DER];
static int x509_load_trust_file(const char *path, struct x509 *out, int max) {
    int fd=open(path,O_RDONLY);
    if (fd<0) return -1;
    static u8 raw[16384];
    long n=read(fd,raw,sizeof(raw)); close(fd);
    if (n<=0) return -1;
    if (max > X509_MAX_TRUST) max = X509_MAX_TRUST;
    int pos=0, count=0;
    while (count < max) {
        int len = pem_next_cert(raw, (int)n, &pos, g_trust_der[count], X509_MAX_DER);
        if (len <= 0) break;
        if (x509_parse(g_trust_der[count], (u32)len, &out[count]) != 0) return -1;
        if (bw_eq(out[count].issuer, out[count].issuer_len,
                  out[count].subject, out[count].subject_len)) {
            if (x509_verify_signed(&out[count], &out[count]) != 0) return -1;
        }
        count++;
    }
    return count > 0 ? count : -1;
}
static int x509_load_trust_path(const char *ca_path, struct x509 *out, int max) {
    int n = -1;
    if (ca_path) n = x509_load_trust_file(ca_path, out, max);
    if (n < 0) n = x509_load_trust_file("/etc/ssl/certs/ca.pem", out, max);
    if (n < 0) n = x509_load_trust_file("/boot/apps/ca.pem", out, max);
    return n;
}
/* Faz 4.31/4.32: CRL dosyasi/HTTP CDP yukle (PEM X509 CRL veya DER) ve dogrula. */
static u8 g_crl_der[4096];
static int x509_parse_crl_mem(const u8 *raw, long n, struct x509_crl *out, u8 *buf, u32 cap) {
    if (!raw || n <= 0) return -1;
    int len = -1;
    if (raw[0] == 0x30) {
        if ((u64)n > (u64)cap) return -1;
        for (long i = 0; i < n; i++) buf[i] = raw[i];
        len = (int)n;
    } else {
        int pos = 0;
        len = pem_next_crl(raw, (int)n, &pos, buf, cap);
    }
    if (len <= 0) return -1;
    return x509_parse_crl(buf, (u32)len, out);
}
static int x509_load_crl_file(const char *path, struct x509_crl *out) {
    int fd=open(path,O_RDONLY);
    if (fd<0) return -1;
    static u8 raw[16384];
    long n=read(fd,raw,sizeof(raw)); close(fd);
    if (n<=0) return -1;
    return x509_parse_crl_mem(raw, n, out, g_crl_der, sizeof(g_crl_der));
}
static u8 g_crl_delta_der[4096];
static u8 g_crl_sep_delta_der[4096];
static int x509_load_crl_file_buf(const char *path, struct x509_crl *out, u8 *buf, u32 cap) {
    int fd=open(path,O_RDONLY);
    if (fd<0) return -1;
    static u8 raw2[16384];
    long n=read(fd,raw2,sizeof(raw2)); close(fd);
    if (n<=0) return -1;
    return x509_parse_crl_mem(raw2, n, out, buf, cap);
}
static int x509_load_crl_pair_file(const char *path, struct x509_crl *base,
                                   struct x509_crl *delta, int *have_delta) {
    *have_delta = 0;
    int fd=open(path,O_RDONLY);
    if (fd<0) return -1;
    static u8 raw[16384];
    long n=read(fd,raw,sizeof(raw)); close(fd);
    if (n<=0) return -1;
    if (raw[0] == 0x30) {
        if ((u64)n > sizeof(g_crl_der)) return -1;
        for (long i=0;i<n;i++) g_crl_der[i]=raw[i];
        return x509_parse_crl(g_crl_der,(u32)n,base);
    }
    int pos=0;
    int len1=pem_next_crl(raw,(int)n,&pos,g_crl_der,sizeof(g_crl_der));
    if (len1<=0) return -1;
    if (x509_parse_crl(g_crl_der,(u32)len1,base)!=0) return -1;
    int len2=pem_next_crl(raw,(int)n,&pos,g_crl_delta_der,sizeof(g_crl_delta_der));
    if (len2>0) {
        if (x509_parse_crl(g_crl_delta_der,(u32)len2,delta)!=0) return -1;
        *have_delta = 1;
    }
    return 0;
}
static u8 g_cdp_crl_raw[8192];
static u8 g_cdp_crl_der[4096];
static int cdp_http_get(const char *uri, u8 *out, u32 cap, u32 *outlen) {
    if (!uri || strncmp(uri, "http://", 7) != 0) return -1;
    const char *p = uri + 7, *slash = 0;
    for (const char *q = p; *q; q++) if (*q == '/') { slash = q; break; }
    u32 hpl = slash ? (u32)(slash - p) : (u32)strlen(p);
    if (hpl == 0 || hpl >= 96) return -1;
    char hostport[96];
    for (u32 i = 0; i < hpl; i++) hostport[i] = p[i];
    hostport[hpl] = 0;
    const char *colon = 0;
    for (u32 i = 0; i < hpl; i++) if (hostport[i] == ':') colon = &hostport[i];
    u32 hl = colon ? (u32)(colon - hostport) : hpl;
    if (hl == 0 || hl >= 64) return -1;
    char host[64];
    for (u32 i = 0; i < hl; i++) host[i] = hostport[i];
    host[hl] = 0;
    u16 port = 80;
    if (colon) {
        const char *ps = colon + 1; u32 pv = 0;
        if (!*ps) return -1;
        for (; *ps; ps++) {
            if (*ps < '0' || *ps > '9') return -1;
            pv = pv * 10 + (u32)(*ps - '0');
            if (pv > 65535) return -1;
        }
        if (pv == 0) return -1;
        port = (u16)pv;
    }
    int fd = (int)socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in sa;
    for (u32 i = 0; i < sizeof(sa); i++) ((u8 *)&sa)[i] = 0;
    sa.sin_family = AF_INET; sa.sin_port = htons(port);
    u32 ip = inet_addr(host);
    if (ip == 0xffffffffu) { close(fd); return -1; }
    sa.sin_addr.s_addr = ip;
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) { close(fd); return -1; }
    char req[400];
    int rl = snprintf(req, sizeof(req),
                      "GET %s HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n",
                      slash ? slash : "/", host);
    if (rl <= 0 || (u32)rl >= sizeof(req)) { close(fd); return -1; }
    u32 sent = 0;
    while (sent < (u32)rl) {
        long w = send(fd, req + sent, (u32)rl - sent, 0);
        if (w <= 0) { close(fd); return -1; }
        sent += (u32)w;
    }
    u32 got = 0;
    while (got < cap) {
        struct pollfd pf; pf.fd = fd; pf.events = POLLIN; pf.revents = 0;
        long pr = u_poll(&pf, 1, 3000);
        if (pr <= 0) break;
        long r = recv(fd, out + got, cap - got, 0);
        if (r <= 0) break;
        got += (u32)r;
    }
    close(fd);
    if (got < 13) return -1;
    if (!(out[0]=='H'&&out[1]=='T'&&out[2]=='T'&&out[3]=='P'&&out[4]=='/'&&
          out[8]==' '&&out[9]=='2'&&out[10]=='0'&&out[11]=='0')) return -1;
    u32 hend = 0; int found = 0;
    for (u32 i = 0; i + 4 <= got; i++) {
        if (out[i]=='\r'&&out[i+1]=='\n'&&out[i+2]=='\r'&&out[i+3]=='\n') {
            hend = i + 4; found = 1; break;
        }
    }
    if (!found || hend >= got) return -1;
    u32 blen = got - hend;
    if (outlen) *outlen = blen;
    /* govdeyi bastan tasi */
    for (u32 i = 0; i < blen; i++) out[i] = out[hend + i];
    return 0;
}
static int x509_fetch_crl_cdp(const char *uri, struct x509_crl *out) {
    u32 rlen = 0;
    if (cdp_http_get(uri, g_cdp_crl_raw, sizeof(g_cdp_crl_raw), &rlen) != 0) return -1;
    return x509_parse_crl_mem(g_cdp_crl_raw, (long)rlen, out,
                              g_cdp_crl_der, sizeof(g_cdp_crl_der));
}
static int x509_crl_check(const struct x509_crl *crl, const struct x509 *leaf,
                          const struct x509 *path[], int plen) {
    if (!crl) return 0;
    i64 now=x509_now_epoch();
    if (now<=0) return -1;
    if (!crl->has_this || !crl->has_next) return -1;
    if (now < crl->this_update || now > crl->next_update) return -1;
    const struct x509 *issuer=0;
    for (int i=1;i<plen;i++)
        if (bw_eq(crl->issuer,crl->issuer_len,path[i]->subject,path[i]->subject_len)) {
            issuer=path[i]; break;
        }
    if (!issuer) return -1;
    struct x509 tmp;
    for (u32 i=0;i<sizeof(tmp);i++) ((u8*)&tmp)[i]=0;
    tmp.tbs=crl->tbs; tmp.tbs_len=crl->tbs_len;
    tmp.sig=crl->sig; tmp.sig_len=crl->sig_len;
    tmp.sig_oid=crl->sig_oid; tmp.sig_oid_len=crl->sig_oid_len;
    if (x509_verify_signed(&tmp,issuer)!=0) return -1;
    if (!leaf->serial_len) return -1;
    if (crl->has_revoked) {
        const u8 *p=crl->revoked, *end=p+crl->revoked_len;
        while (p<end) {
            const u8 *ent, *raw; u32 entl, rawl; u8 tag;
            if (der_tlv(p,end,&tag,&ent,&entl,&raw,&rawl)!=0 || tag!=0x30) return -1;
            p += rawl;
            const u8 *q=ent, *qe=ent+entl, *sv; u32 svl; u8 st;
            if (der_tlv(q,qe,&st,&sv,&svl,0,0)!=0 || st!=0x02) return -1;
            while (svl>1 && *sv==0) { sv++; svl--; }
            if (svl==leaf->serial_len && bw_eq(sv,svl,leaf->serial,leaf->serial_len))
                return -1;
        }
    }
    return 0;
}
/* Faz 4.26: nameConstraints (IP ve DNS) alt agac dogrulamasi. */
static int x509_ci_eq_n(const u8 *a, const u8 *b, u32 n) {
    for (u32 i = 0; i < n; i++) {
        u8 x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = (u8)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (u8)(y + 32);
        if (x != y) return 0;
    }
    return 1;
}
static int x509_nc_dns_match(const u8 *host, u32 hlen, const u8 *cons, u32 clen) {
    if (!host || !cons || !clen) return 0;
    int leading_dot = (cons[0] == '.');
    if (leading_dot) {
        if (hlen <= clen) return 0;
        return x509_ci_eq_n(host + hlen - clen, cons, clen);
    }
    if (hlen == clen) return x509_ci_eq_n(host, cons, clen);
    if (hlen > clen && host[hlen - clen - 1] == '.')
        return x509_ci_eq_n(host + hlen - clen, cons, clen);
    return 0;
}
static int x509_nc_check_name(const u8 *nc, u32 nclen, u8 ntag,
                              const u8 *name, u32 namelen) {
    const u8 *p = nc, *end = nc + nclen, *outer; u32 outerlen; u8 tag;
    if (!nc || der_tlv(p, end, &tag, &outer, &outerlen, 0, 0) != 0 || tag != 0x30)
        return -1;
    p = outer; end = outer + outerlen;
    int permitted_present = 0, permitted_match = 0;
    while (p < end) {
        const u8 *subtrees, *sraw; u32 slen, srawlen;
        if (der_tlv(p, end, &tag, &subtrees, &slen, &sraw, &srawlen) != 0) return -1;
        p += srawlen;
        if (tag != 0xA0 && tag != 0xA1) continue;
        int is_permitted = (tag == 0xA0);
        /* [0]/[1] IMPLICIT GeneralSubtrees: icerik dogrudan GeneralSubtree SEQUENCE'leri. */
        const u8 *q = subtrees, *qe = subtrees + slen; u8 gt;
        while (q < qe) {
            const u8 *st, *straw; u32 stlen, strawlen;
            if (der_tlv(q, qe, &gt, &st, &stlen, &straw, &strawlen) != 0 || gt != 0x30)
                return -1;
            q += strawlen;
            const u8 *gn, *gnraw; u32 gnlen, gnrawlen; u8 gnt;
            if (der_tlv(st, st + stlen, &gnt, &gn, &gnlen, &gnraw, &gnrawlen) != 0)
                return -1;
            if (gnt != ntag) continue;
            int m = 0;
            if (ntag == 0x87 && namelen == 4) {
                if (gnlen != 8) return -1;
                m = 1;
                for (int i = 0; i < 4; i++)
                    if ((name[i] & gn[4 + i]) != (gn[i] & gn[4 + i])) { m = 0; break; }
            } else if (ntag == 0x82) {
                m = x509_nc_dns_match(name, namelen, gn, gnlen);
            } else {
                continue;
            }
            if (is_permitted) {
                permitted_present = 1;
                if (m) permitted_match = 1;
            } else if (m) {
                return 0;
            }
        }
    }
    if (permitted_present && !permitted_match) return 0;
    return 1;
}
/* Faz 4.33: OCSP stapling (BasicOCSPResponse) doğrulaması. */
static int x509_spki_key_hash(const struct x509 *c, u8 out[32]) {
    const u8 *p=c->spki, *end=p+c->spki_len, *v, *bs; u32 vl, bsl; u8 tag;
    if (der_tlv(p,end,&tag,&v,&vl,0,0)!=0 || tag!=0x30) return -1;
    p=v; end=v+vl;
    if (der_tlv(p,end,&tag,&v,&vl,0,0)!=0 || tag!=0x30) return -1;
    p=v+vl;
    if (der_tlv(p,end,&tag,&bs,&bsl,0,0)!=0 || tag!=0x03 || bsl<2 || bs[0]!=0) return -1;
    sha256_buf(bs+1,bsl-1,out);
    return 0;
}
static int x509_ocsp_check(const u8 *der, u32 derlen, const struct x509 *leaf,
                           const struct x509 *path[], int plen) {
    if (!der || derlen < 32 || plen < 2) return -1;
    const u8 *outer, *v, *raw; u32 olen, vl, rawl; u8 tag;
    if (der_tlv(der,der+derlen,&tag,&outer,&olen,0,0)!=0 || tag!=0x30) return -1;
    const u8 *p=outer, *end=outer+olen;
    if (der_tlv(p,end,&tag,&v,&vl,&raw,&rawl)!=0 || tag!=0x0A || vl!=1 || v[0]!=0)
        return -1;
    p += rawl;
    if (der_tlv(p,end,&tag,&v,&vl,&raw,&rawl)!=0 || tag!=0xA0) return -1;
    p += rawl;
    const u8 *rb=v, *rbe=v+vl, *rv, *rraw; u32 rvl, rrawl; u8 rt;
    if (der_tlv(rb,rbe,&rt,&rv,&rvl,&rraw,&rrawl)!=0 || rt!=0x30) return -1;
    const u8 *q=rv, *qe=rv+rvl;
    if (der_tlv(q,qe,&rt,&v,&vl,&raw,&rawl)!=0 || rt!=0x06 ||
        !bw_eq(v,vl,OID_OCSP_BASIC,sizeof(OID_OCSP_BASIC))) return -1;
    q += rawl;
    if (der_tlv(q,qe,&rt,&v,&vl,&raw,&rawl)!=0 || rt!=0x04) return -1;
    const u8 *bo=v, *boe=v+vl, *bc, *tbs, *tbsraw; u32 bcl, tbsl, tbsrawl;
    if (der_tlv(bo,boe,&rt,&bc,&bcl,&raw,&rawl)!=0 || rt!=0x30) return -1;
    const u8 *bq=bc, *bqe=bc+bcl;
    if (der_tlv(bq,bqe,&rt,&tbs,&tbsl,&tbsraw,&tbsrawl)!=0 || rt!=0x30) return -1;
    const u8 *bp=tbsraw+tbsrawl, *alg, *sigbits, *sigraw; u32 algl, sblen, sigrawl;
    if (der_tlv(bp,bqe,&rt,&alg,&algl,&sigraw,&sigrawl)!=0 || rt!=0x30) return -1;
    bp += sigrawl;
    if (der_tlv(bp,bqe,&rt,&sigbits,&sblen,&raw,&rawl)!=0 || rt!=0x03 ||
        sblen<2 || sigbits[0]!=0) return -1;
    const u8 *aq=alg, *aqe=alg+algl, *sigoid; u32 sigoidl;
    if (der_tlv(aq,aqe,&rt,&sigoid,&sigoidl,0,0)!=0 || rt!=0x06) return -1;
    /* Yalnız issuer tarafından doğrudan imzalanmış yanıt (gömülü responder yok). */
    struct x509 tmp;
    for (u32 i=0;i<sizeof(tmp);i++) ((u8*)&tmp)[i]=0;
    tmp.tbs=tbsraw; tmp.tbs_len=tbsrawl;
    tmp.sig=sigbits+1; tmp.sig_len=sblen-1;
    tmp.sig_oid=sigoid; tmp.sig_oid_len=sigoidl;
    const struct x509 *issuer=path[1];
    if (x509_verify_signed(&tmp,issuer)!=0) return -1;
    /* ResponseData */
    const u8 *t=tbs, *te=tbs+tbsl;
    if (der_tlv(t,te,&rt,&v,&vl,&raw,&rawl)!=0) return -1;
    t += rawl;
    if (rt==0xA0) {
        if (der_tlv(t,te,&rt,&v,&vl,&raw,&rawl)!=0) return -1;
        t += rawl;
    }
    if (rt!=0xA1) return -1; /* byName; byKey desteklenmiyor */
    if (!bw_eq(v,vl,issuer->subject,issuer->subject_len)) return -1;
    if (der_tlv(t,te,&rt,&v,&vl,&raw,&rawl)!=0 || rt!=0x18) return -1;
    i64 produced=x509_parse_time(v,vl);
    if (produced<0) return -1;
    (void)produced;
    t += rawl;
    if (der_tlv(t,te,&rt,&v,&vl,&raw,&rawl)!=0 || rt!=0x30) return -1;
    const u8 *resp=v, *respe=v+vl;
    u8 iname[32], ikey[32];
    sha256_buf(issuer->subject,issuer->subject_len,iname);
    if (x509_spki_key_hash(issuer,ikey)!=0) return -1;
    int found=0;
    while (resp<respe) {
        const u8 *sr, *srraw; u32 srl, srrawl; u8 st;
        if (der_tlv(resp,respe,&st,&sr,&srl,&srraw,&srrawl)!=0 || st!=0x30) return -1;
        resp += srrawl;
        const u8 *sq=sr, *sqe=sr+srl, *cid, *cidraw; u32 cidl, cidrawl; u8 ct;
        if (der_tlv(sq,sqe,&ct,&cid,&cidl,&cidraw,&cidrawl)!=0 || ct!=0x30) return -1;
        sq += cidrawl;
        const u8 *cq=cid, *cqe=cid+cidl, *cv, *craw; u32 cvl, crawl; u8 ct2;
        if (der_tlv(cq,cqe,&ct2,&cv,&cvl,&craw,&crawl)!=0 || ct2!=0x30) return -1;
        const u8 *hq=cv, *hqe=cv+cvl, *hoid; u32 hoidl;
        if (der_tlv(hq,hqe,&ct2,&hoid,&hoidl,0,0)!=0 || ct2!=0x06 ||
            !bw_eq(hoid,hoidl,OID_HASH_SHA256,sizeof(OID_HASH_SHA256))) return -1;
        cq += crawl;
        if (der_tlv(cq,cqe,&ct2,&cv,&cvl,&craw,&crawl)!=0 || ct2!=0x04 || cvl!=32 ||
            !bw_eq(cv,32,iname,32)) return -1;
        cq += crawl;
        if (der_tlv(cq,cqe,&ct2,&cv,&cvl,&craw,&crawl)!=0 || ct2!=0x04 || cvl!=32 ||
            !bw_eq(cv,32,ikey,32)) return -1;
        cq += crawl;
        if (der_tlv(cq,cqe,&ct2,&cv,&cvl,&craw,&crawl)!=0 || ct2!=0x02) return -1;
        const u8 *sv=cv; u32 svl=cvl;
        while (svl>1 && *sv==0) { sv++; svl--; }
        int match = leaf->serial_len && svl==leaf->serial_len &&
                    bw_eq(sv,svl,leaf->serial,leaf->serial_len);
        if (der_tlv(sq,sqe,&ct,&cv,&cvl,&craw,&crawl)!=0) return -1;
        if (!(ct==0x80 || ct==0x81 || ct==0x82)) return -1;
        int is_good = (ct==0x80);
        sq += crawl;
        if (der_tlv(sq,sqe,&ct,&cv,&cvl,&craw,&crawl)!=0 || ct!=0x18) return -1;
        i64 thisU=x509_parse_time(cv,cvl);
        if (thisU<0) return -1;
        sq += crawl;
        i64 nextU=-1;
        if (sq<sqe) {
            const u8 *nv, *nraw; u32 nvl, nrawl; u8 nt;
            if (der_tlv(sq,sqe,&nt,&nv,&nvl,&nraw,&nrawl)!=0) return -1;
            if (nt==0xA0) {
                const u8 *gv, *graw; u32 gvl, grawl; u8 gt;
                if (der_tlv(nv,nv+nvl,&gt,&gv,&gvl,&graw,&grawl)!=0 || gt!=0x18)
                    return -1;
                nextU=x509_parse_time(gv,gvl);
                if (nextU<0) return -1;
            }
        }
        if (match) {
            if (!is_good) return -1;
            i64 now=x509_now_epoch();
            if (now<=0 || nextU<0 || now < thisU || now > nextU) return -1;
            found=1;
        }
    }
    return found ? 0 : -1;
}
static int x509_verify_chain(const struct x509 *leaf, const struct x509 *inter, int ninter,
                             const struct x509 *trust, int ntrust,
                             const struct x509_crl *crl, const struct x509_crl *delta_crl,
                             const u8 *ocsp, u32 ocsp_len) {
    const struct x509 *path[X509_MAX_TRUST + X509_MAX_CHAIN];
    int plen = 0;
    const struct x509 *cur = leaf;
    int used[X509_MAX_CHAIN];
    for (int i = 0; i < X509_MAX_CHAIN; i++) used[i] = 0;
    path[plen++] = leaf;
    int anchored = 0;
    for (int step = 0; step < 6 && !anchored; step++) {
        for (int t = 0; t < ntrust; t++) {
            if (x509_verify_signed(cur, &trust[t]) == 0) {
                path[plen++] = &trust[t]; anchored = 1; break;
            }
        }
        if (anchored) break;
        int next = -1;
        for (int i = 0; i < ninter && i < X509_MAX_CHAIN; i++) {
            if (used[i]) continue;
            if (x509_verify_signed(cur, &inter[i]) == 0) { next = i; break; }
        }
        if (next < 0) return -1;
        used[next] = 1;
        cur = &inter[next];
        path[plen++] = cur;
    }
    if (!anchored) return -1;
    i64 now = x509_now_epoch();
    if (now <= 0) return -1;
    for (int i = 0; i < plen; i++) {
        const struct x509 *c = path[i];
        if (!c->has_validity || now < c->not_before || now > c->not_after) return -1;
    }
    /* Yaprak CA olmamali; keyUsage varsa dijital imza/sifreleme icermeli. */
    if (leaf->has_bc && leaf->is_ca) return -1;
    if (leaf->has_ku && !(leaf->ku_bits & 0x0003u)) return -1;
    /* Faz 4.26: EKU varsa TLS sunucu dogrulamasi (serverAuth/anyEKU) icermeli. */
    if (leaf->has_eku && !leaf->has_server_auth) return -1;
    /* Ust sertifikalar: CA:TRUE, keyCertSign (varsa), pathLen siniri. */
    for (int i = 1; i < plen; i++) {
        const struct x509 *c = path[i];
        if (!c->has_bc || !c->is_ca) return -1;
        if (c->has_ku && !(c->ku_bits & 0x0020u)) return -1;
        if (c->has_pathlen && (u32)(i - 1) > c->path_len) return -1;
    }
    /* Faz 4.26: CA nameConstraints -> altindaki sertifikalarin SAN adlari. */
    for (int i = 1; i < plen; i++) {
        const struct x509 *ca = path[i];
        if (!ca->has_nc) continue;
        for (int j = 0; j < i; j++) {
            const struct x509 *sub = path[j];
            if (!sub->has_san) continue;
            const u8 *p = sub->san, *end = p + sub->san_len;
            while (p < end) {
                const u8 *gn, *raw; u32 gnl, rawlen; u8 gt;
                if (der_tlv(p, end, &gt, &gn, &gnl, &raw, &rawlen) != 0) return -1;
                p += rawlen;
                if (gt != 0x87 && gt != 0x82) continue;
                if (x509_nc_check_name(ca->nc, ca->nc_len, gt, gn, gnl) != 1) return -1;
            }
        }
    }
    const struct x509_crl *effective_crl = crl;
    const struct x509_crl *effective_delta = delta_crl;
    struct x509_crl cdp_crl;
    if (!effective_crl && !effective_delta && leaf->has_cdp) {
        if (x509_fetch_crl_cdp(leaf->cdp_uri, &cdp_crl) != 0) return -1;
        effective_crl = &cdp_crl;
    }
    if (effective_delta && !effective_crl) return -1;
    if (effective_delta) {
        if (!effective_delta->has_delta || !effective_crl->has_crl_number) return -1;
        if (effective_delta->delta_base_len != effective_crl->crl_number_len ||
            !bw_eq(effective_delta->delta_base, effective_delta->delta_base_len,
                   effective_crl->crl_number, effective_crl->crl_number_len)) return -1;
    }
    if (effective_crl && x509_crl_check(effective_crl, leaf, path, plen) != 0) return -1;
    if (effective_delta && x509_crl_check(effective_delta, leaf, path, plen) != 0) return -1;
    if (ocsp && ocsp_len && x509_ocsp_check(ocsp, ocsp_len, leaf, path, plen) != 0) return -1;
    return 0;
}

/* ---- TLS 1.2 RSA/AES128-GCM-SHA256 ---- */
struct tls_conn {
    int fd;
    u8 ckey[32], skey[32], civ[12], siv[12];
    u8 civ13[12], siv13[12];
    u8 c_sec[48], s_sec[48]; /* TLS1.3 uygulama trafik sirretleri (KeyUpdate) */
    u8 res_base[48], fin_hash[48]; /* resumption master secret tabani + fin transcript hash */
    u64 cseq, sseq;
    int enc;
    int is13;
    int cipher; /* 0=AES128-GCM-SHA256, 1=CHACHA20-POLY1305-SHA256, 2=AES256-GCM-SHA384 */
};
static int http_read_file(const char *path, u8 *buf, u32 cap) {
    int fd=open(path,O_RDONLY);
    if (fd<0) return -1;
    struct stat st; if (fstat(fd,&st)!=0 || st.st_size<=0 || st.st_size>(u64)cap) { close(fd); return -1; }
    u32 got=0; while (got<(u32)st.st_size) { long r=read(fd,buf+got,(u32)st.st_size-got); if (r<=0) break; got+=(u32)r; }
    close(fd); return got==(u32)st.st_size ? (int)got : -1;
}
/* Faz 4.19: --max-time icin poll tabanli son tarih; fd nonblocking okunur. */
static u64 g_https_deadline_ms;
static int g_https_timed_out;
static u64 https_now_ms(void) {
    struct timespec ts;
    if (u_clock_gettime(0, &ts) != 0) return 0;
    return (u64)ts.tv_sec * 1000ULL + (u64)ts.tv_nsec / 1000000ULL;
}
static int https_wait_fd(int fd, int wr) {
    struct pollfd p;
    p.fd = fd; p.events = (short)(wr ? POLLOUT : POLLIN); p.revents = 0;
    for (;;) {
        long to = -1;
        if (g_https_deadline_ms) {
            u64 now = https_now_ms();
            if (now >= g_https_deadline_ms) { g_https_timed_out = 1; return -1; }
            to = (long)(g_https_deadline_ms - now);
        }
        long r = u_poll(&p, 1, to);
        if (r > 0) return 0;
        if (r < 0) return -1;
        /* deadline yoksa kernel poll ~5sn ust siniri nedeniyle dongu surer */
    }
}
static int tls_send_all(int fd, const u8 *p, u32 n) {
    u32 done=0;
    while (done<n) {
        if (https_wait_fd(fd, 1) != 0) return -1;
        long r=send(fd,p+done,n-done,0);
        if (r == -11) continue;
        if (r<=0) return -1;
        done+=(u32)r;
    }
    return 0;
}
static int tls_recv_all(int fd, u8 *p, u32 n) {
    u32 done=0;
    while (done<n) {
        if (https_wait_fd(fd, 0) != 0) return -1;
        long r=recv(fd,p+done,n-done,0);
        if (r == -11) continue;
        if (r<=0) return -1;
        done+=(u32)r;
    }
    return 0;
}
static int tls_record_send(int fd, u8 type, const u8 *body, u32 len) {
    u8 hdr[5]; hdr[0]=type; hdr[1]=3; hdr[2]=3; hdr[3]=(u8)(len>>8); hdr[4]=(u8)len;
    if (tls_send_all(fd,hdr,5)!=0) return -1;
    return tls_send_all(fd,body,len);
}
static int tls_record_recv(int fd, u8 *type, u8 *buf, u32 cap) {
    u8 hdr[5]; if (tls_recv_all(fd,hdr,5)!=0) return -1;
    if (hdr[0]<20||hdr[0]>23||hdr[1]!=3) return -1;
    u32 len=((u32)hdr[3]<<8)|hdr[4];
    if (len>cap) return -1;
    if (tls_recv_all(fd,buf,len)!=0) return -1;
    *type=hdr[0]; return (int)len;
}
static int read_u24(const u8 *p) { return ((int)p[0]<<16)|((int)p[1]<<8)|p[2]; }
static void put_u24(u8 *p, u32 v) { p[0]=(u8)(v>>16); p[1]=(u8)(v>>8); p[2]=(u8)v; }
static int tls_parse_url(const char *url, char *host, u32 hcap, u16 *port, char *path, u32 pcap) {
    if (!url || strncmp(url,"https://",8)!=0) return -1;
    const char *p=url+8, *h=p;
    while (*p && *p!=':' && *p!='/' && (u32)(p-h)<hcap-1) p++;
    u32 hl=(u32)(p-h); if (!hl) return -1;
    for (u32 i=0;i<hl;i++) host[i]=h[i]; host[hl]=0;
    u32 po=443;
    if (*p==':') { p++; po=0; while (*p>='0'&&*p<='9') { po=po*10+(u32)(*p-'0'); p++; } }
    *port=(u16)po;
    if (*p==0) { path[0]='/'; path[1]=0; }
    else if (*p=='/') { u32 i=0; while (*p && i<pcap-1) path[i++]=*p++; path[i]=0; }
    else return -1;
    return 0;
}
/* ---- TLS 1.3 (X25519 + AES-128-GCM-SHA256 + RSA-PSS) ---- */
static int g_tls_h2_offer, g_tls_h2_alpn;
/* Faz 4.39: TLS1.3 PSK resumption ticket durumu */
static u8 g_tls_ticket[2048]; u32 g_tls_ticket_len;
static u8 g_tls_ticket_nonce[255]; u32 g_tls_ticket_nonce_len;
u32 g_tls_ticket_lifetime, g_tls_ticket_age_add; u64 g_tls_ticket_rx_ms;
u8 g_tls_resumption_secret[48]; int g_tls_ticket_cipher, g_tls_ticket_valid;
static void tls13_hash(int is384, const u8 *p, u32 n, u8 *out) {
    if (is384) sha384_buf(p, n, out); else sha256_buf(p, n, out);
}
static void tls13_hmac(int is384, const u8 *key, u32 klen, const u8 *p1, u32 l1,
                       const u8 *p2, u32 l2, const u8 *p3, u32 l3, u8 *out) {
    if (is384) hmac_sha384(key, klen, p1, l1, p2, l2, p3, l3, out);
    else hmac_sha256(key, klen, p1, l1, p2, l2, p3, l3, out);
}
static void hkdf_extract(int is384, const u8 *salt, u32 slen, const u8 *ikm, u32 ilen, u8 *out) {
    tls13_hmac(is384, salt, slen, ikm, ilen, 0, 0, 0, 0, out);
}
static void hkdf_expand_label(int is384, const u8 *secret, const char *label,
                              const u8 *ctx, u32 ctxlen, u8 *out, u32 olen) {
    u8 info[160]; u32 il = 0;
    info[il++] = (u8)(olen >> 8); info[il++] = (u8)olen;
    u32 ll = 0; while (label[ll]) ll++;
    info[il++] = (u8)(6 + ll);
    const char *pre = "tls13 ";
    for (int i = 0; i < 6; i++) info[il++] = (u8)pre[i];
    for (u32 i = 0; i < ll; i++) info[il++] = (u8)label[i];
    info[il++] = (u8)ctxlen;
    for (u32 i = 0; i < ctxlen && i < 66; i++) info[il++] = ctx[i];
    int hash_len = is384 ? 48 : 32;
    u8 t[48];
    u32 done = 0; u8 ctr = 1;
    while (done < olen) {
        tls13_hmac(is384, secret, (u32)hash_len, (ctr > 1) ? t : 0, (ctr > 1) ? (u32)hash_len : 0,
                   info, il, &ctr, 1, t);
        u32 n = olen - done; if (n > (u32)hash_len) n = (u32)hash_len;
        for (u32 i = 0; i < n; i++) out[done + i] = t[i];
        done += n; ctr++;
    }
}
static void tls13_derive_secret(int is384, const u8 *secret, const char *label,
                                const u8 *th, u8 *out) {
    int hash_len = is384 ? 48 : 32;
    hkdf_expand_label(is384, secret, label, th, (u32)hash_len, out, (u32)hash_len);
}
static int tls13_record_send(int fd, const u8 key[32], const u8 iv[12],
                             u64 seq, int cipher, u8 inner, const u8 *data, u32 len) {
    if (len > 16384) return -1;
    static u8 pt[16384 + 1], rec[16416];
    for (u32 i = 0; i < len; i++) pt[i] = data[i];
    pt[len] = inner;
    u8 nonce[12]; for (int i = 0; i < 12; i++) nonce[i] = iv[i];
    for (int i = 0; i < 8; i++) nonce[4 + i] ^= (u8)(seq >> (56 - i * 8));
    u32 clen = len + 1 + 16;
    u8 aad[5] = { 23, 3, 3, (u8)(clen >> 8), (u8)clen };
    u8 tag[16];
    rec[0] = 23; rec[1] = 3; rec[2] = 3; rec[3] = (u8)(clen >> 8); rec[4] = (u8)clen;
    if (cipher == 1)
        chacha20_poly1305_encrypt(key, nonce, aad, 5, pt, len + 1, rec + 5, tag);
    else if (cipher == 2)
        gcm_crypt_n(key, 32, nonce, aad, 5, pt, len + 1, rec + 5, tag, 0);
    else
        gcm_crypt(key, nonce, aad, 5, pt, len + 1, rec + 5, tag, 0);
    for (int i = 0; i < 16; i++) rec[5 + len + 1 + i] = tag[i];
    return tls_send_all(fd, rec, 5 + clen);
}
static int tls13_record_recv(int fd, const u8 key[32], const u8 iv[12],
                             u64 seq, int cipher, u8 *inner, u8 *out, u32 cap, u32 *outlen) {
    u8 hdr[5];
    static u8 skipbuf[1024];
    for (;;) {
        if (tls_recv_all(fd, hdr, 5) != 0) return -1;
        if (hdr[1] != 3) return -1;
        u32 l0 = ((u32)hdr[3] << 8) | hdr[4];
        if (hdr[0] == 20) { /* TLS1.3 uyumluluk CCS kaydi */
            if (l0 > sizeof(skipbuf)) return -1;
            if (tls_recv_all(fd, skipbuf, l0) != 0) return -1;
            continue;
        }
        if (hdr[0] != 23) return -1;
        break;
    }
    u32 rlen = ((u32)hdr[3] << 8) | hdr[4];
    if (rlen < 17 || rlen > 16384 + 256) return -1;
    static u8 rec[16416], plain[16416];
    if (tls_recv_all(fd, rec, rlen) != 0) return -1;
    u32 ctlen = rlen - 16;
    u8 nonce[12]; for (int i = 0; i < 12; i++) nonce[i] = iv[i];
    for (int i = 0; i < 8; i++) nonce[4 + i] ^= (u8)(seq >> (56 - i * 8));
    u8 aad[5] = { 23, 3, 3, hdr[3], hdr[4] };
    if (cipher == 1) {
        if (chacha20_poly1305_decrypt(key, nonce, aad, 5, rec, ctlen, rec + ctlen, plain) != 0)
            return -1;
    } else if (cipher == 2) {
        if (gcm_decrypt_n(key, 32, nonce, aad, 5, rec, ctlen, rec + ctlen, plain) != 0)
            return -1;
    } else if (gcm_decrypt(key, nonce, aad, 5, rec, ctlen, rec + ctlen, plain) != 0)
        return -1;
    int end = (int)ctlen;
    while (end > 0 && plain[end - 1] == 0) end--;
    if (end <= 0) return -1;
    *inner = plain[end - 1];
    u32 n = (u32)(end - 1); if (n > cap) n = cap;
    for (u32 i = 0; i < n; i++) out[i] = plain[i];
    *outlen = n;
    return 0;
}
static int tls13_parse_sh(const u8 *body, u32 len, u8 srv_pub[32], u32 *out_ext, u32 *out_cs,
                          int *out_psk) {
    if (len < 38) return -1;
    u32 pos = 2 + 32;
    u8 sid = body[pos++]; pos += sid;
    if (pos + 3 > len) return -1;
    u32 cs = ((u32)body[pos] << 8) | body[pos + 1]; pos += 2;
    if (out_cs) *out_cs = cs;
    pos++; /* compression */
    u32 el = 0;
    if (pos + 2 <= len) {
        el = ((u32)body[pos] << 8) | body[pos + 1]; pos += 2;
        if (pos + el > len) return -1;
    }
    u32 end = pos + el;
    int got_ver = 0, got_share = 0;
    while (pos + 4 <= end) {
        u32 et = ((u32)body[pos] << 8) | body[pos + 1];
        u32 l = ((u32)body[pos + 2] << 8) | body[pos + 3];
        pos += 4;
        if (pos + l > end) return -1;
        const u8 *d = body + pos;
        if (et == 0x002b && l == 2) { if ((d[0] == 3) && (d[1] == 4)) got_ver = 1; }
        else if (et == 0x0029 && l == 2) { if (d[0] == 0 && d[1] == 0 && out_psk) *out_psk = 1; }
        else if (et == 0x0033 && l >= 36) {
            u32 grp = ((u32)d[0] << 8) | d[1];
            u32 kl = ((u32)d[2] << 8) | d[3];
            if (grp == 0x001d && kl == 32 && l >= 36) {
                for (int i = 0; i < 32; i++) srv_pub[i] = d[4 + i];
                got_share = 1;
            }
        }
        pos += l;
    }
    if (!got_ver) return -100; /* TLS 1.2 secildi; legacy yola don */
    if (cs != 0x1301 && cs != 0x1302 && cs != 0x1303) return -2;
    if (!got_share) return -3;
    *out_ext = el;
    return 0;
}
static int tls13_connect(int fd, const char *host, const char *ca_path, const char *crl_path,
                         const char *crl_delta_path) {
    static u8 tr[8192]; u32 trlen = 0;
    struct x509 trust[X509_MAX_TRUST];
    int ntrust = x509_load_trust_path(ca_path, trust, X509_MAX_TRUST);
    if (ntrust < 0) return -1;
    struct x509_crl crl, crl_delta;
    int have_crl = 0, have_delta = 0;
    if (crl_path) {
        int hd = 0;
        if (x509_load_crl_pair_file(crl_path, &crl, &crl_delta, &hd) != 0) return -14;
        have_crl = 1; have_delta = hd;
    }
    if (crl_delta_path) {
        if (have_delta) return -14;
        if (x509_load_crl_file_buf(crl_delta_path, &crl_delta,
                                   g_crl_sep_delta_der, sizeof(g_crl_sep_delta_der)) != 0)
            return -14;
        have_delta = 1;
    }
    static u8 chain_der[X509_MAX_CHAIN][X509_MAX_DER];
    struct x509 chain[X509_MAX_CHAIN];
    struct x509 srv;
    u8 client_random[32]; if (u_getrandom(client_random, 32) < 0) return -1;
    u8 priv[32], cli_pub[32], base[32];
    if (u_getrandom(priv, 32) < 0) return -1;
    for (int i = 0; i < 32; i++) base[i] = 0; base[0] = 9;
    x25519_scalarmult(cli_pub, priv, base);
    int use_psk = 0, psk_is384 = 0; u32 psk_hl = 32;
    u32 binder_body_pos = 0; int have_binder_pos = 0;
    u32 id_list_len = 0, bind_list_len = 0, psk_ext_len = 0, psk_data_off = 0, psk_cut_ch = 0;
    if (g_tls_ticket_valid && g_tls_ticket_len) {
        u64 now_ms = https_now_ms();
        u64 age_ms = now_ms >= g_tls_ticket_rx_ms ? now_ms - g_tls_ticket_rx_ms : 0;
        if (g_tls_ticket_lifetime == 0 ||
            age_ms < (u64)g_tls_ticket_lifetime * 1000ULL) {
            use_psk = 1;
            psk_is384 = (g_tls_ticket_cipher == 2);
            psk_hl = psk_is384 ? 48 : 32;
        }
    }
    u8 ch[1024]; u32 cl = 0;
    ch[cl++] = 3; ch[cl++] = 3;
    for (int i = 0; i < 32; i++) ch[cl++] = client_random[i];
    ch[cl++] = 0; /* legacy_session_id */
    if (use_psk) {
        /* PSK teklifi: yalniz ticket'in cipher suite'i (binder hash uyumu) */
        ch[cl++] = 0; ch[cl++] = 2;
        if (g_tls_ticket_cipher == 2) { ch[cl++] = 0x13; ch[cl++] = 0x02; }
        else if (g_tls_ticket_cipher == 1) { ch[cl++] = 0x13; ch[cl++] = 0x03; }
        else { ch[cl++] = 0x13; ch[cl++] = 0x01; }
    } else {
        ch[cl++] = 0; ch[cl++] = 22;
        ch[cl++] = 0x13; ch[cl++] = 0x01; /* TLS_AES_128_GCM_SHA256 */
        ch[cl++] = 0x13; ch[cl++] = 0x02; /* TLS_AES_256_GCM_SHA384 */
        ch[cl++] = 0x13; ch[cl++] = 0x03; /* TLS_CHACHA20_POLY1305_SHA256 */
        ch[cl++] = 0x00; ch[cl++] = 0x9c; /* TLS1.2 RSA AES128-GCM-SHA256 */
        ch[cl++] = 0xC0; ch[cl++] = 0x2F; /* TLS1.2 ECDHE-RSA AES128-GCM-SHA256 */
        ch[cl++] = 0x00; ch[cl++] = 0x9D; /* TLS1.2 RSA AES256-GCM-SHA384 */
        ch[cl++] = 0xC0; ch[cl++] = 0x30; /* TLS1.2 ECDHE-RSA AES256-GCM-SHA384 */
        ch[cl++] = 0xCC; ch[cl++] = 0xA8; /* TLS1.2 ECDHE-RSA CHACHA20-POLY1305-SHA256 */
        ch[cl++] = 0xC0; ch[cl++] = 0x2B; /* TLS1.2 ECDHE-ECDSA AES128-GCM-SHA256 */
        ch[cl++] = 0xC0; ch[cl++] = 0x2C; /* TLS1.2 ECDHE-ECDSA AES256-GCM-SHA384 */
        ch[cl++] = 0xCC; ch[cl++] = 0xA9; /* TLS1.2 ECDHE-ECDSA CHACHA20-POLY1305-SHA256 */
    }
    ch[cl++] = 1; ch[cl++] = 0;
    {
        u8 ext[768]; u32 el = 0;
        u32 hl = (u32)strlen(host);
        if (hl > 63) return -1;
        ext[el++] = 0; ext[el++] = 0;
        u32 snl = 5 + hl;
        ext[el++] = (u8)(snl >> 8); ext[el++] = (u8)snl;
        u32 listl = 3 + hl;
        ext[el++] = (u8)(listl >> 8); ext[el++] = (u8)listl;
        ext[el++] = 0; ext[el++] = (u8)(hl >> 8); ext[el++] = (u8)hl;
        for (u32 i = 0; i < hl; i++) ext[el++] = (u8)host[i];
        ext[el++] = 0; ext[el++] = 0x10;
        if (g_tls_h2_offer) {
            ext[el++] = 0; ext[el++] = 14;
            ext[el++] = 0; ext[el++] = 12;
            ext[el++] = 2; ext[el++] = 'h'; ext[el++] = '2';
        } else {
            ext[el++] = 0; ext[el++] = 11;
            ext[el++] = 0; ext[el++] = 9;
        }
        ext[el++] = 8; for (int i = 0; i < 8; i++) ext[el++] = (u8)"http/1.1"[i];
        ext[el++] = 0; ext[el++] = 0x2b; ext[el++] = 0; ext[el++] = 5;
        ext[el++] = 4; ext[el++] = 0x03; ext[el++] = 0x04;
        ext[el++] = 0x03; ext[el++] = 0x03;
        ext[el++] = 0; ext[el++] = 0x0a; ext[el++] = 0; ext[el++] = 6;
        ext[el++] = 0; ext[el++] = 4; ext[el++] = 0; ext[el++] = 0x1d;
        ext[el++] = 0; ext[el++] = 0x17;
        ext[el++] = 0; ext[el++] = 0x0d; ext[el++] = 0; ext[el++] = 22;
        ext[el++] = 0; ext[el++] = 20; ext[el++] = 0x08; ext[el++] = 0x04;
        ext[el++] = 0x08; ext[el++] = 0x05; ext[el++] = 0x08; ext[el++] = 0x06;
        ext[el++] = 0x06; ext[el++] = 0x03;
        ext[el++] = 0x04; ext[el++] = 0x01; ext[el++] = 0x05; ext[el++] = 0x01;
        ext[el++] = 0x04; ext[el++] = 0x03; ext[el++] = 0x05; ext[el++] = 0x03;
        ext[el++] = 0x08; ext[el++] = 0x07;
        ext[el++] = 0x08; ext[el++] = 0x08;
        ext[el++] = 0; ext[el++] = 5; ext[el++] = 0; ext[el++] = 5;
        ext[el++] = 1; ext[el++] = 0; ext[el++] = 0; ext[el++] = 0; ext[el++] = 0;
        ext[el++] = 0; ext[el++] = 0x33; ext[el++] = 0; ext[el++] = 38;
        ext[el++] = 0; ext[el++] = 36; ext[el++] = 0; ext[el++] = 0x1d;
        ext[el++] = 0; ext[el++] = 32;
        for (int i = 0; i < 32; i++) ext[el++] = cli_pub[i];
        if (use_psk && el + g_tls_ticket_len + psk_hl + 32 <= sizeof(ext)) {
            /* psk_key_exchange_modes (45): [psk_dhe_ke=1] */
            ext[el++] = 0; ext[el++] = 45; ext[el++] = 0; ext[el++] = 2;
            ext[el++] = 1; ext[el++] = 1;
            /* pre_shared_key (41) - son uzanti */
            id_list_len = 2 + g_tls_ticket_len + 4;
            bind_list_len = 1 + psk_hl; /* binder opaque<32..255>: 1 bayt uzunluk */
            psk_ext_len = 2 + id_list_len + 2 + bind_list_len;
            ext[el++] = 0; ext[el++] = 41;
            ext[el++] = (u8)(psk_ext_len >> 8); ext[el++] = (u8)psk_ext_len;
            psk_data_off = el;
            ext[el++] = (u8)(id_list_len >> 8); ext[el++] = (u8)id_list_len;
            ext[el++] = (u8)(g_tls_ticket_len >> 8); ext[el++] = (u8)g_tls_ticket_len;
            for (u32 i = 0; i < g_tls_ticket_len; i++) ext[el++] = g_tls_ticket[i];
            {
                u64 now_ms = https_now_ms();
                u64 age_ms = now_ms >= g_tls_ticket_rx_ms ? now_ms - g_tls_ticket_rx_ms : 0;
                u32 obf_age = (u32)(age_ms + g_tls_ticket_age_add);
                ext[el++] = (u8)(obf_age >> 24); ext[el++] = (u8)(obf_age >> 16);
                ext[el++] = (u8)(obf_age >> 8); ext[el++] = (u8)obf_age;
            }
            ext[el++] = (u8)(bind_list_len >> 8); ext[el++] = (u8)bind_list_len;
            ext[el++] = (u8)psk_hl;
            binder_body_pos = el;
            for (u32 i = 0; i < psk_hl; i++) ext[el++] = 0;
        } else {
            use_psk = 0;
        }
        ch[cl++] = (u8)(el >> 8); ch[cl++] = (u8)el;
        {
            u32 ext_start_cl = cl;
            for (u32 i = 0; i < el; i++) ch[cl++] = ext[i];
            if (use_psk) {
                binder_body_pos = ext_start_cl + binder_body_pos;
                psk_cut_ch = ext_start_cl + psk_data_off + 2 + id_list_len;
                have_binder_pos = 1;
            }
        }
    }
    u8 hsrec[4 + 1024]; u32 ch_hlen = 4 + cl;
    hsrec[0] = 1; hsrec[1] = 0; hsrec[2] = (u8)(cl >> 8); hsrec[3] = (u8)cl;
    for (u32 i = 0; i < cl; i++) hsrec[4 + i] = ch[i];
    if (use_psk && have_binder_pos) {
        /* PSK = HKDF-Expand-Label(resumption_master_secret, "resumption", ticket_nonce) */
        u8 zeros[48]; for (int i = 0; i < 48; i++) zeros[i] = 0;
        u8 psk[48];
        hkdf_expand_label(psk_is384, g_tls_resumption_secret, "resumption",
                          g_tls_ticket_nonce, g_tls_ticket_nonce_len, psk, psk_hl);
        u8 psk_early[48], binder_key[48], emptyh[48], phash[48], finished_key[48], binder[48];
        hkdf_extract(psk_is384, zeros, psk_hl, psk, psk_hl, psk_early);
        tls13_hash(psk_is384, (const u8 *)"", 0, emptyh);
        /* resumption PSK => "res binder" (RFC 8446 7.1) */
        tls13_derive_secret(psk_is384, psk_early, "res binder", emptyh, binder_key);
        /* binder = HMAC(finished_key, Hash(Truncate(ClientHello))) (RFC 8446 4.2.11.2 / 4.4.4) */
        hkdf_expand_label(psk_is384, binder_key, "finished", (const u8 *)"", 0, finished_key, psk_hl);
        u32 cut_hsrec = 4 + psk_cut_ch;
        tls13_hash(psk_is384, hsrec, cut_hsrec, phash);
        tls13_hmac(psk_is384, finished_key, psk_hl, phash, psk_hl, 0, 0, 0, 0, binder);
        for (u32 i = 0; i < psk_hl; i++) hsrec[4 + binder_body_pos + i] = binder[i];
    }
    for (u32 i = 0; i < ch_hlen; i++) tr[trlen++] = hsrec[i];
    u8 rh[5] = { 22, 3, 1, (u8)(ch_hlen >> 8), (u8)ch_hlen };
    if (tls_send_all(fd, rh, 5) != 0 || tls_send_all(fd, hsrec, ch_hlen) != 0) return -3;
    /* ServerHello plaintext */
    static u8 hbuf[16384]; u32 hblen = 0;
    u8 rtype = 0; u8 rbuf[16384]; int rn = tls_record_recv(fd, &rtype, rbuf, sizeof(rbuf));
    if (rn < 0) return -4;
    if (rtype == 21) return -5;
    if (rtype != 22 || rn < 4) return -4;
    u32 shlen = ((u32)rbuf[1] << 16) | ((u32)rbuf[2] << 8) | rbuf[3];
    if (rbuf[0] != 2 || 4 + shlen > (u32)rn) return -4;
    for (u32 i = 0; i < 4 + shlen; i++) tr[trlen++] = rbuf[i];
    u8 srv_pub[32]; u32 shext = 0, sel_cs = 0;
    int psk_selected = 0;
    int pr = tls13_parse_sh(rbuf + 4, shlen, srv_pub, &shext, &sel_cs, &psk_selected);
    if (pr != 0) return pr;
    int cipher = (sel_cs == 0x1302) ? 2 : ((sel_cs == 0x1303) ? 1 : 0);
    int is384 = (sel_cs == 0x1302) ? 1 : 0;
    int hash_len = is384 ? 48 : 32;
    u32 klen = (cipher == 0) ? 16 : 32;
    (void)shext;
    (void)hbuf; (void)hblen;
    /* key schedule */
    u8 zeros[48]; for (int i = 0; i < 48; i++) zeros[i] = 0;
    u8 empty_hash[48]; tls13_hash(is384, (const u8 *)"", 0, empty_hash);
    u8 early[48], derived[48], hs_secret[48], shared[32];
    if (use_psk && psk_selected) {
        u8 psk2[48];
        hkdf_expand_label(is384, g_tls_resumption_secret, "resumption",
                          g_tls_ticket_nonce, g_tls_ticket_nonce_len, psk2, (u32)hash_len);
        hkdf_extract(is384, zeros, (u32)hash_len, psk2, (u32)hash_len, early);
    } else {
        hkdf_extract(is384, zeros, (u32)hash_len, zeros, (u32)hash_len, early);
    }
    hkdf_expand_label(is384, early, "derived", empty_hash, (u32)hash_len, derived, (u32)hash_len);
    x25519_scalarmult(shared, priv, srv_pub);
    hkdf_extract(is384, derived, (u32)hash_len, shared, 32, hs_secret);
    u8 th[48]; tls13_hash(is384, tr, trlen, th);
    u8 c_hs[48], s_hs[48];
    tls13_derive_secret(is384, hs_secret, "c hs traffic", th, c_hs);
    tls13_derive_secret(is384, hs_secret, "s hs traffic", th, s_hs);
    u8 c_hk[32], c_hiv[12], s_hk[32], s_hiv[12];
    for (int i = 0; i < 32; i++) { c_hk[i] = 0; s_hk[i] = 0; }
    hkdf_expand_label(is384, c_hs, "key", 0, 0, c_hk, klen);
    hkdf_expand_label(is384, c_hs, "iv", 0, 0, c_hiv, 12);
    hkdf_expand_label(is384, s_hs, "key", 0, 0, s_hk, klen);
    hkdf_expand_label(is384, s_hs, "iv", 0, 0, s_hiv, 12);
    u64 sseq = 0, cseq = 0;
    static u8 stream[16384]; u32 slen = 0;
    static u8 ocsp_der[4096]; u32 ocsp_len = 0;
    int got_ee = 0, got_cert = 0, got_cv = 0, got_sfin = 0;
    int cert_verified = 0;
    u8 s_fin_hash[48];
    while (!got_sfin) {
        /* ensure complete handshake message in stream */
        while (slen < 4) {
            u8 inner = 0; u32 on = 0;
            if (tls13_record_recv(fd, s_hk, s_hiv, sseq, cipher, &inner, stream + slen, sizeof(stream) - slen, &on) != 0)
                return -21;
            sseq++;
            if (inner == 21) return -22;
            slen += on;
        }
        u32 mlen = ((u32)stream[1] << 16) | ((u32)stream[2] << 8) | stream[3];
        if (mlen > 8192) return -23;
        while (slen < 4 + mlen) {
            u8 inner = 0; u32 on = 0;
            if (tls13_record_recv(fd, s_hk, s_hiv, sseq, cipher, &inner, stream + slen, sizeof(stream) - slen, &on) != 0)
                return -21;
            sseq++;
            if (inner == 21) return -22;
            slen += on;
        }
        u8 mt = stream[0];
        if (mt == 8) { /* EncryptedExtensions */
            const u8 *b = stream + 4;
            if (mlen >= 2) {
                u32 elen = ((u32)b[0] << 8) | b[1];
                u32 ep = 2, eend = 2 + elen;
                if (eend <= mlen) {
                    while (ep + 4 <= eend) {
                        u32 et = ((u32)b[ep] << 8) | b[ep + 1];
                        u32 l = ((u32)b[ep + 2] << 8) | b[ep + 3]; ep += 4;
                        if (ep + l > eend) break;
                        if (et == 0x0010 && l >= 5 && b[ep + 2] == 2 &&
                            b[ep + 3] == 'h' && b[ep + 4] == '2') g_tls_h2_alpn = 1;
                        ep += l;
                    }
                }
            }
            for (u32 i = 0; i < 4 + mlen; i++) tr[trlen++] = stream[i];
            got_ee = 1;
        } else if (mt == 11) { /* Certificate */
            const u8 *b = stream + 4; u32 bl = mlen;
            if (bl < 4) return -24;
            u32 pos = 1 + b[0]; /* cert_request_context */
            if (pos + 3 > bl) return -24;
            u32 llen = ((u32)b[pos] << 16) | ((u32)b[pos + 1] << 8) | b[pos + 2];
            pos += 3;
            if (pos + llen > bl || llen < 3) return -24;
            u32 list_end = pos + llen;
            int nchain = 0;
            while (pos + 3 <= list_end && nchain < X509_MAX_CHAIN) {
                u32 clen = ((u32)b[pos] << 16) | ((u32)b[pos + 1] << 8) | b[pos + 2];
                pos += 3;
                if (clen == 0 || clen > X509_MAX_DER || pos + clen > list_end) return -25;
                for (u32 i = 0; i < clen; i++) chain_der[nchain][i] = b[pos + i];
                if (x509_parse(chain_der[nchain], clen, &chain[nchain]) != 0) return -13;
                nchain++;
                pos += clen;
                /* TLS 1.3 CertificateEntry: 2 bayt uzanti uzunlugu + uzantilar */
                if (pos + 2 > list_end) return -25;
                u32 extl = ((u32)b[pos] << 8) | b[pos + 1];
                pos += 2;
                if (pos + extl > list_end) return -25;
                if (nchain == 1) { /* yaprak CertificateEntry uzantilari */
                    const u8 *ep = b + pos, *eend = ep + extl;
                    while (ep + 4 <= eend) {
                        u32 et = ((u32)ep[0] << 8) | ep[1];
                        u32 el = ((u32)ep[2] << 8) | ep[3]; ep += 4;
                        if (ep + el > eend) return -25;
                        if (et == 5 && el > 0) {
                            const u8 *od = ep; u32 ol = el;
                            if (ol >= 4 && od[0] == 1) {
                                u32 dl = ((u32)od[1] << 16) | ((u32)od[2] << 8) | od[3];
                                if (dl == ol - 4) { od += 4; ol = dl; }
                            } else if (ol >= 3) {
                                u32 dl = ((u32)od[0] << 16) | ((u32)od[1] << 8) | od[2];
                                if (dl == ol - 3) { od += 3; ol = dl; }
                            }
                            if (ol == 0 || ol > sizeof(ocsp_der)) return -25;
                            for (u32 i=0;i<ol;i++) ocsp_der[i]=od[i];
                            ocsp_len=ol;
                        }
                        ep += el;
                    }
                }
                pos += extl;
            }
            if (nchain == 0 || pos != list_end) return -25;
            if (x509_verify_chain(&chain[0], nchain > 1 ? &chain[1] : &chain[0],
                                  nchain - 1, trust, ntrust,
                                  have_crl ? &crl : 0, have_delta ? &crl_delta : 0,
                                  ocsp_len ? ocsp_der : 0, ocsp_len) != 0)
                return -14;
            if (!x509_host_match(&chain[0], host)) return -15;
            srv = chain[0];
            got_cert = 1;
            cert_verified = 1;
            for (u32 i = 0; i < 4 + mlen; i++) tr[trlen++] = stream[i];
        } else if (mt == 15) { /* CertificateVerify */
            if (!cert_verified || mlen < 4) return -26;
            u32 scheme = ((u32)stream[4] << 8) | stream[5];
            u32 siglen = ((u32)stream[6] << 8) | stream[7];
            if (siglen != mlen - 4) return -27;
            if (scheme != 0x0804 && scheme != 0x0805 && scheme != 0x0806 &&
                scheme != 0x0403 && scheme != 0x0503 && scheme != 0x0603 && scheme != 0x0807 &&
                scheme != 0x0808) return -27;
            u8 cvh[48]; tls13_hash(is384, tr, trlen, cvh);
            u8 signedbuf[64 + 33 + 1 + 48]; u32 so = 0;
            for (int i = 0; i < 64; i++) signedbuf[so++] = 0x20;
            const char *ctxs = "TLS 1.3, server CertificateVerify";
            for (int i = 0; ctxs[i]; i++) signedbuf[so++] = (u8)ctxs[i];
            signedbuf[so++] = 0;
            for (int i = 0; i < hash_len; i++) signedbuf[so++] = cvh[i];
            if (scheme == 0x0804 || scheme == 0x0805 || scheme == 0x0806) {
                const u8 *mn; u32 mnl, exp = 0;
                int hk = scheme == 0x0804 ? 0 : (scheme == 0x0805 ? 1 : 2);
                if (x509_pubkey(&srv, &mn, &mnl, &exp) != 0) return -16;
                if (rsa_verify_pss(hk, signedbuf, so, stream + 8, siglen, mn, mnl, exp) != 0)
                    return -28;
            } else if (scheme == 0x0403) {
                const u8 *ep; u32 epl = 0;
                if (x509_ec_pubkey(&srv, &ep, &epl) != 0) return -16;
                if (ecdsa_p256_verify_sha256(signedbuf, so, stream + 8, siglen, ep, epl) != 0)
                    return -28;
            } else if (scheme == 0x0503) {
                const u8 *ep; u32 epl = 0;
                if (x509_ec_pubkey(&srv, &ep, &epl) != 0) return -16;
                if (ecdsa_p384_verify_sha384(signedbuf, so, stream + 8, siglen, ep, epl) != 0)
                    return -28;
            } else if (scheme == 0x0603) {
                const u8 *ep; u32 epl = 0;
                if (x509_ec_pubkey(&srv, &ep, &epl) != 0) return -16;
                if (ecdsa_p521_verify_sha512(signedbuf, so, stream + 8, siglen, ep, epl) != 0)
                    return -28;
            } else if (scheme == 0x0808) {
                const u8 *ep; u32 epl = 0;
                if (x509_ed448_pubkey(&srv, &ep, &epl) != 0) return -16;
                if (ed448_verify(signedbuf, so, stream + 8, siglen, ep, epl) != 0)
                    return -28;
            } else {
                const u8 *ep; u32 epl = 0;
                if (x509_ed_pubkey(&srv, &ep, &epl) != 0) return -16;
                if (ed25519_verify(signedbuf, so, stream + 8, siglen, ep, epl) != 0)
                    return -28;
            }
            for (u32 i = 0; i < 4 + mlen; i++) tr[trlen++] = stream[i];
            got_cv = 1;
        } else if (mt == 20) { /* Finished */
            if ((!psk_selected && (!got_ee || !got_cert || !got_cv)) ||
                mlen != (u32)hash_len) return -29;
            u8 fkey[48], expv[48], th2[48];
            hkdf_expand_label(is384, s_hs, "finished", 0, 0, fkey, (u32)hash_len);
            tls13_hash(is384, tr, trlen, th2);
            tls13_hmac(is384, fkey, (u32)hash_len, th2, (u32)hash_len, 0, 0, 0, 0, expv);
            u8 diff = 0; for (int i = 0; i < hash_len; i++) diff |= (u8)(expv[i] ^ stream[4 + i]);
            if (diff != 0) return -30;
            for (u32 i = 0; i < 4 + mlen; i++) tr[trlen++] = stream[i];
            tls13_hash(is384, tr, trlen, s_fin_hash);
            got_sfin = 1;
            for (u32 i = 0; i < 4 + mlen; i++) stream[i] = 0;
        } else {
            return -31;
        }
        for (u32 i = 4 + mlen; i < slen; i++) stream[i - (4 + mlen)] = stream[i];
        slen -= 4 + mlen;
    }
    /* application secrets (transcript through server Finished) */
    u8 master_derived[48], master_secret[48], c_ap[48], s_ap[48];
    hkdf_expand_label(is384, hs_secret, "derived", empty_hash, (u32)hash_len, master_derived, (u32)hash_len);
    hkdf_extract(is384, master_derived, (u32)hash_len, zeros, (u32)hash_len, master_secret);
    tls13_derive_secret(is384, master_secret, "c ap traffic", s_fin_hash, c_ap);
    tls13_derive_secret(is384, master_secret, "s ap traffic", s_fin_hash, s_ap);
    /* client Finished */
    u8 c_fkey[48], c_verify[48], c_fin[4 + 48];
    hkdf_expand_label(is384, c_hs, "finished", 0, 0, c_fkey, (u32)hash_len);
    {
        u8 thc[48]; tls13_hash(is384, tr, trlen, thc);
        tls13_hmac(is384, c_fkey, (u32)hash_len, thc, (u32)hash_len, 0, 0, 0, 0, c_verify);
    }
    c_fin[0] = 20; c_fin[1] = 0; c_fin[2] = 0; c_fin[3] = (u8)hash_len;
    for (int i = 0; i < hash_len; i++) c_fin[4 + i] = c_verify[i];
    /* resumption master secret transcript = ...server Finished + client Finished */
    for (u32 i = 0; i < (u32)(4 + hash_len); i++) { if (trlen < sizeof(tr)) tr[trlen++] = c_fin[i]; }
    u8 client_fin_hash[48]; tls13_hash(is384, tr, trlen, client_fin_hash);
    if (tls13_record_send(fd, c_hk, c_hiv, cseq, cipher, 22, c_fin, (u32)(4 + hash_len)) != 0) return -32;
    cseq++;
    (void)cseq;
    extern struct tls_conn g_tls_last;
    for (u32 i = 0; i < sizeof(g_tls_last); i++) ((u8 *)&g_tls_last)[i] = 0;
    g_tls_last.fd = fd; g_tls_last.is13 = 1; g_tls_last.enc = 1; g_tls_last.cipher = cipher;
    for (u32 i = 0; i < klen; i++) { g_tls_last.ckey[i] = c_hk[i]; g_tls_last.skey[i] = s_hk[i]; }
    hkdf_expand_label(is384, c_ap, "key", 0, 0, g_tls_last.ckey, klen);
    hkdf_expand_label(is384, c_ap, "iv", 0, 0, g_tls_last.civ13, 12);
    hkdf_expand_label(is384, s_ap, "key", 0, 0, g_tls_last.skey, klen);
    hkdf_expand_label(is384, s_ap, "iv", 0, 0, g_tls_last.siv13, 12);
    for (int i = 0; i < hash_len; i++) { g_tls_last.c_sec[i] = c_ap[i]; g_tls_last.s_sec[i] = s_ap[i]; }
    for (int i = 0; i < hash_len; i++) { g_tls_last.res_base[i] = master_secret[i]; g_tls_last.fin_hash[i] = client_fin_hash[i]; }
    g_tls_last.cseq = 0; g_tls_last.sseq = 0;
    return 0;
}

static int tls_connect12(int fd, const char *host, const char *ca_path, const char *crl_path,
                         const char *crl_delta_path) {
    struct x509 trust[X509_MAX_TRUST];
    int ntrust = x509_load_trust_path(ca_path, trust, X509_MAX_TRUST);
    if (ntrust < 0) return -1;
    struct x509_crl crl, crl_delta;
    int have_crl = 0, have_delta = 0;
    if (crl_path) {
        int hd = 0;
        if (x509_load_crl_pair_file(crl_path, &crl, &crl_delta, &hd) != 0) return -14;
        have_crl = 1; have_delta = hd;
    }
    if (crl_delta_path) {
        if (have_delta) return -14;
        if (x509_load_crl_file_buf(crl_delta_path, &crl_delta,
                                   g_crl_sep_delta_der, sizeof(g_crl_sep_delta_der)) != 0)
            return -14;
        have_delta = 1;
    }
    static u8 chain_der[X509_MAX_CHAIN][X509_MAX_DER];
    struct x509 chain[X509_MAX_CHAIN];
    struct x509 srv;
    u8 client_random[32], server_random[32];
    if (u_getrandom(client_random,32)<0) return -1;
    u8 hs[8192]; u32 hsn=0;
    /* ClientHello + SNI (server_name) + ALPN (http/1.1) uzantilari */
    u8 ch[256]; u32 cl=0;
    ch[cl++]=3; ch[cl++]=3;
    for (int i=0;i<32;i++) ch[cl++]=client_random[i];
    ch[cl++]=0; /* session id */
    ch[cl++]=0; ch[cl++]=16;
    ch[cl++]=0x00; ch[cl++]=0x9c; /* TLS_RSA_WITH_AES_128_GCM_SHA256 */
    ch[cl++]=0xC0; ch[cl++]=0x2F; /* TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256 */
    ch[cl++]=0x00; ch[cl++]=0x9D; /* TLS_RSA_WITH_AES_256_GCM_SHA384 */
    ch[cl++]=0xC0; ch[cl++]=0x30; /* TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384 */
    ch[cl++]=0xCC; ch[cl++]=0xA8; /* TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256 */
    ch[cl++]=0xC0; ch[cl++]=0x2B; /* TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256 */
    ch[cl++]=0xC0; ch[cl++]=0x2C; /* TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384 */
    ch[cl++]=0xCC; ch[cl++]=0xA9; /* TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256 */
    ch[cl++]=1; ch[cl++]=0; /* compression */
    {
        u8 ext[160]; u32 el=0;
        u32 hl=(u32)strlen(host);
        if (hl>63) return -1;
        /* server_name extension (type 0) */
        ext[el++]=0; ext[el++]=0;
        u32 snl=5+hl;
        ext[el++]=(u8)(snl>>8); ext[el++]=(u8)snl;
        u32 listl=3+hl;
        ext[el++]=(u8)(listl>>8); ext[el++]=(u8)listl;
        ext[el++]=0;
        ext[el++]=(u8)(hl>>8); ext[el++]=(u8)hl;
        for (u32 i=0;i<hl;i++) ext[el++]=(u8)host[i];
        /* ALPN extension (type 0x0010): h2 (istege bagli) + http/1.1 */
        ext[el++]=0; ext[el++]=0x10;
        if (g_tls_h2_offer) {
            u32 adlen=2+3+9;
            ext[el++]=(u8)(adlen>>8); ext[el++]=(u8)adlen;
            u32 plen=3+9;
            ext[el++]=(u8)(plen>>8); ext[el++]=(u8)plen;
            ext[el++]=2; ext[el++]='h'; ext[el++]='2';
        } else {
            u32 adlen=2+1+8;
            ext[el++]=(u8)(adlen>>8); ext[el++]=(u8)adlen;
            u32 plen=1+8;
            ext[el++]=(u8)(plen>>8); ext[el++]=(u8)plen;
        }
        ext[el++]=8;
        ext[el++]='h'; ext[el++]='t'; ext[el++]='t'; ext[el++]='p';
        ext[el++]='/'; ext[el++]='1'; ext[el++]='.'; ext[el++]='1';
        /* supported_groups: x25519 (0x001d) + secp256r1 (0x0017) */
        ext[el++]=0; ext[el++]=0x0a; ext[el++]=0; ext[el++]=6;
        ext[el++]=0; ext[el++]=4;
        ext[el++]=0; ext[el++]=0x1d; ext[el++]=0; ext[el++]=0x17;
        /* ec_point_formats: uncompressed (0) */
        ext[el++]=0; ext[el++]=0x0b; ext[el++]=0; ext[el++]=2;
        ext[el++]=1; ext[el++]=0;
        /* signature_algorithms: rsa_pkcs1_sha256/sha384 + ecdsa_secp256r1_sha256 */
        ext[el++]=0; ext[el++]=0x0d; ext[el++]=0; ext[el++]=10;
        ext[el++]=0; ext[el++]=8;
        ext[el++]=0x04; ext[el++]=0x01;
        ext[el++]=0x05; ext[el++]=0x01;
        ext[el++]=0x04; ext[el++]=0x03;
        ext[el++]=0x05; ext[el++]=0x03;
        /* Faz 4.36: status_request (5) - OCSP stapling istegi */
        ext[el++]=0; ext[el++]=5; ext[el++]=0; ext[el++]=5;
        ext[el++]=1; ext[el++]=0; ext[el++]=0; ext[el++]=0; ext[el++]=0;
        ch[cl++]=(u8)(el>>8); ch[cl++]=(u8)el;
        for (u32 i=0;i<el;i++) ch[cl++]=ext[i];
    }
    u32 hs_start=hsn;
    hs[hsn++]=1; put_u24(hs+hsn,cl); hsn+=3;
    for (u32 i=0;i<cl;i++) hs[hsn++]=ch[i];
    u8 rec[128]; rec[0]=22; rec[1]=3; rec[2]=3; rec[3]=(u8)((hsn-hs_start)>>8); rec[4]=(u8)(hsn-hs_start);
    if (tls_send_all(fd,rec,5)!=0 || tls_send_all(fd,hs+hs_start,hsn-hs_start)!=0) return -3;
    /* server plaintext handshake records until ServerHelloDone */
    int got_sh=0, got_cert=0, done=0, nchain=0;
    u32 sel_cipher=0;
    u8 ske_body[512]; u32 ske_len=0; int got_ske=0;
    static u8 ocsp12_der[4096]; u32 ocsp12_len=0;
    u8 hsbuf[8192]; u32 hblen=0;
    while (!done) {
        u8 rt=0; u8 rb[16384];
        int rn=tls_record_recv(fd,&rt,rb,sizeof(rb));
        if (rn<0) return -4;
        if (rt==21) return -5; /* alert */
        if (rt!=22) continue;
        for (int i=0;i<rn;i++) if (hblen<sizeof(hsbuf)) hsbuf[hblen++]=rb[i];
        u32 off=0;
        while (off+4<=hblen) {
            u32 ml=((u32)hsbuf[off+1]<<16)|((u32)hsbuf[off+2]<<8)|hsbuf[off+3];
            if (off+4+ml>hblen) break;
            u8 mt=hsbuf[off];
            const u8 *mb=hsbuf+off+4;
            if (off+4+ml<=sizeof(hs)) for (u32 k=0;k<4+ml;k++) hs[hsn++]=hsbuf[off+k];
            if (mt==2) {
                if (ml<38) return -6;
                for (int i=0;i<32;i++) server_random[i]=mb[2+i];
                if (mb[0]!=3 || mb[1]!=3) return -7;
                u32 pos=34; u8 sid=mb[pos++]; pos+=sid;
                if (pos+3>ml) return -8;
                u32 cs=((u32)mb[pos]<<8)|mb[pos+1];
                if (cs!=0x009c && cs!=0xC02F && cs!=0x009D && cs!=0xC030 &&
                    cs!=0xCCA8 && cs!=0xC02B && cs!=0xCCA9 && cs!=0xC02C) return -9;
                sel_cipher=cs;
                pos+=2; pos++; /* cipher + compression */
                if (pos+2<=ml) {
                    u32 elen=((u32)mb[pos]<<8)|mb[pos+1]; pos+=2;
                    if (pos+elen<=ml) {
                        u32 ep=pos, eend=pos+elen;
                        while (ep+4<=eend) {
                            u32 et=((u32)mb[ep]<<8)|mb[ep+1];
                            u32 l=((u32)mb[ep+2]<<8)|mb[ep+3]; ep+=4;
                            if (ep+l>eend) break;
                            if (et==0x0010 && l>=5 && mb[ep+2]==2 &&
                                mb[ep+3]=='h' && mb[ep+4]=='2') g_tls_h2_alpn=1;
                            ep+=l;
                        }
                    }
                }
                got_sh=1;
            } else if (mt==12) {
                if (ml<=sizeof(ske_body)) {
                    for (u32 k=0;k<ml;k++) ske_body[k]=mb[k];
                    ske_len=ml; got_ske=1;
                }
            } else if (mt==11) {
                if (ml<6) return -10;
                u32 list=((u32)mb[0]<<16)|((u32)mb[1]<<8)|mb[2];
                if (list+3>ml) return -11;
                u32 pos=3, lend=3+list;
                nchain=0;
                while (pos+3<=lend && nchain<X509_MAX_CHAIN) {
                    u32 clen=((u32)mb[pos]<<16)|((u32)mb[pos+1]<<8)|mb[pos+2];
                    pos+=3;
                    if (clen==0 || clen>X509_MAX_DER || pos+clen>lend) return -11;
                    for (u32 k=0;k<clen;k++) chain_der[nchain][k]=mb[pos+k];
                    if (x509_parse(chain_der[nchain],clen,&chain[nchain])!=0) return -13;
                    nchain++;
                    pos+=clen;
                }
                if (nchain==0 || pos!=lend) return -11;
                got_cert=nchain;
            } else if (mt==22) { /* Faz 4.36: CertificateStatus (OCSP) */
                const u8 *od=mb; u32 ol=ml;
                if (ol>=4 && od[0]==1) {
                    u32 dl=((u32)od[1]<<16)|((u32)od[2]<<8)|od[3];
                    if (dl==ol-4) { od+=4; ol=dl; }
                }
                if (ol==0 || ol>sizeof(ocsp12_der)) return -14;
                for (u32 k=0;k<ol;k++) ocsp12_der[k]=od[k];
                ocsp12_len=ol;
            } else if (mt==14) done=1;
            off+=4+ml;
        }
        if (off>0) { for (u32 k=off;k<hblen;k++) hsbuf[k-off]=hsbuf[k]; hblen-=off; }
    }
    if (!got_sh || got_cert<=0 || nchain<=0) return -12;
    if (x509_verify_chain(&chain[0], nchain>1 ? &chain[1] : &chain[0],
                          nchain-1, trust, ntrust, have_crl ? &crl : 0,
                          have_delta ? &crl_delta : 0,
                          ocsp12_len ? ocsp12_der : 0, ocsp12_len)!=0) return -14;
    if (!x509_host_match(&chain[0],host)) return -15;
    srv=chain[0];
    const u8 *sn=0; u32 snl=0, se=0;
    int is_ecdsa_auth = (sel_cipher==0xC02B || sel_cipher==0xC02C || sel_cipher==0xCCA9);
    int is_ecdhe = (sel_cipher==0xC02F || sel_cipher==0xC030 || sel_cipher==0xCCA8 ||
                    sel_cipher==0xC02B || sel_cipher==0xC02C || sel_cipher==0xCCA9);
    if (!is_ecdsa_auth && x509_pubkey(&srv,&sn,&snl,&se)!=0) return -16;
    u8 premaster[48]; u8 cke[300]; u32 ckel=0; u32 prelen=48;
    if (is_ecdhe) {
        if (!got_ske || ske_len<40) return -17;
        if (ske_body[0]!=3) return -17;
        u32 ec_curve=((u32)ske_body[1]<<8)|ske_body[2];
        u32 pub_len=ske_body[3];
        if (!((ec_curve==0x001d && pub_len==32) || (ec_curve==0x0017 && pub_len==65)))
            return -17;
        u32 psl=4+pub_len;
        if (psl+4>ske_len) return -17;
        u32 spos=psl;
        u32 salg=((u32)ske_body[spos]<<8)|ske_body[spos+1]; spos+=2;
        u32 slen=((u32)ske_body[spos]<<8)|ske_body[spos+1]; spos+=2;
        if (spos+slen!=ske_len) return -17;
        u8 signed_msg[160];
        for (int i=0;i<32;i++) { signed_msg[i]=client_random[i]; signed_msg[32+i]=server_random[i]; }
        for (u32 i=0;i<psl;i++) signed_msg[64+i]=ske_body[i];
        u32 smlen=64+psl;
        if (salg==0x0401) {
            if (rsa_verify_sha256_msg(signed_msg,smlen,ske_body+spos,slen,sn,snl,se)!=0)
                return -17;
        } else if (salg==0x0501) {
            if (rsa_verify_sha384_msg(signed_msg,smlen,ske_body+spos,slen,sn,snl,se)!=0)
                return -17;
        } else if (salg==0x0403) {
            const u8 *ep=0; u32 epl=0;
            if (x509_ec_pubkey(&srv,&ep,&epl)!=0) return -17;
            if (ecdsa_p256_verify_sha256(signed_msg,smlen,ske_body+spos,slen,ep,epl)!=0)
                return -17;
        } else if (salg==0x0503) {
            const u8 *ep=0; u32 epl=0;
            if (x509_ec_pubkey(&srv,&ep,&epl)!=0) return -17;
            if (ecdsa_p384_verify_sha384(signed_msg,smlen,ske_body+spos,slen,ep,epl)!=0)
                return -17;
        } else return -17;
        u8 shared[32];
        if (ec_curve==0x001d) {
            u8 srv_pub[32];
            for (u32 i=0;i<32;i++) srv_pub[i]=ske_body[4+i];
            u8 priv[32], base[32], cli_pub[32];
            if (u_getrandom(priv,32)<0) return -1;
            for (int i=0;i<32;i++) base[i]=0;
            base[0]=9;
            x25519_scalarmult(cli_pub,priv,base);
            x25519_scalarmult(shared,priv,srv_pub);
            prelen=32;
            cke[ckel++]=32;
            for (int i=0;i<32;i++) cke[ckel++]=cli_pub[i];
        } else {
            u8 srv_pub[65], priv[32], cli_pub[65];
            for (u32 i=0;i<65;i++) srv_pub[i]=ske_body[4+i];
            if (p256_random_scalar(priv)!=0) return -17;
            if (p256_ecdh_pubkey(priv,cli_pub)!=0) return -17;
            if (p256_ecdh_shared(priv,srv_pub,shared)!=0) return -17;
            prelen=32;
            cke[ckel++]=65;
            for (int i=0;i<65;i++) cke[ckel++]=cli_pub[i];
        }
        for (int i=0;i<32;i++) premaster[i]=shared[i];
    } else {
        premaster[0]=3; premaster[1]=3;
        if (u_getrandom(premaster+2,46)<0) return -1;
        u8 enc[512]; u32 k=snl;
        if (rsa_pkcs1_encrypt(premaster,48,sn,k,se,enc)!=0) return -17;
        cke[ckel++]=(u8)(k>>8); cke[ckel++]=(u8)k;
        for (u32 i=0;i<k;i++) cke[ckel++]=enc[i];
    }
    u8 hmsg[4+260]; hmsg[0]=16; put_u24(hmsg+1,ckel);
    for (u32 i=0;i<ckel;i++) hmsg[4+i]=cke[i];
    for (u32 i=0;i<4+ckel;i++) if (hsn<sizeof(hs)) hs[hsn++]=hmsg[i];
    if (tls_record_send(fd,22,hmsg,4+ckel)!=0) return -18;
    u8 seed[64];
    for (int i=0;i<32;i++) { seed[i]=client_random[i]; seed[32+i]=server_random[i]; }
    int is384 = (sel_cipher==0x009D || sel_cipher==0xC030 || sel_cipher==0xC02C);
    int is_chacha = (sel_cipher==0xCCA8 || sel_cipher==0xCCA9);
    u32 keylen = (is384 || is_chacha) ? 32u : 16u;
    u32 thlen = is384 ? 48u : 32u;
    u32 ivlen = is_chacha ? 12u : 4u;
    u8 master[48], keyblk[88];
    tls_prf12(is384, premaster,prelen,"master secret",seed,64,master,48);
    for (int i=0;i<32;i++) { seed[i]=server_random[i]; seed[32+i]=client_random[i]; }
    tls_prf12(is384, master,48,"key expansion",seed,64,keyblk,2*keylen+2*ivlen);
    struct tls_conn tc;
    for (u32 i=0;i<sizeof(tc);i++) ((u8*)&tc)[i]=0;
    tc.fd=fd; tc.cseq=0; tc.sseq=0; tc.enc=1; tc.cipher=is_chacha ? 1 : (is384 ? 2 : 0);
    for (u32 i=0;i<keylen;i++) { tc.ckey[i]=keyblk[i]; tc.skey[i]=keyblk[keylen+i]; }
    for (u32 i=0;i<ivlen;i++) { tc.civ[i]=keyblk[2*keylen+i]; tc.siv[i]=keyblk[2*keylen+ivlen+i]; }
    u8 thash[48]; if (is384) sha384_buf(hs,hsn,thash); else sha256_buf(hs,hsn,thash);
    u8 cver[12]; tls_prf12(is384, master,48,"client finished",thash,thlen,cver,12);
    u8 fin[16]; fin[0]=20; put_u24(fin+1,12); for (int i=0;i<12;i++) fin[4+i]=cver[i];
    for (int i=0;i<16;i++) if (hsn<sizeof(hs)) hs[hsn++]=fin[i];
    u8 ccs=1; if (tls_record_send(fd,20,&ccs,1)!=0) return -19;
    /* encrypted Finished */
    {
        u8 aad[13], nonce[12], encout[16], tag[16];
        for (int i=0;i<8;i++) aad[i]=(u8)(tc.cseq>>(56-i*8)); aad[8]=22; aad[9]=3; aad[10]=3; aad[11]=0; aad[12]=16;
        if (is_chacha) {
            for (int i=0;i<12;i++) nonce[i]=tc.civ[i];
            for (int i=0;i<8;i++) nonce[4+i]^=(u8)(tc.cseq>>(56-i*8));
            chacha20_poly1305_encrypt(tc.ckey,nonce,aad,13,fin,16,encout,tag);
            u8 body[32];
            for (int i=0;i<16;i++) body[i]=encout[i];
            for (int i=0;i<16;i++) body[16+i]=tag[i];
            if (tls_record_send(fd,22,body,32)!=0) return -20;
        } else {
            for (int i=0;i<4;i++) nonce[i]=tc.civ[i];
            for (int i=0;i<8;i++) nonce[4+i]=(u8)(tc.cseq>>(56-i*8));
            gcm_crypt_n(tc.ckey,keylen,nonce,aad,13,fin,16,encout,tag,0);
            u8 body[40]; for (int i=0;i<8;i++) body[i]=(u8)(tc.cseq>>(56-i*8));
            for (int i=0;i<16;i++) body[8+i]=encout[i];
            for (int i=0;i<16;i++) body[24+i]=tag[i];
            if (tls_record_send(fd,22,body,40)!=0) return -20;
        }
        tc.cseq++;
    }
    /* server CCS + encrypted Finished */
    int got_ccs=0, got_sfin=0;
    while (!got_sfin) {
        u8 rt=0; u8 rb[16384]; int rn=tls_record_recv(fd,&rt,rb,sizeof(rb));
        if (rn<0) return -21;
        if (rt==20) { got_ccs=1; continue; }
        if (rt==21) return -22;
        if (!got_ccs) return -23;
        if (rt==22) {
            u8 aad[13], nonce[12], dec[8192], tag[16];
            u32 ctlen = 0;
            int drc = -1;
            for (int i=0;i<8;i++) aad[i]=(u8)(tc.sseq>>(56-i*8));
            aad[8]=22; aad[9]=3; aad[10]=3;
            if (is_chacha) {
                if (rn < 20) return -24;
                ctlen = (u32)rn - 16;
                aad[11]=(u8)(ctlen>>8); aad[12]=(u8)ctlen;
                for (int i=0;i<12;i++) nonce[i]=tc.siv[i];
                for (int i=0;i<8;i++) nonce[4+i]^=(u8)(tc.sseq>>(56-i*8));
                for (int i=0;i<16;i++) tag[i]=rb[ctlen+i];
                drc = chacha20_poly1305_decrypt(tc.skey,nonce,aad,13,rb,ctlen,tag,dec);
            } else {
                if (rn<8+16+16) return -24;
                ctlen = (u32)rn - 8 - 16;
                aad[11]=(u8)(ctlen>>8); aad[12]=(u8)ctlen;
                for (int i=0;i<4;i++) nonce[i]=tc.siv[i]; for (int i=0;i<8;i++) nonce[4+i]=rb[i];
                for (int i=0;i<16;i++) tag[i]=rb[8+ctlen+i];
                drc = gcm_decrypt_n(tc.skey,keylen,nonce,aad,13,rb+8,ctlen,tag,dec);
            }
            if (drc != 0) return -25;
            tc.sseq++;
            if (ctlen<4) return -26;
            int mt=dec[0]; u32 ml=((u32)dec[1]<<16)|((u32)dec[2]<<8)|dec[3];
            if (mt!=20 || ml!=12 || 4+ml>ctlen) return -27;
            u8 th2[48]; if (is384) sha384_buf(hs,hsn,th2); else sha256_buf(hs,hsn,th2);
            u8 sver[12]; tls_prf12(is384, master,48,"server finished",th2,thlen,sver,12);
            for (int i=0;i<12;i++) if (dec[4+i]!=sver[i]) return -28;
            got_sfin=1;
        }
    }
    /* store connection in static global for https_get (single connection) */
    extern struct tls_conn g_tls_last;
    g_tls_last=tc;
    return 0;
}
struct tls_conn g_tls_last;
static int tls_write_app(u8 type, const u8 *data, u32 len) {
    struct tls_conn *tc=&g_tls_last;
    if (tc->is13) {
        u32 off=0;
        while (off < len || (len == 0 && off == 0)) {
            u32 chunk = len - off; if (chunk > 16384) chunk = 16384;
            if (tls13_record_send(tc->fd, tc->ckey, tc->civ13, tc->cseq,
                                  tc->cipher, 23, data + off, chunk) != 0) return -1;
            tc->cseq++; off += chunk;
            if (len == 0) break;
        }
        (void)type;
        return 0;
    }
    u32 off=0;
    u32 keylen = (tc->cipher == 2 || tc->cipher == 1) ? 32u : 16u;
    while (off<len || (len==0 && off==0)) {
        u32 chunk=len-off; if (chunk>16384) chunk=16384;
        u8 recbuf[16384+64];
        u8 aad[13], nonce[12], tag[16];
        for (int i=0;i<8;i++) aad[i]=(u8)(tc->cseq>>(56-i*8));
        aad[8]=type; aad[9]=3; aad[10]=3; aad[11]=(u8)(chunk>>8); aad[12]=(u8)chunk;
        if (tc->cipher == 1) {
            for (int i=0;i<12;i++) nonce[i]=tc->civ[i];
            for (int i=0;i<8;i++) nonce[4+i]^=(u8)(tc->cseq>>(56-i*8));
            chacha20_poly1305_encrypt(tc->ckey,nonce,aad,13,data+off,chunk,recbuf,tag);
            for (int i=0;i<16;i++) recbuf[chunk+i]=tag[i];
            if (tls_record_send(tc->fd,type,recbuf,chunk+16)!=0) return -1;
        } else {
            for (int i=0;i<4;i++) nonce[i]=tc->civ[i];
            for (int i=0;i<8;i++) nonce[4+i]=(u8)(tc->cseq>>(56-i*8));
            for (int i=0;i<8;i++) recbuf[i]=aad[i];
            gcm_crypt_n(tc->ckey,keylen,nonce,aad,13,data+off,chunk,recbuf+8,tag,0);
            for (int i=0;i<16;i++) recbuf[8+chunk+i]=tag[i];
            if (tls_record_send(tc->fd,type,recbuf,8+chunk+16)!=0) return -1;
        }
        tc->cseq++; off+=chunk;
        if (len==0) break;
    }
    return 0;
}
/* Faz 4.38: TLS 1.3 KeyUpdate anahtar rotasyonu. */
static int tls13_rotate_keys(struct tls_conn *tc, int client_side) {
    int is384 = (tc->cipher == 2);
    int hl = is384 ? 48 : 32;
    int klen = (tc->cipher == 0) ? 16 : 32;
    u8 *sec = client_side ? tc->c_sec : tc->s_sec;
    u8 newsec[48];
    hkdf_expand_label(is384, sec, "traffic upd", 0, 0, newsec, (u32)hl);
    for (int i = 0; i < hl; i++) sec[i] = newsec[i];
    if (client_side) {
        hkdf_expand_label(is384, sec, "key", 0, 0, tc->ckey, (u32)klen);
        hkdf_expand_label(is384, sec, "iv", 0, 0, tc->civ13, 12);
        tc->cseq = 0;
    } else {
        hkdf_expand_label(is384, sec, "key", 0, 0, tc->skey, (u32)klen);
        hkdf_expand_label(is384, sec, "iv", 0, 0, tc->siv13, 12);
        tc->sseq = 0;
    }
    return 0;
}
static int tls13_handle_hs_record(struct tls_conn *tc, const u8 *dec, u32 dn) {
    if (dn >= 16 && dec[0] == 4) { /* Faz 4.39: NewSessionTicket */
        u32 lifetime = ((u32)dec[4] << 24) | ((u32)dec[5] << 16) | ((u32)dec[6] << 8) | dec[7];
        u32 age_add = ((u32)dec[8] << 24) | ((u32)dec[9] << 16) | ((u32)dec[10] << 8) | dec[11];
        u32 off = 12;
        u32 nonce_len = dec[off++];
        if (nonce_len > sizeof(g_tls_ticket_nonce)) return -1;
        for (u32 i = 0; i < nonce_len; i++) g_tls_ticket_nonce[i] = dec[off + i];
        g_tls_ticket_nonce_len = nonce_len;
        off += nonce_len;
        if (off + 2 > dn) return -1;
        u32 tlen = ((u32)dec[off] << 8) | dec[off+1]; off += 2;
        if (tlen == 0 || tlen > sizeof(g_tls_ticket) || off + 2 > dn) return -1;
        for (u32 i = 0; i < tlen && off + i < dn; i++) g_tls_ticket[i] = dec[off+i];
        off += tlen;
        if (off + 2 > dn) return -1;
        u32 extlen = ((u32)dec[off] << 8) | dec[off+1]; off += 2;
        if (off + extlen != dn) return -1;
        g_tls_ticket_len = tlen;
        g_tls_ticket_lifetime = lifetime;
        g_tls_ticket_age_add = age_add;
        g_tls_ticket_rx_ms = https_now_ms();
        g_tls_ticket_cipher = tc->cipher;
        {
            int is384 = (tc->cipher == 2);
            int hl = is384 ? 48 : 32;
            tls13_derive_secret(is384, tc->res_base, "res master", tc->fin_hash,
                                g_tls_resumption_secret);
        }
        g_tls_ticket_valid = 1;
        return 0;
    }
    if (dn < 5 || dec[0] != 24) return 0; /* diger handshake kayitlarini yoksay */
    if (dn != 5) return -1;
    u8 req = dec[4];
    if (req > 1) return -1;
    if (tls13_rotate_keys(tc, 0) != 0) return -1;
    if (req == 1) {
        u8 ku[5] = {24, 0, 0, 1, 0};
        if (tls13_record_send(tc->fd, tc->ckey, tc->civ13, tc->cseq,
                              tc->cipher, 22, ku, 5) != 0) return -1;
        tc->cseq++;
        if (tls13_rotate_keys(tc, 1) != 0) return -1;
    }
    return 0;
}
static int tls_read_app(u8 *out, u32 cap, u32 *outlen) {
    struct tls_conn *tc=&g_tls_last;
    u32 total=0;
    if (tc->is13) {
        static u8 dec[16400];
        for (;;) {
            u8 inner=0; u32 dn=0;
            int rr = tls13_record_recv(tc->fd, tc->skey, tc->siv13, tc->sseq,
                                       tc->cipher, &inner, dec, sizeof(dec), &dn);
            if (rr != 0) break;
            tc->sseq++;
            if (inner == 21) { /* alert: close_notify vb. */ if (total) break; return 0; }
            if (inner == 22) { /* NST / KeyUpdate */
                if (tls13_handle_hs_record(tc, dec, dn) != 0) {
                    if (total) break;
                    return -1;
                }
                continue;
            }
            if (inner == 23) {
                u32 n = dn; if (n > cap - total) n = cap - total;
                for (u32 i = 0; i < n; i++) out[total++] = dec[i];
                if (total >= cap) break;
            }
        }
        *outlen = total; return 0;
    }
    for (;;) {
        u32 keylen = (tc->cipher == 2 || tc->cipher == 1) ? 32u : 16u;
        u8 rt=0; u8 rb[16384]; int rn=tls_record_recv(tc->fd,&rt,rb,sizeof(rb));
        if (rn<0) break;
        if (rt==21) { /* sifreli alert veya sifresiz kapanis */
            if (total) { *outlen = total; return 0; }
            return -1;
        }
        if (rt!=23) continue;
        u8 aad[13], nonce[12], tag[16], dec[16384]; u32 ctlen; int drc;
        for (int i=0;i<8;i++) aad[i]=(u8)(tc->sseq>>(56-i*8));
        aad[8]=23; aad[9]=3; aad[10]=3;
        if (tc->cipher == 1) {
            if (rn < 17) return -1;
            ctlen = (u32)rn - 16;
            aad[11]=(u8)(ctlen>>8); aad[12]=(u8)ctlen;
            for (int i=0;i<12;i++) nonce[i]=tc->siv[i];
            for (int i=0;i<8;i++) nonce[4+i]^=(u8)(tc->sseq>>(56-i*8));
            for (int i=0;i<16;i++) tag[i]=rb[ctlen+i];
            drc = chacha20_poly1305_decrypt(tc->skey,nonce,aad,13,rb,ctlen,tag,dec);
        } else {
            if (rn<24) return -1;
            ctlen = (u32)rn - 8 - 16;
            aad[11]=(u8)(ctlen>>8); aad[12]=(u8)ctlen;
            for (int i=0;i<4;i++) nonce[i]=tc->siv[i]; for (int i=0;i<8;i++) nonce[4+i]=rb[i];
            for (int i=0;i<16;i++) tag[i]=rb[8+ctlen+i];
            drc = gcm_decrypt_n(tc->skey,keylen,nonce,aad,13,rb+8,ctlen,tag,dec);
        }
        if (drc != 0) return -1;
        tc->sseq++;
        u32 n=ctlen; if (n>cap-total) n=cap-total;
        for (u32 i=0;i<n;i++) out[total++]=dec[i];
        if (total>=cap) break;
    }
    *outlen=total; return 0;
}
static int ci_prefix(const char *s, const char *p) {
    while (*p) {
        char a = *s++, b = *p++;
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
    }
    return 1;
}
static int resp_status(const char *resp, u32 len) {
    if (len < 12) return -1;
    if (!(resp[0]=='H' && resp[1]=='T' && resp[2]=='T' && resp[3]=='P' && resp[4]=='/'))
        return -1;
    u32 i = 5;
    while (i < len && resp[i] != ' ') i++;
    while (i < len && resp[i] == ' ') i++;
    int code = 0, any = 0;
    while (i < len && resp[i] >= '0' && resp[i] <= '9') {
        code = code * 10 + (resp[i] - '0'); i++; any = 1;
        if (code > 999) return -1;
    }
    return any ? code : -1;
}
static int resp_header(const char *resp, u32 len, const char *name,
                       char *out, u32 cap) {
    u32 i = 0;
    while (i < len && resp[i] != '\n') i++;
    if (i < len) i++;
    u32 nl = (u32)strlen(name);
    while (i < len) {
        u32 e = i;
        while (e < len && resp[e] != '\n') e++;
        u32 line_end = e;
        if (line_end > i && resp[line_end - 1] == '\r') line_end--;
        if (line_end == i) break;
        if (line_end - i > nl && ci_prefix(resp + i, name) &&
            resp[i + nl] == ':') {
            u32 p = i + nl + 1;
            while (p < line_end && (resp[p] == ' ' || resp[p] == '\t')) p++;
            u32 n = 0;
            while (p < line_end && n + 1 < cap) out[n++] = resp[p++];
            out[n] = 0;
            return 0;
        }
        i = (e < len) ? e + 1 : e;
    }
    return -1;
}
static int req_append(char *b, int *o, int cap, const char *s) {
    while (*s) {
        if (*o + 1 >= cap) return -1;
        b[(*o)++] = *s++;
    }
    b[*o] = 0;
    return 0;
}
/* ---- HTTP/2 (HPACK Huffman/dinamik tablo + flow control + push/mux) ---- */
static const char *H2_ST_NAME[62] = { "",
    ":authority",
    ":method",
    ":method",
    ":path",
    ":path",
    ":scheme",
    ":scheme",
    ":status",
    ":status",
    ":status",
    ":status",
    ":status",
    ":status",
    ":status",
    "accept-charset",
    "accept-encoding",
    "accept-language",
    "accept-ranges",
    "accept",
    "access-control-allow-origin",
    "age",
    "allow",
    "authorization",
    "cache-control",
    "content-disposition",
    "content-encoding",
    "content-language",
    "content-length",
    "content-location",
    "content-range",
    "content-type",
    "cookie",
    "date",
    "etag",
    "expect",
    "expires",
    "from",
    "host",
    "if-match",
    "if-modified-since",
    "if-none-match",
    "if-range",
    "if-unmodified-since",
    "last-modified",
    "link",
    "location",
    "max-forwards",
    "proxy-authenticate",
    "proxy-authorization",
    "range",
    "referer",
    "refresh",
    "retry-after",
    "server",
    "set-cookie",
    "strict-transport-security",
    "transfer-encoding",
    "user-agent",
    "vary",
    "via",
    "www-authenticate"
};
static const char *H2_ST_VAL[62] = { "",
    "",
    "GET",
    "POST",
    "/",
    "/index.html",
    "http",
    "https",
    "200",
    "204",
    "206",
    "304",
    "400",
    "404",
    "500",
    "",
    "gzip, deflate",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    "",
    ""
};
static const u32 H2_HUFF_CODE[257] = {
    0x1ff8u, 0x7fffd8u, 0xfffffe2u, 0xfffffe3u, 0xfffffe4u, 0xfffffe5u, 0xfffffe6u, 0xfffffe7u, 0xfffffe8u, 0xffffeau, 0x3ffffffcu, 0xfffffe9u, 0xfffffeau, 0x3ffffffdu, 0xfffffebu, 0xfffffecu, 0xfffffedu, 0xfffffeeu, 0xfffffefu, 0xffffff0u, 0xffffff1u, 0xffffff2u, 0x3ffffffeu, 0xffffff3u, 0xffffff4u, 0xffffff5u, 0xffffff6u, 0xffffff7u, 0xffffff8u, 0xffffff9u, 0xffffffau, 0xffffffbu, 0x14u, 0x3f8u, 0x3f9u, 0xffau, 0x1ff9u, 0x15u, 0xf8u, 0x7fau, 0x3fau, 0x3fbu, 0xf9u, 0x7fbu, 0xfau, 0x16u, 0x17u, 0x18u, 0x0u, 0x1u, 0x2u, 0x19u, 0x1au, 0x1bu, 0x1cu, 0x1du, 0x1eu, 0x1fu, 0x5cu, 0xfbu, 0x7ffcu, 0x20u, 0xffbu, 0x3fcu, 0x1ffau, 0x21u, 0x5du, 0x5eu, 0x5fu, 0x60u, 0x61u, 0x62u, 0x63u, 0x64u, 0x65u, 0x66u, 0x67u, 0x68u, 0x69u, 0x6au, 0x6bu, 0x6cu, 0x6du, 0x6eu, 0x6fu, 0x70u, 0x71u, 0x72u, 0xfcu, 0x73u, 0xfdu, 0x1ffbu, 0x7fff0u, 0x1ffcu, 0x3ffcu, 0x22u, 0x7ffdu, 0x3u, 0x23u, 0x4u, 0x24u, 0x5u, 0x25u, 0x26u, 0x27u, 0x6u, 0x74u, 0x75u, 0x28u, 0x29u, 0x2au, 0x7u, 0x2bu, 0x76u, 0x2cu, 0x8u, 0x9u, 0x2du, 0x77u, 0x78u, 0x79u, 0x7au, 0x7bu, 0x7ffeu, 0x7fcu, 0x3ffdu, 0x1ffdu, 0xffffffcu, 0xfffe6u, 0x3fffd2u, 0xfffe7u, 0xfffe8u, 0x3fffd3u, 0x3fffd4u, 0x3fffd5u, 0x7fffd9u, 0x3fffd6u, 0x7fffdau, 0x7fffdbu, 0x7fffdcu, 0x7fffddu, 0x7fffdeu, 0xffffebu, 0x7fffdfu, 0xffffecu, 0xffffedu, 0x3fffd7u, 0x7fffe0u, 0xffffeeu, 0x7fffe1u, 0x7fffe2u, 0x7fffe3u, 0x7fffe4u, 0x1fffdcu, 0x3fffd8u, 0x7fffe5u, 0x3fffd9u, 0x7fffe6u, 0x7fffe7u, 0xffffefu, 0x3fffdau, 0x1fffddu, 0xfffe9u, 0x3fffdbu, 0x3fffdcu, 0x7fffe8u, 0x7fffe9u, 0x1fffdeu, 0x7fffeau, 0x3fffddu, 0x3fffdeu, 0xfffff0u, 0x1fffdfu, 0x3fffdfu, 0x7fffebu, 0x7fffecu, 0x1fffe0u, 0x1fffe1u, 0x3fffe0u, 0x1fffe2u, 0x7fffedu, 0x3fffe1u, 0x7fffeeu, 0x7fffefu, 0xfffeau, 0x3fffe2u, 0x3fffe3u, 0x3fffe4u, 0x7ffff0u, 0x3fffe5u, 0x3fffe6u, 0x7ffff1u, 0x3ffffe0u, 0x3ffffe1u, 0xfffebu, 0x7fff1u, 0x3fffe7u, 0x7ffff2u, 0x3fffe8u, 0x1ffffecu, 0x3ffffe2u, 0x3ffffe3u, 0x3ffffe4u, 0x7ffffdeu, 0x7ffffdfu, 0x3ffffe5u, 0xfffff1u, 0x1ffffedu, 0x7fff2u, 0x1fffe3u, 0x3ffffe6u, 0x7ffffe0u, 0x7ffffe1u, 0x3ffffe7u, 0x7ffffe2u, 0xfffff2u, 0x1fffe4u, 0x1fffe5u, 0x3ffffe8u, 0x3ffffe9u, 0xffffffdu, 0x7ffffe3u, 0x7ffffe4u, 0x7ffffe5u, 0xfffecu, 0xfffff3u, 0xfffedu, 0x1fffe6u, 0x3fffe9u, 0x1fffe7u, 0x1fffe8u, 0x7ffff3u, 0x3fffeau, 0x3fffebu, 0x1ffffeeu, 0x1ffffefu, 0xfffff4u, 0xfffff5u, 0x3ffffeau, 0x7ffff4u, 0x3ffffebu, 0x7ffffe6u, 0x3ffffecu, 0x3ffffedu, 0x7ffffe7u, 0x7ffffe8u, 0x7ffffe9u, 0x7ffffeau, 0x7ffffebu, 0xffffffeu, 0x7ffffecu, 0x7ffffedu, 0x7ffffeeu, 0x7ffffefu, 0x7fffff0u, 0x3ffffeeu, 0x3fffffffu
};
static const u8 H2_HUFF_LEN[257] = {
    13, 23, 28, 28, 28, 28, 28, 28, 28, 24, 30, 28, 28, 30, 28, 28, 28, 28, 28, 28, 28, 28, 30, 28, 28, 28, 28, 28, 28, 28, 28, 28, 6, 10, 10, 12, 13, 6, 8, 11, 10, 10, 8, 11, 8, 6, 6, 6, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 7, 8, 15, 6, 12, 10, 13, 6, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 8, 7, 8, 13, 19, 13, 14, 6, 15, 5, 6, 5, 6, 5, 6, 6, 6, 5, 7, 7, 6, 6, 6, 5, 6, 7, 6, 5, 5, 6, 7, 7, 7, 7, 7, 15, 11, 14, 13, 28, 20, 22, 20, 20, 22, 22, 22, 23, 22, 23, 23, 23, 23, 23, 24, 23, 24, 24, 22, 23, 24, 23, 23, 23, 23, 21, 22, 23, 22, 23, 23, 24, 22, 21, 20, 22, 22, 23, 23, 21, 23, 22, 22, 24, 21, 22, 23, 23, 21, 21, 22, 21, 23, 22, 23, 23, 20, 22, 22, 22, 23, 22, 22, 23, 26, 26, 20, 19, 22, 23, 22, 25, 26, 26, 26, 27, 27, 26, 24, 25, 19, 21, 26, 27, 27, 26, 27, 24, 21, 21, 26, 26, 28, 27, 27, 27, 20, 24, 20, 21, 22, 21, 21, 23, 22, 22, 25, 25, 24, 24, 26, 23, 26, 27, 26, 26, 27, 27, 27, 27, 27, 28, 27, 27, 27, 27, 27, 26, 30
};

#define H2_DYN_MAX 64
#define H2_HDR_MAX 32
#define H2_HDR_NAME 64
#define H2_HDR_VAL 256
struct h2_dyn_ent { char name[H2_HDR_NAME]; char val[H2_HDR_VAL]; u32 size; };
struct h2_decoder { struct h2_dyn_ent dyn[H2_DYN_MAX]; int n; u32 size; u32 max_size; };
struct h2_header { char name[H2_HDR_NAME]; char val[H2_HDR_VAL]; };
struct h2_conn {
    u8 inbuf[65536]; u32 in_len;
    u8 payload[32768]; u32 payload_len;
    u8 hdrbuf[16384]; u32 hdr_len;
    int pending_hdr; u32 pending_sid; u8 pending_flags; int pending_push; u32 pending_promised;
    struct h2_decoder dec;
    u32 peer_max_frame, peer_stream_window, peer_conn_window;
    int got_settings;
    u32 resp_len; u8 resp[8192];
    int status, final_headers, stream1_done, failed;
};
static void h2_put_be32(u8 *p, u32 v) {
    p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v;
}
static u32 h2_get_be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}
static int h2_put_str(u8 *p, int *o, const char *s) {
    int n = 0; while (s[n] && o && *o + 2 + n < 1024) n++;
    if (n >= 127) return -1;
    p[(*o)++] = (u8)n;
    for (int i = 0; i < n; i++) p[(*o)++] = (u8)s[i];
    return 0;
}
static void h2_frame_hdr(u8 *h, u32 len, u8 type, u8 flags, u32 sid) {
    h[0] = (u8)(len >> 16); h[1] = (u8)(len >> 8); h[2] = (u8)len;
    h[3] = type; h[4] = flags;
    h[5] = (u8)(sid >> 24); h[6] = (u8)(sid >> 16); h[7] = (u8)(sid >> 8); h[8] = (u8)sid;
}
static int h2_send_frame(u8 type, u8 flags, u32 sid, const u8 *pl, u32 len) {
    static u8 buf[32768 + 9];
    if (len > 32768) return -1;
    h2_frame_hdr(buf, len, type, flags, sid);
    for (u32 i = 0; i < len; i++) buf[9 + i] = pl[i];
    return tls_write_app(23, buf, 9 + len);
}
static int h2_dyn_lookup(struct h2_decoder *d, u32 idx, const char **name, const char **val) {
    if (idx == 0) return -1;
    if (idx <= 61) { *name = H2_ST_NAME[idx]; *val = H2_ST_VAL[idx]; return 0; }
    u32 di = idx - 62;
    if (di >= (u32)d->n) return -1;
    *name = d->dyn[di].name; *val = d->dyn[di].val;
    return 0;
}
static void h2_dyn_evict_last(struct h2_decoder *d) {
    if (d->n <= 0) return;
    d->n--;
    if (d->size >= d->dyn[d->n].size) d->size -= d->dyn[d->n].size;
    else d->size = 0;
}
static void h2_dyn_add(struct h2_decoder *d, const char *name, const char *val) {
    u32 sz = (u32)strlen(name) + (u32)strlen(val) + 32u;
    if (sz > d->max_size) { d->n = 0; d->size = 0; return; }
    while (d->n > 0 && d->size + sz > d->max_size) h2_dyn_evict_last(d);
    if (d->n >= H2_DYN_MAX) h2_dyn_evict_last(d);
    for (int i = d->n; i > 0; i--) d->dyn[i] = d->dyn[i - 1];
    u32 nl = (u32)strlen(name); if (nl >= H2_HDR_NAME) nl = H2_HDR_NAME - 1;
    u32 vl = (u32)strlen(val); if (vl >= H2_HDR_VAL) vl = H2_HDR_VAL - 1;
    for (u32 i = 0; i < nl; i++) d->dyn[0].name[i] = name[i];
    d->dyn[0].name[nl] = 0;
    for (u32 i = 0; i < vl; i++) d->dyn[0].val[i] = val[i];
    d->dyn[0].val[vl] = 0;
    d->dyn[0].size = sz;
    d->n++;
    d->size += sz;
}
static int h2_huff_decode(const u8 *in, u32 len, char *out, u32 cap) {
    u32 code = 0, bits = 0, o = 0;
    for (u32 k = 0; k < len; k++) {
        for (int bi = 7; bi >= 0; bi--) {
            code = (code << 1) | ((in[k] >> bi) & 1u); bits++;
            int sym = -1;
            for (int s = 0; s < 257; s++) {
                if (H2_HUFF_LEN[s] == bits && H2_HUFF_CODE[s] == code) { sym = s; break; }
            }
            if (sym >= 0) {
                if (sym == 256) return -1;
                if (o + 1 >= cap) return -1;
                out[o++] = (char)sym; code = 0; bits = 0;
            } else if (bits >= 30) return -1;
        }
    }
    if (bits > 7) return -1;
    if (bits > 0 && code != ((1u << bits) - 1u)) return -1;
    out[o] = 0;
    return 0;
}
static int h2_read_int_after(const u8 *b, u32 n, u32 *pos, u8 first,
                             u8 prefix_bits, u32 *out) {
    u32 maxv = (1u << prefix_bits) - 1u;
    u64 acc = first & maxv;
    if (acc < maxv) { *out = (u32)acc; return 0; }
    int shift = 0;
    for (;;) {
        if (*pos >= n) return -1;
        u8 x = b[(*pos)++];
        acc += (u64)(x & 0x7fu) << shift;
        if (acc > 0xffffffffULL) return -1;
        if (!(x & 0x80u)) break;
        shift += 7;
        if (shift > 28) return -1;
    }
    *out = (u32)acc;
    return 0;
}
static int h2_read_string(const u8 *b, u32 n, u32 *pos, char *out, u32 cap) {
    if (*pos >= n) return -1;
    u8 first = b[*pos]; u8 huff = first & 0x80u;
    (*pos)++;
    u32 len = 0;
    if (h2_read_int_after(b, n, pos, first, 7, &len) != 0) return -1;
    if (len > n - *pos) return -1;
    if (huff) {
        if (h2_huff_decode(b + *pos, len, out, cap) != 0) return -1;
    } else {
        u32 c = len; if (c >= cap) c = cap - 1;
        for (u32 i = 0; i < c; i++) out[i] = (char)b[*pos + i];
        out[c] = 0;
    }
    *pos += len;
    return 0;
}
static int h2_hpack_decode(struct h2_decoder *d, const u8 *b, u32 n,
                           struct h2_header *out, int maxh, int *outn) {
    u32 pos = 0; int count = 0;
    while (pos < n) {
        u8 first = b[pos++];
        if (first & 0x80u) {
            u32 idx = 0;
            if (h2_read_int_after(b, n, &pos, first, 7, &idx) != 0) return -1;
            const char *nm = 0, *vl = 0;
            if (h2_dyn_lookup(d, idx, &nm, &vl) != 0) return -1;
            if (count < maxh && out) {
                u32 ln = (u32)strlen(nm); if (ln >= H2_HDR_NAME) ln = H2_HDR_NAME - 1;
                u32 lv = (u32)strlen(vl); if (lv >= H2_HDR_VAL) lv = H2_HDR_VAL - 1;
                for (u32 i = 0; i < ln; i++) out[count].name[i] = nm[i];
                out[count].name[ln] = 0;
                for (u32 i = 0; i < lv; i++) out[count].val[i] = vl[i];
                out[count].val[lv] = 0;
                count++;
            }
        } else if ((first & 0xc0u) == 0x40u) {
            u32 idx = 0;
            if (h2_read_int_after(b, n, &pos, first, 6, &idx) != 0) return -1;
            char name[H2_HDR_NAME], val[H2_HDR_VAL];
            if (idx == 0) {
                if (h2_read_string(b, n, &pos, name, sizeof(name)) != 0) return -1;
            } else {
                const char *nm = 0, *vl = 0;
                if (h2_dyn_lookup(d, idx, &nm, &vl) != 0) return -1;
                u32 l = (u32)strlen(nm); if (l >= sizeof(name)) l = sizeof(name) - 1;
                for (u32 i = 0; i < l; i++) name[i] = nm[i];
                name[l] = 0;
            }
            if (h2_read_string(b, n, &pos, val, sizeof(val)) != 0) return -1;
            h2_dyn_add(d, name, val);
            if (count < maxh && out) {
                u32 ln = (u32)strlen(name); if (ln >= H2_HDR_NAME) ln = H2_HDR_NAME - 1;
                u32 lv = (u32)strlen(val); if (lv >= H2_HDR_VAL) lv = H2_HDR_VAL - 1;
                for (u32 i = 0; i < ln; i++) out[count].name[i] = name[i];
                out[count].name[ln] = 0;
                for (u32 i = 0; i < lv; i++) out[count].val[i] = val[i];
                out[count].val[lv] = 0;
                count++;
            }
        } else if ((first & 0xe0u) == 0x20u) {
            u32 ns = 0;
            if (h2_read_int_after(b, n, &pos, first, 5, &ns) != 0) return -1;
            if (ns > 65536u) return -1;
            d->max_size = ns;
            while (d->n > 0 && d->size > d->max_size) h2_dyn_evict_last(d);
        } else {
            u32 idx = 0;
            if (h2_read_int_after(b, n, &pos, first, 4, &idx) != 0) return -1;
            char name[H2_HDR_NAME], val[H2_HDR_VAL];
            if (idx == 0) {
                if (h2_read_string(b, n, &pos, name, sizeof(name)) != 0) return -1;
            } else {
                const char *nm = 0, *vl = 0;
                if (h2_dyn_lookup(d, idx, &nm, &vl) != 0) return -1;
                u32 l = (u32)strlen(nm); if (l >= sizeof(name)) l = sizeof(name) - 1;
                for (u32 i = 0; i < l; i++) name[i] = nm[i];
                name[l] = 0;
            }
            if (h2_read_string(b, n, &pos, val, sizeof(val)) != 0) return -1;
            if (count < maxh && out) {
                u32 ln = (u32)strlen(name); if (ln >= H2_HDR_NAME) ln = H2_HDR_NAME - 1;
                u32 lv = (u32)strlen(val); if (lv >= H2_HDR_VAL) lv = H2_HDR_VAL - 1;
                for (u32 i = 0; i < ln; i++) out[count].name[i] = name[i];
                out[count].name[ln] = 0;
                for (u32 i = 0; i < lv; i++) out[count].val[i] = val[i];
                out[count].val[lv] = 0;
                count++;
            }
        }
    }
    if (outn) *outn = count;
    return 0;
}
static int tls_read_app_one(u8 *out, u32 cap, u32 *outlen) {
    struct tls_conn *tc = &g_tls_last;
    *outlen = 0;
    if (tc->is13) {
        static u8 dec[16400];
        for (;;) {
            u8 inner = 0; u32 dn = 0;
            int rr = tls13_record_recv(tc->fd, tc->skey, tc->siv13, tc->sseq,
                                       tc->cipher, &inner, dec, sizeof(dec), &dn);
            if (rr != 0) return -1;
            tc->sseq++;
            if (inner == 21) return -1;
            if (inner == 22) {
                if (tls13_handle_hs_record(tc, dec, dn) != 0) return -1;
                continue;
            }
            if (inner == 23) {
                u32 n = dn; if (n > cap) n = cap;
                for (u32 i = 0; i < n; i++) out[i] = dec[i];
                *outlen = n; return 0;
            }
        }
    }
    for (;;) {
        u32 keylen = (tc->cipher == 2 || tc->cipher == 1) ? 32u : 16u;
        u8 rt = 0; u8 rb[16400];
        int rn = tls_record_recv(tc->fd, &rt, rb, sizeof(rb));
        if (rn < 0) return -1;
        if (rt == 21) return -1;
        if (rt != 23) continue;
        u8 aad[13], nonce[12], tag[16], dec[16384];
        u32 ctlen; int drc;
        for (int i = 0; i < 8; i++) aad[i] = (u8)(tc->sseq >> (56 - i * 8));
        aad[8] = 23; aad[9] = 3; aad[10] = 3;
        if (tc->cipher == 1) {
            if (rn < 17) return -1;
            ctlen = (u32)rn - 16;
            aad[11] = (u8)(ctlen >> 8); aad[12] = (u8)ctlen;
            for (int i = 0; i < 12; i++) nonce[i] = tc->siv[i];
            for (int i = 0; i < 8; i++) nonce[4 + i] ^= (u8)(tc->sseq >> (56 - i * 8));
            for (int i = 0; i < 16; i++) tag[i] = rb[ctlen + i];
            drc = chacha20_poly1305_decrypt(tc->skey, nonce, aad, 13, rb, ctlen, tag, dec);
        } else {
            if (rn < 24) return -1;
            ctlen = (u32)rn - 8 - 16;
            aad[11] = (u8)(ctlen >> 8); aad[12] = (u8)ctlen;
            for (int i = 0; i < 4; i++) nonce[i] = tc->siv[i];
            for (int i = 0; i < 8; i++) nonce[4 + i] = rb[i];
            for (int i = 0; i < 16; i++) tag[i] = rb[8 + ctlen + i];
            drc = gcm_decrypt_n(tc->skey, keylen, nonce, aad, 13, rb + 8, ctlen, tag, dec);
        }
        if (drc != 0) return -1;
        tc->sseq++;
        u32 n = ctlen; if (n > cap) n = cap;
        for (u32 i = 0; i < n; i++) out[i] = dec[i];
        *outlen = n; return 0;
    }
}
static int h2_conn_fill(struct h2_conn *c) {
    u8 tmp[8192]; u32 n = 0;
    if (tls_read_app_one(tmp, sizeof(tmp), &n) != 0 || n == 0) return -1;
    if (c->in_len + n > sizeof(c->inbuf)) return -1;
    for (u32 i = 0; i < n; i++) c->inbuf[c->in_len + i] = tmp[i];
    c->in_len += n;
    return 0;
}
static int h2_read_frame(struct h2_conn *c, u8 *type, u8 *flags, u32 *sid,
                         u8 **pl, u32 *plen) {
    while (c->in_len < 9) if (h2_conn_fill(c) != 0) return -1;
    u32 len = ((u32)c->inbuf[0] << 16) | ((u32)c->inbuf[1] << 8) | c->inbuf[2];
    if (len > sizeof(c->payload)) return -1;
    while (c->in_len < 9 + len) if (h2_conn_fill(c) != 0) return -1;
    *type = c->inbuf[3]; *flags = c->inbuf[4];
    *sid = h2_get_be32(c->inbuf + 5) & 0x7fffffffu;
    for (u32 i = 0; i < len; i++) c->payload[i] = c->inbuf[9 + i];
    *pl = c->payload; *plen = len; c->payload_len = len;
    u32 used = 9 + len;
    for (u32 i = used; i < c->in_len; i++) c->inbuf[i - used] = c->inbuf[i];
    c->in_len -= used;
    return 0;
}
static int h2_decode_headers(struct h2_conn *c, u32 sid, u8 flags, int is_push) {
    struct h2_header hs[H2_HDR_MAX];
    int nh = 0;
    if (h2_hpack_decode(&c->dec, c->hdrbuf, c->hdr_len, hs, H2_HDR_MAX, &nh) != 0)
        return -1;
    if (is_push) return 0;
    int code = 0, seen = 0;
    for (int i = 0; i < nh; i++) {
        if (strcmp(hs[i].name, ":status") == 0) {
            code = 0;
            for (u32 k = 0; hs[i].val[k]; k++) {
                if (hs[i].val[k] < '0' || hs[i].val[k] > '9') break;
                code = code * 10 + (hs[i].val[k] - '0');
            }
            seen = 1; break;
        }
    }
    if (sid == 1) {
        if (seen) {
            if (!(code >= 100 && code < 200)) {
                c->status = code; c->final_headers = 1;
                if (flags & 0x1u) c->stream1_done = 1;
            }
        } else if (flags & 0x1u) {
            c->stream1_done = 1;
        }
    }
    return 0;
}
static int h2_handle_frame(struct h2_conn *c) {
    u8 typ = 0, flags = 0; u32 sid = 0, len = 0; u8 *pl = 0;
    if (h2_read_frame(c, &typ, &flags, &sid, &pl, &len) != 0) return -1;
    if (typ == 0) { /* DATA */
        u32 off = 0, dlen = len;
        if (flags & 0x8u) {
            if (len < 1) return -1;
            u32 pad = pl[0]; off = 1;
            if (pad > len - off) return -1;
            dlen = len - off - pad;
        }
        if (sid == 1) {
            for (u32 i = 0; i < dlen && c->resp_len < sizeof(c->resp); i++)
                c->resp[c->resp_len++] = pl[off + i];
        }
        if (len > 0) {
            u8 wu[4]; h2_put_be32(wu, len);
            (void)h2_send_frame(8, 0, 0, wu, 4);
            if (sid) (void)h2_send_frame(8, 0, sid, wu, 4);
        }
        if (sid == 1 && (flags & 0x1u)) c->stream1_done = 1;
    } else if (typ == 1 || typ == 5) { /* HEADERS / PUSH_PROMISE */
        if (c->pending_hdr) return -1;
        u32 off = 0, pad = 0, promised = 0;
        if (flags & 0x8u) {
            if (len < 1) return -1;
            pad = pl[off++];
            if (pad > len - off) return -1;
        }
        if (typ == 5) {
            if (off + 4 > len - pad) return -1;
            promised = h2_get_be32(pl + off); off += 4;
        } else if (flags & 0x20u) {
            if (off + 5 > len - pad) return -1;
            off += 5;
        }
        if (off > len - pad) return -1;
        u32 frag = len - off - pad;
        if (frag > sizeof(c->hdrbuf)) return -1;
        for (u32 i = 0; i < frag; i++) c->hdrbuf[i] = pl[off + i];
        c->hdr_len = frag;
        if (flags & 0x4u) {
            if (h2_decode_headers(c, sid, flags, typ == 5) != 0) return -1;
            c->hdr_len = 0;
        } else {
            c->pending_hdr = 1; c->pending_sid = sid; c->pending_flags = flags;
            c->pending_push = (typ == 5); c->pending_promised = promised;
        }
    } else if (typ == 9) { /* CONTINUATION */
        if (!c->pending_hdr || sid != c->pending_sid) return -1;
        if (c->hdr_len + len > sizeof(c->hdrbuf)) return -1;
        for (u32 i = 0; i < len; i++) c->hdrbuf[c->hdr_len + i] = pl[i];
        c->hdr_len += len;
        if (flags & 0x4u) {
            u8 pf = c->pending_flags; int pp = c->pending_push;
            c->pending_hdr = 0; c->pending_sid = 0;
            if (h2_decode_headers(c, sid, pf, pp) != 0) return -1;
            c->hdr_len = 0;
        }
    } else if (typ == 4) { /* SETTINGS */
        if (!(flags & 0x1u)) {
            if (len % 6 != 0) return -1;
            for (u32 i = 0; i < len; i += 6) {
                u16 id = (u16)(((u16)pl[i] << 8) | pl[i + 1]);
                u32 v = h2_get_be32(pl + i + 2);
                if (id == 4) c->peer_stream_window = v;
                else if (id == 5) {
                    if (v < 16384u || v > 16777215u) return -1;
                    c->peer_max_frame = v;
                }
            }
            if (h2_send_frame(4, 1, 0, 0, 0) != 0) return -1;
            c->got_settings = 1;
        }
    } else if (typ == 6) { /* PING */
        if (!(flags & 0x1u)) {
            if (len != 8) return -1;
            if (h2_send_frame(6, 1, 0, pl, 8) != 0) return -1;
        }
    } else if (typ == 8) { /* WINDOW_UPDATE */
        if (len != 4) return -1;
        u32 inc = h2_get_be32(pl) & 0x7fffffffu;
        if (sid == 0) c->peer_conn_window += inc;
        else if (sid == 1) c->peer_stream_window += inc;
    } else if (typ == 3) { /* RST_STREAM */
        if (sid == 1) return -1;
    } else if (typ == 7) { /* GOAWAY */
        if (len >= 8) {
            u32 last = h2_get_be32(pl) & 0x7fffffffu;
            if (last < 1) return -1;
        }
    }
    return 0;
}
static int https_h2_exchange(int fd, const char *host, u16 port,
                             const char *method, const char *path,
                             const char *body, u32 bodylen,
                             const char *const *headers, int nheaders,
                             char *out, u32 cap, u32 *outlen, int *status) {
    (void)fd;
    if (!method || !method[0]) method = "GET";
    static struct h2_conn hc;
    for (u32 i = 0; i < sizeof(hc); i++) ((u8 *)&hc)[i] = 0;
    hc.peer_max_frame = 16384;
    hc.peer_stream_window = 65535;
    hc.peer_conn_window = 65535;
    hc.dec.max_size = 4096;
    hc.status = 0;
    u8 hp[1024]; int ho = 0;
    if (strcmp(method, "GET") == 0) hp[ho++] = 0x82;
    else if (strcmp(method, "POST") == 0) hp[ho++] = 0x83;
    else { hp[ho++] = 0x02; if (h2_put_str(hp, &ho, method) != 0) return -6; }
    hp[ho++] = 0x87;
    if (strcmp(path, "/") == 0) hp[ho++] = 0x84;
    else { hp[ho++] = 0x04; if (h2_put_str(hp, &ho, path) != 0) return -6; }
    hp[ho++] = 0x01;
    char auth[96];
    snprintf(auth, sizeof(auth), (port == 443) ? "%s" : "%s:%u", host, (u32)port);
    if (h2_put_str(hp, &ho, auth) != 0) return -6;
    for (int h = 0; h < nheaders && h < 8; h++) {
        const char *hl = headers ? headers[h] : 0;
        if (!hl || !hl[0]) continue;
        char nm[64], val[160]; int ni = 0, vi = 0;
        for (; hl[ni] && hl[ni] != ':' && ni < 63; ni++) {
            char cc = hl[ni];
            if (cc >= 'A' && cc <= 'Z') cc = (char)(cc + 32);
            nm[ni] = cc;
        }
        nm[ni] = 0;
        if (hl[ni] == ':') ni++;
        while (hl[ni] == ' ' || hl[ni] == '\t') ni++;
        for (; hl[ni] && vi < 159; ni++) val[vi++] = hl[ni];
        val[vi] = 0;
        if (!nm[0]) continue;
        hp[ho++] = 0x00;
        if (h2_put_str(hp, &ho, nm) != 0 || h2_put_str(hp, &ho, val) != 0) return -6;
    }
    if (body && bodylen > 0) {
        char cl[24]; snprintf(cl, sizeof(cl), "%u", bodylen);
        hp[ho++] = 0x00;
        if (h2_put_str(hp, &ho, "content-length") != 0 ||
            h2_put_str(hp, &ho, cl) != 0) return -6;
    }
    static u8 obuf[4096];
    int oo = 0;
    const char *preface = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
    for (int i = 0; i < 24; i++) obuf[oo++] = (u8)preface[i];
    h2_frame_hdr(obuf + oo, 0, 4, 0, 0); oo += 9;
    if (tls_write_app(23, obuf, (u32)oo) != 0) return -7;
    while (!hc.got_settings) {
        if (h2_handle_frame(&hc) != 0) return -9;
    }
    u8 hflags = (u8)(0x04u | ((body && bodylen) ? 0 : 0x01u));
    if (h2_send_frame(1, hflags, 1, hp, (u32)ho) != 0) return -7;
    u32 sent = 0;
    while (body && bodylen > 0 && sent < bodylen && !hc.stream1_done) {
        while (hc.peer_stream_window == 0 || hc.peer_conn_window == 0) {
            if (h2_handle_frame(&hc) != 0) return -10;
            if (hc.stream1_done) break;
        }
        if (hc.stream1_done) break;
        u32 chunk = bodylen - sent;
        if (chunk > hc.peer_max_frame) chunk = hc.peer_max_frame;
        if (chunk > hc.peer_stream_window) chunk = hc.peer_stream_window;
        if (chunk > hc.peer_conn_window) chunk = hc.peer_conn_window;
        if (chunk == 0) continue;
        u8 flags = (sent + chunk == bodylen) ? 0x1u : 0u;
        if (h2_send_frame(0, flags, 1, (const u8 *)body + sent, chunk) != 0)
            return -11;
        sent += chunk;
        hc.peer_stream_window -= chunk;
        hc.peer_conn_window -= chunk;
    }
    while (!hc.stream1_done) {
        if (h2_handle_frame(&hc) != 0) return -12;
    }
    int st = hc.status ? hc.status : 200;
    char hdr[180];
    int hl = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d OK\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
        st, hc.resp_len);
    if (hl < 0 || (u32)hl + hc.resp_len >= cap) return -8;
    for (int i = 0; i < hl; i++) out[i] = hdr[i];
    for (u32 i = 0; i < hc.resp_len; i++) out[hl + i] = (char)hc.resp[i];
    out[hl + hc.resp_len] = 0;
    if (outlen) *outlen = (u32)hl + hc.resp_len;
    if (status) *status = st;
    return 0;
}

/* Faz 4.19: HTTP cerez deposu (Set-Cookie + Netscape cookie jar). */
#define HTTPS_MAX_COOKIES 32
struct https_cookie {
    char domain[64], path[64], name[40], value[96];
    int secure, literal;
};
static struct https_cookie g_cookies[HTTPS_MAX_COOKIES];
static int g_ncookies;
static void https_copy_lower(char *d, u32 cap, const char *s, u32 n) {
    if (n >= cap) n = cap - 1;
    for (u32 i = 0; i < n; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        d[i] = c;
    }
    d[n] = 0;
}
static void https_cookie_clear(void) { g_ncookies = 0; }
static void https_cookie_delete(const char *domain, const char *name) {
    for (int i = 0; i < g_ncookies; ) {
        if (strcmp(g_cookies[i].name, name) == 0 &&
            (domain[0] == 0 || strcmp(g_cookies[i].domain, domain) == 0)) {
            for (int j = i; j + 1 < g_ncookies; j++) g_cookies[j] = g_cookies[j + 1];
            g_ncookies--;
        } else i++;
    }
}
static void https_cookie_add_raw(const char *domain, const char *path,
                                 const char *name, const char *value, int secure) {
    if (!name || !name[0] || strlen(name) >= sizeof(g_cookies[0].name)) return;
    if (!value || strlen(value) >= sizeof(g_cookies[0].value)) return;
    char dom[64];
    const char *dp = domain ? domain : "";
    if (dp[0] == '.') dp++;
    https_copy_lower(dom, sizeof(dom), dp, (u32)strlen(dp));
    if (strlen(dom) >= sizeof(g_cookies[0].domain)) return;
    char pc[64];
    const char *pp = (path && path[0]) ? path : "/";
    if (strlen(pp) >= sizeof(pc)) return;
    strcpy(pc, pp);
    for (int i = 0; i < g_ncookies; i++) {
        struct https_cookie *c = &g_cookies[i];
        if (strcmp(c->name, name) == 0 && strcmp(c->domain, dom) == 0 &&
            strcmp(c->path, pc) == 0) {
            strcpy(c->value, value); c->secure = secure;
            c->literal = (dom[0] == 0); return;
        }
    }
    if (g_ncookies >= HTTPS_MAX_COOKIES) return;
    struct https_cookie *c = &g_cookies[g_ncookies++];
    strcpy(c->domain, dom); strcpy(c->path, pc);
    strcpy(c->name, name); strcpy(c->value, value);
    c->secure = secure; c->literal = (dom[0] == 0);
}
static void https_cookie_store(const char *host, const char *reqpath,
                               const char *val, u32 vlen) {
    u32 p = 0;
    while (p < vlen && (val[p] == ' ' || val[p] == '\t')) p++;
    u32 eq = p;
    while (eq < vlen && val[eq] != ';' && val[eq] != '=') eq++;
    if (eq >= vlen || val[eq] != '=') return;
    u32 nl = eq - p;
    if (nl == 0 || nl >= sizeof(g_cookies[0].name)) return;
    char name[40];
    for (u32 i = 0; i < nl; i++) name[i] = val[p + i];
    name[nl] = 0;
    u32 vs = eq + 1, ve = vs;
    while (ve < vlen && val[ve] != ';') ve++;
    while (ve > vs && (val[ve-1] == ' ' || val[ve-1] == '\t')) ve--;
    while (vs < ve && (val[vs] == ' ' || val[vs] == '\t')) vs++;
    if (ve - vs >= sizeof(g_cookies[0].value)) return;
    char value[96];
    for (u32 i = 0; i < ve - vs; i++) value[i] = val[vs + i];
    value[ve - vs] = 0;
    char domain[64];
    https_copy_lower(domain, sizeof(domain), host, (u32)strlen(host));
    char path[64]; path[0] = '/'; path[1] = 0;
    if (reqpath && reqpath[0] == '/') {
        u32 last = 0;
        for (u32 i = 0; reqpath[i]; i++) if (reqpath[i] == '/') last = i;
        if (last > 0 && last < sizeof(path) - 1) {
            for (u32 i = 0; i <= last; i++) path[i] = reqpath[i];
            path[last + 1] = 0;
        }
    }
    int secure = 0, del = 0;
    u32 a = ve;
    while (a < vlen) {
        while (a < vlen && (val[a] == ';' || val[a] == ' ' || val[a] == '\t')) a++;
        u32 e = a;
        while (e < vlen && val[e] != ';') e++;
        u32 al = e - a;
        if (al > 0) {
            if (ci_prefix(val + a, "Path=") && al > 5) {
                u32 n = al - 5; if (n >= sizeof(path)) n = sizeof(path) - 1;
                for (u32 i = 0; i < n; i++) path[i] = val[a + 5 + i];
                path[n] = 0;
            } else if (ci_prefix(val + a, "Domain=") && al > 7) {
                const char *dp = val + a + 7; u32 dn = al - 7;
                while (dn && *dp == '.') { dp++; dn--; }
                https_copy_lower(domain, sizeof(domain), dp, dn);
            } else if (al >= 6 && ci_prefix(val + a, "Secure")) {
                secure = 1;
            } else if (ci_prefix(val + a, "Max-Age=") && al > 8) {
                const char *mp = val + a + 8; u32 mn = al - 8;
                int neg = 0; u32 mi = 0;
                if (mi < mn && mp[mi] == '-') { neg = 1; mi++; }
                u32 mv = 0; int any = 0;
                while (mi < mn && mp[mi] >= '0' && mp[mi] <= '9') {
                    mv = mv * 10u + (u32)(mp[mi] - '0'); mi++; any = 1;
                }
                if (any && (neg || mv == 0)) del = 1;
            }
        }
        a = (e < vlen) ? e + 1 : e;
    }
    if (del) { https_cookie_delete(domain, name); return; }
    https_cookie_add_raw(domain, path, name, value, secure);
}
static void https_cookie_from_response(const char *resp, u32 len,
                                       const char *host, const char *reqpath) {
    u32 i = 0;
    while (i < len && resp[i] != '\n') i++;
    if (i < len) i++;
    while (i < len) {
        u32 e = i;
        while (e < len && resp[e] != '\n') e++;
        u32 le = e;
        if (le > i && resp[le - 1] == '\r') le--;
        if (le == i) break;
        if (le - i > 11 && ci_prefix(resp + i, "Set-Cookie:")) {
            const char *v = resp + i + 11; u32 vl = le - (i + 11);
            while (vl && (*v == ' ' || *v == '\t')) { v++; vl--; }
            https_cookie_store(host, reqpath, v, vl);
        }
        i = (e < len) ? e + 1 : e;
    }
}
static int https_domain_match(const char *cookie_dom, const char *host) {
    char h[64];
    https_copy_lower(h, sizeof(h), host, (u32)strlen(host));
    if (cookie_dom[0] == 0) return 1;
    if (strcmp(cookie_dom, h) == 0) return 1;
    u32 dl = (u32)strlen(cookie_dom), hl = (u32)strlen(h);
    if (hl > dl && h[hl - dl - 1] == '.' && strcmp(h + hl - dl, cookie_dom) == 0)
        return 1;
    return 0;
}
static int https_cookie_header(const char *host, const char *path,
                               char *out, u32 cap) {
    u32 o = 0; int any = 0;
    for (int i = 0; i < g_ncookies; i++) {
        struct https_cookie *c = &g_cookies[i];
        if (!c->literal) {
            if (!https_domain_match(c->domain, host)) continue;
            if (strcmp(c->path, "/") != 0) {
                u32 pl = (u32)strlen(c->path), ql = (u32)strlen(path);
                if (ql < pl || strncmp(path, c->path, pl) != 0) continue;
                if (ql > pl && path[pl] != '/') continue;
            }
        }
        const char *add = any ? "; " : "Cookie: ";
        for (u32 k = 0; add[k]; k++) { if (o + 1 >= cap) goto done; out[o++] = add[k]; }
        for (u32 k = 0; c->name[k]; k++) { if (o + 1 >= cap) goto done; out[o++] = c->name[k]; }
        if (o + 1 >= cap) goto done;
        out[o++] = '=';
        for (u32 k = 0; c->value[k]; k++) { if (o + 1 >= cap) goto done; out[o++] = c->value[k]; }
        any = 1;
    }
done:
    out[o] = 0;
    return any;
}
static void https_cookie_load(const char *arg) {
    if (!arg || !arg[0]) return;
    int fd = open(arg, O_RDONLY);
    if (fd < 0) {
        /* dosya yoksa "ad=deger" bicimli literal cerez verisi */
        int has_eq = 0, has_sl = 0;
        for (u32 i = 0; arg[i]; i++) {
            if (arg[i] == '=') has_eq = 1;
            if (arg[i] == '/') has_sl = 1;
        }
        if (!has_eq || has_sl) return;
        const char *eq = 0;
        for (u32 i = 0; arg[i]; i++) if (arg[i] == '=') { eq = arg + i; break; }
        if (!eq) return;
        char nm[40], val[96];
        u32 nl = (u32)(eq - arg); if (nl >= sizeof(nm)) return;
        for (u32 i = 0; i < nl; i++) nm[i] = arg[i];
        nm[nl] = 0;
        u32 vl = (u32)strlen(eq + 1); if (vl >= sizeof(val)) return;
        for (u32 i = 0; i < vl; i++) val[i] = eq[1 + i];
        val[vl] = 0;
        https_cookie_add_raw("", "/", nm, val, 0);
        return;
    }
    static char buf[4096];
    u32 got = 0;
    while (got < sizeof(buf) - 1) {
        long r = read(fd, buf + got, (u32)(sizeof(buf) - 1 - got));
        if (r <= 0) break;
        got += (u32)r;
    }
    close(fd);
    buf[got] = 0;
    u32 p = 0;
    while (p < got) {
        u32 e = p;
        while (e < got && buf[e] != '\n') e++;
        u32 le = e;
        if (le > p && buf[le - 1] == '\r') le--;
        if (le > p) {
            const char *line = buf + p; u32 ll = le - p;
            if (ll > 10 && ci_prefix(line, "#HttpOnly_")) { line += 10; ll -= 10; }
            if (line[0] != '#') {
                char fields[7][96]; int nf = 0; u32 start = 0; int ok = 1;
                for (u32 k = 0; k <= ll && ok; k++) {
                    if (k == ll || line[k] == '\t') {
                        if (nf < 7) {
                            u32 n = k - start; if (n > 95) n = 95;
                            for (u32 j = 0; j < n; j++) fields[nf][j] = line[start + j];
                            fields[nf][n] = 0;
                        }
                        nf++; start = k + 1;
                        if (nf > 7) ok = 0;
                    }
                }
                if (ok && nf == 7) {
                    https_cookie_add_raw(fields[0], fields[2], fields[5],
                                         fields[6], ci_prefix(fields[3], "TRUE"));
                } else if (ok && ll > 0) {
                    const char *eq = 0;
                    for (u32 k = 0; k < ll; k++) if (line[k] == '=') { eq = line + k; break; }
                    if (eq) {
                        u32 nl = (u32)(eq - line); u32 vl = ll - nl - 1;
                        if (nl > 0 && nl < 40 && vl < 96) {
                            char nm[40], val[96];
                            for (u32 i = 0; i < nl; i++) nm[i] = line[i];
                            nm[nl] = 0;
                            for (u32 i = 0; i < vl; i++) val[i] = eq[1 + i];
                            val[vl] = 0;
                            https_cookie_add_raw("", "/", nm, val, 0);
                        }
                    }
                }
            }
        }
        p = (e < got) ? e + 1 : e;
    }
}
static int https_cookie_save(const char *path) {
    if (!path || !path[0]) return -1;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    static char buf[1024];
    int n = snprintf(buf, sizeof(buf), "# Netscape HTTP Cookie File\n");
    if (n > 0) write(fd, buf, (u32)n);
    for (int i = 0; i < g_ncookies; i++) {
        struct https_cookie *c = &g_cookies[i];
        if (c->literal || !c->domain[0]) continue;
        n = snprintf(buf, sizeof(buf), "%s\tTRUE\t%s\t%s\t0\t%s\t%s\n",
                     c->domain, c->path, c->secure ? "TRUE" : "FALSE",
                     c->name, c->value);
        if (n > 0) write(fd, buf, (u32)n);
    }
    close(fd);
    return 0;
}

/* Faz 4.19: gzip (RFC 1952) + DEFLATE (RFC 1951) cozucu. */
struct inf_bit { const u8 *in; u32 len; u32 bit; u8 *out; u32 olen; u32 cap; };
struct inf_huff { short count[16]; short sym[288]; };
static int inf_getbit(struct inf_bit *s) {
    if (s->bit >= s->len * 8u) return -1;
    int b = (s->in[s->bit >> 3] >> (s->bit & 7u)) & 1;
    s->bit++;
    return b;
}
static int inf_getbits(struct inf_bit *s, int n) {
    int v = 0;
    for (int i = 0; i < n; i++) {
        int b = inf_getbit(s);
        if (b < 0) return -1;
        v |= b << i;
    }
    return v;
}
static void inf_huff_build(struct inf_huff *h, const u8 *lens, int n) {
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) if (lens[i] < 16) h->count[lens[i]]++;
    h->count[0] = 0;
    short offs[16];
    offs[0] = 0; offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (int i = 0; i < n; i++)
        if (lens[i] && lens[i] < 16) h->sym[offs[lens[i]]++] = (short)i;
}
static int inf_huff_dec(struct inf_bit *s, const struct inf_huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        int b = inf_getbit(s);
        if (b < 0) return -1;
        code |= b;
        int count = h->count[len];
        if (code - count < first) return h->sym[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
    }
    return -1;
}
static int inf_block_body(struct inf_bit *s, const struct inf_huff *lit,
                          const struct inf_huff *dist) {
    static const short LB[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const short LE[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const short DB[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const short DE[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
    for (;;) {
        int sym = inf_huff_dec(s, lit);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (s->olen >= s->cap) return -1;
            s->out[s->olen++] = (u8)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            int li = sym - 257;
            if (li < 0 || li >= 29) return -1;
            int ex = inf_getbits(s, LE[li]);
            if (ex < 0) return -1;
            u32 length = (u32)LB[li] + (u32)ex;
            int ds = inf_huff_dec(s, dist);
            if (ds < 0 || ds >= 30) return -1;
            int de = inf_getbits(s, DE[ds]);
            if (de < 0) return -1;
            u32 d = (u32)DB[ds] + (u32)de;
            if (d == 0 || d > s->olen) return -1;
            for (u32 k = 0; k < length; k++) {
                if (s->olen >= s->cap) return -1;
                s->out[s->olen] = s->out[s->olen - d];
                s->olen++;
            }
        }
    }
}
static int inf_deflate(struct inf_bit *s) {
    int bfinal = 0;
    do {
        bfinal = inf_getbits(s, 1);
        int btype = inf_getbits(s, 2);
        if (bfinal < 0 || btype < 0) return -1;
        if (btype == 0) {
            s->bit = (s->bit + 7u) & ~7u;
            u32 p = s->bit >> 3;
            if (p + 4u > s->len) return -1;
            u32 len = (u32)s->in[p] | ((u32)s->in[p+1] << 8);
            u32 nlen = (u32)s->in[p+2] | ((u32)s->in[p+3] << 8);
            p += 4;
            if ((len ^ 0xffffu) != nlen || p + len > s->len) return -1;
            if (s->olen + len > s->cap) return -1;
            for (u32 k = 0; k < len; k++) s->out[s->olen++] = s->in[p + k];
            s->bit = (p + len) * 8u;
        } else if (btype == 1 || btype == 2) {
            struct inf_huff lit, dist;
            u8 lens[320];
            if (btype == 1) {
                int i = 0;
                for (; i < 144; i++) lens[i] = 8;
                for (; i < 256; i++) lens[i] = 9;
                for (; i < 280; i++) lens[i] = 7;
                for (; i < 288; i++) lens[i] = 8;
                inf_huff_build(&lit, lens, 288);
                for (i = 0; i < 32; i++) lens[i] = 5;
                inf_huff_build(&dist, lens, 32);
            } else {
                int hlit = inf_getbits(s, 5);
                int hdist = inf_getbits(s, 5);
                int hclen = inf_getbits(s, 4);
                if (hlit < 0 || hdist < 0 || hclen < 0) return -1;
                hlit += 257; hdist += 1; hclen += 4;
                if (hlit > 286 || hdist > 30) return -1;
                static const u8 ORD[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
                u8 cl[19];
                for (int i = 0; i < 19; i++) cl[i] = 0;
                for (int i = 0; i < hclen; i++) {
                    int v = inf_getbits(s, 3);
                    if (v < 0) return -1;
                    cl[ORD[i]] = (u8)v;
                }
                struct inf_huff ch;
                inf_huff_build(&ch, cl, 19);
                int total = hlit + hdist, n = 0;
                while (n < total) {
                    int sym = inf_huff_dec(s, &ch);
                    if (sym < 0) return -1;
                    if (sym < 16) {
                        lens[n++] = (u8)sym;
                    } else if (sym == 16) {
                        if (n == 0) return -1;
                        int ex = inf_getbits(s, 2);
                        if (ex < 0) return -1;
                        int rep = 3 + ex;
                        if (n + rep > total) return -1;
                        u8 prev = lens[n - 1];
                        while (rep--) lens[n++] = prev;
                    } else if (sym == 17) {
                        int ex = inf_getbits(s, 3);
                        if (ex < 0) return -1;
                        int rep = 3 + ex;
                        if (n + rep > total) return -1;
                        while (rep--) lens[n++] = 0;
                    } else if (sym == 18) {
                        int ex = inf_getbits(s, 7);
                        if (ex < 0) return -1;
                        int rep = 11 + ex;
                        if (n + rep > total) return -1;
                        while (rep--) lens[n++] = 0;
                    } else return -1;
                }
                inf_huff_build(&lit, lens, hlit);
                inf_huff_build(&dist, lens + hlit, hdist);
            }
            if (inf_block_body(s, &lit, &dist) != 0) return -1;
        } else return -1;
    } while (!bfinal);
    return 0;
}
static u32 https_crc32(const u8 *p, u32 n) {
    u32 c = 0xffffffffu;
    for (u32 i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xedb88320u & (u32)(-(int)(c & 1u)));
    }
    return ~c;
}
int https_gunzip(const u8 *in, u32 inlen, u8 *out, u32 cap, u32 *outlen) {
    if (!in || !out || inlen < 18) return -1;
    if (in[0] != 0x1f || in[1] != 0x8b || in[2] != 8) return -1;
    u8 flg = in[3];
    u32 p = 10;
    if (flg & 4) {
        if (p + 2 > inlen) return -1;
        u32 xl = (u32)in[p] | ((u32)in[p+1] << 8);
        p += 2;
        if (p + xl > inlen) return -1;
        p += xl;
    }
    if (flg & 8) {
        while (p < inlen && in[p]) p++;
        if (p >= inlen) return -1;
        p++;
    }
    if (flg & 16) {
        while (p < inlen && in[p]) p++;
        if (p >= inlen) return -1;
        p++;
    }
    if (flg & 2) {
        if (p + 2 > inlen) return -1;
        p += 2;
    }
    if (p >= inlen) return -1;
    struct inf_bit s;
    s.in = in + p; s.len = inlen - p; s.bit = 0;
    s.out = out; s.olen = 0; s.cap = cap;
    if (inf_deflate(&s) != 0) return -2;
    u32 used = p + ((s.bit + 7u) >> 3);
    if (used + 8u > inlen) return -3;
    u32 crc = (u32)in[used] | ((u32)in[used+1] << 8) |
              ((u32)in[used+2] << 16) | ((u32)in[used+3] << 24);
    u32 isz = (u32)in[used+4] | ((u32)in[used+5] << 8) |
              ((u32)in[used+6] << 16) | ((u32)in[used+7] << 24);
    if (crc != https_crc32(out, s.olen)) return -4;
    if (isz != s.olen) return -5;
    if (outlen) *outlen = s.olen;
    if (s.olen < cap) out[s.olen] = 0;
    return 0;
}

static int https_one(const char *url, const char *ca_path, const char *crl_path,
                     const char *crl_delta_path,
                     const char *method, const char *body, u32 bodylen,
                     const char *const *headers, int nheaders,
                     char *out, u32 cap, u32 *outlen, int *status,
                     int want_h2, int want_gzip) {
    char host[64], path[256]; u16 port = 443;
    if (tls_parse_url(url, host, sizeof(host), &port, path, sizeof(path)) != 0)
        return -1;
    int fd = (int)socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -2;
    struct sockaddr_in sa;
    for (u32 i = 0; i < sizeof(sa); i++) ((u8 *)&sa)[i] = 0;
    sa.sin_family = AF_INET; sa.sin_port = htons(port);
    u32 ipnet = inet_addr(host);
    if (ipnet == 0xffffffffu) { close(fd); return -3; }
    sa.sin_addr.s_addr = ipnet;
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) { close(fd); return -4; }
    if (g_https_deadline_ms && https_now_ms() >= g_https_deadline_ms) {
        g_https_timed_out = 1; close(fd); return -13;
    }
    u_fcntl(fd, F_SETFL, O_NONBLOCK);
    g_tls_h2_offer = want_h2; g_tls_h2_alpn = 0;
    int rc = tls13_connect(fd, host, ca_path, crl_path, crl_delta_path);
    if (rc == -100) {
        close(fd);
        fd = (int)socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return -2;
        if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) { close(fd); return -4; }
        if (g_https_deadline_ms && https_now_ms() >= g_https_deadline_ms) {
            g_https_timed_out = 1; close(fd); return -13;
        }
        u_fcntl(fd, F_SETFL, O_NONBLOCK);
        rc = tls_connect12(fd, host, ca_path, crl_path, crl_delta_path);
    }
    if (rc != 0) { close(fd); return g_https_timed_out ? -13 : rc; }
    if (want_h2 && g_tls_h2_alpn) {
        int hr = https_h2_exchange(fd, host, port, method, path, body, bodylen,
                                   headers, nheaders, out, cap, outlen, status);
        close(fd);
        return hr;
    }
    static char req[4096]; int o = 0; req[0] = 0;
    if (!method || !method[0]) method = "GET";
    if (req_append(req, &o, sizeof(req), method) ||
        req_append(req, &o, sizeof(req), " ") ||
        req_append(req, &o, sizeof(req), path) ||
        req_append(req, &o, sizeof(req), " HTTP/1.1\r\nHost: ") ||
        req_append(req, &o, sizeof(req), host)) {
        close(fd); return -6;
    }
    if (port != 443) {
        char pb[16]; snprintf(pb, sizeof(pb), ":%u", (u32)port);
        if (req_append(req, &o, sizeof(req), pb)) { close(fd); return -6; }
    }
    if (req_append(req, &o, sizeof(req), "\r\n")) { close(fd); return -6; }
    for (int h = 0; h < nheaders && h < 8; h++) {
        const char *hl = headers ? headers[h] : 0;
        if (!hl) continue;
        for (int k = 0; hl[k]; k++)
            if (hl[k] == '\r' || hl[k] == '\n') { close(fd); return -6; }
        if (req_append(req, &o, sizeof(req), hl) ||
            req_append(req, &o, sizeof(req), "\r\n")) { close(fd); return -6; }
    }
    {
        int has_ae = 0, has_ck = 0;
        for (int h = 0; h < nheaders && h < 8; h++) {
            const char *hl = headers ? headers[h] : 0;
            if (!hl) continue;
            if (ci_prefix(hl, "Accept-Encoding:")) has_ae = 1;
            if (ci_prefix(hl, "Cookie:")) has_ck = 1;
        }
        if (want_gzip && !has_ae) {
            if (req_append(req, &o, sizeof(req), "Accept-Encoding: gzip\r\n")) {
                close(fd); return -6;
            }
        }
        if (!has_ck) {
            char ckbuf[512];
            if (https_cookie_header(host, path, ckbuf, sizeof(ckbuf))) {
                if (req_append(req, &o, sizeof(req), ckbuf) ||
                    req_append(req, &o, sizeof(req), "\r\n")) {
                    close(fd); return -6;
                }
            }
        }
    }
    if (body && bodylen > 0) {
        char cl[40]; snprintf(cl, sizeof(cl), "Content-Length: %u\r\n", bodylen);
        if (req_append(req, &o, sizeof(req), cl)) { close(fd); return -6; }
        int has_ct = 0;
        for (int h = 0; h < nheaders && h < 8; h++)
            if (headers[h] && ci_prefix(headers[h], "Content-Type:")) has_ct = 1;
        if (!has_ct && req_append(req, &o, sizeof(req),
            "Content-Type: application/x-www-form-urlencoded\r\n")) { close(fd); return -6; }
    }
    if (req_append(req, &o, sizeof(req), "Connection: close\r\n\r\n")) {
        close(fd); return -6;
    }
    if (body && bodylen > 0) {
        if ((u32)o + bodylen > (u32)sizeof(req)) { close(fd); return -6; }
        for (u32 i = 0; i < bodylen; i++) req[o++] = body[i];
    }
    if (tls_write_app(23, (const u8 *)req, (u32)o) != 0) {
        close(fd); return g_https_timed_out ? -13 : -7;
    }
    u32 got = 0;
    if (tls_read_app((u8 *)out, cap, &got) != 0 || g_https_timed_out) {
        close(fd); return g_https_timed_out ? -13 : -8;
    }
    https_cookie_from_response(out, got, host, path);
    close(fd);
    *status = resp_status(out, got);
    if (outlen) *outlen = got;
    return 0;
}
static int https_request_impl(const char *url, const char *ca_path,
                  const struct https_req_opts *opt,
                  char *out, u32 cap, u32 *outlen) {
    if (!url || !out || cap == 0) return -1;
    const char *method = (opt && opt->method && opt->method[0]) ? opt->method : "GET";
    const char *body = opt ? opt->body : 0;
    u32 bodylen = opt ? opt->bodylen : 0;
    if (body && bodylen == 0) bodylen = (u32)strlen(body);
    int maxr = (opt && opt->follow_redirects) ?
               ((opt && opt->max_redirects > 0) ? opt->max_redirects : 3) : 0;
    char cur[256];
    if (strlen(url) >= sizeof(cur)) return -1;
    strcpy(cur, url);
    int status = -1;
    for (int hop = 0; ; hop++) {
        u32 got = 0;
        int rc = https_one(cur, ca_path, opt ? opt->crl_path : 0,
                           opt ? opt->crl_delta_path : 0, method, body, bodylen,
                           opt ? opt->headers : 0, opt ? opt->nheaders : 0,
                           out, cap, &got, &status, opt ? opt->http2 : 0,
                           opt ? opt->accept_gzip : 0);
        if (rc != 0) return rc;
        if (opt && opt->status_out) *opt->status_out = status;
        if (hop >= maxr || !(status == 301 || status == 302 || status == 303 ||
                             status == 307 || status == 308)) {
            if (outlen) *outlen = got;
            return 0;
        }
        char loc[200];
        if (resp_header(out, got, "Location", loc, sizeof(loc)) != 0) {
            if (outlen) *outlen = got;
            return 0;
        }
        char next[256];
        if (loc[0] == '/') {
            char host[64], path[256]; u16 port = 443;
            if (tls_parse_url(cur, host, sizeof(host), &port, path, sizeof(path)) != 0)
                return -2;
            snprintf(next, sizeof(next), "https://%s:%u%s", host, (u32)port, loc);
        } else if (strncmp(loc, "https://", 8) == 0) {
            snprintf(next, sizeof(next), "%s", loc);
        } else {
            if (outlen) *outlen = got;
            return 0; /* desteklenmeyen goreli yonlendirme: yaniti dondur */
        }
        if (strlen(next) >= sizeof(next)) return -1;
        for (u32 i = 0; i <= strlen(next); i++) cur[i] = next[i];
        if ((status == 301 || status == 302 || status == 303) &&
            strcmp(method, "POST") == 0) {
            method = "GET"; body = 0; bodylen = 0;
        }
    }
}
int https_request(const char *url, const char *ca_path,
                  const struct https_req_opts *opt,
                  char *out, u32 cap, u32 *outlen) {
    if (!url || !out || cap == 0) return -1;
    g_https_timed_out = 0;
    g_https_deadline_ms = 0;
    if (opt && opt->timeout_ms > 0) {
        u64 now = https_now_ms();
        if (now) g_https_deadline_ms = now + (u64)opt->timeout_ms;
    }
    https_cookie_clear();
    if (opt && opt->cookie_file) https_cookie_load(opt->cookie_file);
    int rc = https_request_impl(url, ca_path, opt, out, cap, outlen);
    if (opt && opt->cookie_jar) https_cookie_save(opt->cookie_jar);
    if (rc != 0 && g_https_timed_out) return -13;
    return rc;
}
int https_get(const char *url, const char *ca_path, char *out, u32 cap, u32 *outlen) {
    struct https_req_opts o;
    for (u32 i = 0; i < sizeof(o); i++) ((u8 *)&o)[i] = 0;
    o.method = "GET";
    int st = 0;
    u32 n = 0;
    int r = https_request(url, ca_path, &o, out, cap, &n);
    if (r != 0) return r;
    if (outlen) *outlen = n;
    (void)st;
    return 0;
}
