/* Faz 4.3: kucuk SHA-256 + OSTree/Flatpak yardimci kutuphanesi. */
#include "user64/flat64.h"

static u32 ror32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
static const u32 SHA_K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};
static void sha_block(u32 h[8], const u8 *p) {
    u32 w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((u32)p[i*4] << 24) | ((u32)p[i*4+1] << 16) |
               ((u32)p[i*4+2] << 8) | (u32)p[i*4+3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = ror32(w[i-15],7) ^ ror32(w[i-15],18) ^ (w[i-15] >> 3);
        u32 s1 = ror32(w[i-2],17) ^ ror32(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    u32 a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
    for (int i = 0; i < 64; i++) {
        u32 S1 = ror32(e,6) ^ ror32(e,11) ^ ror32(e,25);
        u32 ch = (e & f) ^ (~e & g);
        u32 t1 = hh + S1 + ch + SHA_K[i] + w[i];
        u32 S0 = ror32(a,2) ^ ror32(a,13) ^ ror32(a,22);
        u32 maj = (a & b) ^ (a & c) ^ (b & c);
        u32 t2 = S0 + maj;
        hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
}
void flat_sha256(const u8 *data, u64 len, u8 out[32]) {
    u32 h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    u64 i = 0;
    while (i + 64 <= len) { sha_block(h, data + i); i += 64; }
    u8 buf[128];
    u64 rem = len - i;
    for (u64 j = 0; j < rem; j++) buf[j] = data[i + j];
    buf[rem++] = 0x80;
    u64 total = (rem <= 56) ? 64 : 128;
    for (u64 j = rem; j < total; j++) buf[j] = 0;
    u64 bits = len * 8ULL;
    for (int j = 0; j < 8; j++) buf[total - 1 - j] = (u8)(bits >> (j * 8));
    sha_block(h, buf);
    if (total == 128) sha_block(h, buf + 64);
    for (int j = 0; j < 8; j++) {
        out[j*4] = (u8)(h[j] >> 24); out[j*4+1] = (u8)(h[j] >> 16);
        out[j*4+2] = (u8)(h[j] >> 8); out[j*4+3] = (u8)h[j];
    }
}
/* ---- RSA-1024 PKCS#1 v1.5 + SHA-256 imza dogrulama (test kok anahtari) ---- */
static const u32 FLAT_RSA_N[32] = {
    0xad41c247,0xbc1e5c71,0x87783f93,0x8cd09b4c,0x418388a9,0x22271a4b,0x096a7fb9,0x678c9153,
    0x27a613c6,0x1e70dd4f,0x3b2ba7aa,0x1db69f12,0xfe7e8136,0x1f6afb9b,0x455a5e4d,0xc381209e,
    0xc592d35e,0x2a3488db,0x775bb622,0xcc4dbf77,0x5b44f790,0xa7b235a6,0x75a2ac11,0xf1415731,
    0x972aab95,0x5e516acf,0x2d00314d,0xf51bcfc4,0x87041ede,0xce3e41d6,0x4ce12af3,0xc15915c0
};
typedef struct { u32 a[32]; } flat_bn1024;
static void flat_bn_from_be(const u8 in[128], flat_bn1024 *x) {
    for (int i = 0; i < 32; i++) {
        const u8 *p = in + 128 - (i + 1) * 4;
        x->a[i] = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
    }
}
static void flat_bn_to_be(const flat_bn1024 *x, u8 out[128]) {
    for (int i = 0; i < 32; i++) {
        u8 *p = out + 128 - (i + 1) * 4;
        u32 v = x->a[i];
        p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v;
    }
}
static int flat_bn_ge_n(const flat_bn1024 *x) {
    for (int i = 31; i >= 0; i--) {
        if (x->a[i] > FLAT_RSA_N[i]) return 1;
        if (x->a[i] < FLAT_RSA_N[i]) return 0;
    }
    return 1;
}
static void flat_bn_mulmod(const flat_bn1024 *x, const flat_bn1024 *y, flat_bn1024 *out) {
    u32 prod[64];
    for (int i = 0; i < 64; i++) prod[i] = 0;
    for (int i = 0; i < 32; i++) {
        u64 carry = 0;
        for (int j = 0; j < 32; j++) {
            u64 cur = (u64)x->a[i] * y->a[j] + prod[i + j] + carry;
            prod[i + j] = (u32)cur; carry = cur >> 32;
        }
        prod[i + 32] = (u32)carry;
    }
    flat_bn1024 rem;
    for (int i = 0; i < 32; i++) rem.a[i] = 0;
    for (int bit = 2047; bit >= 0; bit--) {
        u32 inbit = (prod[bit >> 5] >> (bit & 31)) & 1u;
        u32 carry = inbit;
        for (int i = 0; i < 32; i++) {
            u32 nc = rem.a[i] >> 31;
            rem.a[i] = (rem.a[i] << 1) | carry; carry = nc;
        }
        int ge = carry ? 1 : 0;
        if (!ge) {
            ge = 1;
            for (int i = 31; i >= 0; i--) {
                if (rem.a[i] > FLAT_RSA_N[i]) { ge = 1; break; }
                if (rem.a[i] < FLAT_RSA_N[i]) { ge = 0; break; }
            }
        }
        if (ge) {
            u64 borrow = 0;
            for (int i = 0; i < 32; i++) {
                u64 d = (u64)rem.a[i] - FLAT_RSA_N[i] - borrow;
                rem.a[i] = (u32)d; borrow = (d >> 32) & 1;
            }
        }
    }
    *out = rem;
}
static int flat_rsa_verify_sha256(const u8 *msg, u64 len, const u8 sig[128]) {
    flat_bn1024 base, res, tmp;
    flat_bn_from_be(sig, &base);
    if (flat_bn_ge_n(&base)) return -1;
    for (int i = 0; i < 32; i++) res.a[i] = 0;
    res.a[0] = 1;
    u32 e = 65537u;
    for (int bit = 16; bit >= 0; bit--) {
        flat_bn_mulmod(&res, &res, &tmp); res = tmp;
        if ((e >> bit) & 1u) { flat_bn_mulmod(&res, &base, &tmp); res = tmp; }
    }
    u8 out[128], exp[128], digest[32];
    flat_bn_to_be(&res, out);
    flat_sha256(msg, len, digest);
    static const u8 prefix[19] = {0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,
        0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20};
    for (int i = 0; i < 128; i++) exp[i] = 0;
    exp[0] = 0; exp[1] = 1;
    for (int i = 2; i < 76; i++) exp[i] = 0xff;
    exp[76] = 0;
    for (int i = 0; i < 19; i++) exp[77 + i] = prefix[i];
    for (int i = 0; i < 32; i++) exp[96 + i] = digest[i];
    u8 diff = 0;
    for (int i = 0; i < 128; i++) diff |= (u8)(out[i] ^ exp[i]);
    return diff == 0 ? 0 : -1;
}
/* ---- Genel RSA (1024..4096) dogrulama + trusted-keys dosyasi ---- */
#define FLAT_BN_L 128
typedef struct { u32 a[FLAT_BN_L]; } flat_bn;
static void fbn_zero(flat_bn *x) { for (int i=0;i<FLAT_BN_L;i++) x->a[i]=0; }
static void fbn_from_be(const u8 *in, u32 len, flat_bn *x) {
    fbn_zero(x);
    for (u32 i=0;i<len;i++) {
        u32 carry=in[i];
        for (int j=0;j<FLAT_BN_L;j++) {
            u64 cur=((u64)x->a[j]<<8)|carry;
            x->a[j]=(u32)cur; carry=(u32)(cur>>32);
        }
    }
}
static void fbn_to_be(const flat_bn *x, u32 len, u8 *out) {
    for (u32 i=0;i<len;i++) out[len-1-i]=(u8)((x->a[i>>2]>>((i&3)*8))&0xff);
}
static int fbn_cmp(const flat_bn *x, const flat_bn *y, int n) {
    for (int i=n-1;i>=0;i--) { if (x->a[i]>y->a[i]) return 1; if (x->a[i]<y->a[i]) return -1; }
    return 0;
}
static void fbn_mulmod(const flat_bn *x, const flat_bn *y, const flat_bn *m, int n, flat_bn *out) {
    u32 prod[FLAT_BN_L*2];
    for (int i=0;i<FLAT_BN_L*2;i++) prod[i]=0;
    for (int i=0;i<n;i++) {
        u64 carry=0;
        for (int j=0;j<n;j++) {
            u64 cur=(u64)x->a[i]*y->a[j]+prod[i+j]+carry;
            prod[i+j]=(u32)cur; carry=cur>>32;
        }
        prod[i+n]=(u32)carry;
    }
    flat_bn rem; fbn_zero(&rem);
    for (int bit=2*n*32-1; bit>=0; bit--) {
        u32 inbit=(prod[bit>>5]>>(bit&31))&1u;
        u32 carry=inbit;
        for (int i=0;i<n;i++) {
            u32 nc=rem.a[i]>>31;
            rem.a[i]=(rem.a[i]<<1)|carry; carry=nc;
        }
        int ge=carry?1:0;
        if (!ge) ge=(fbn_cmp(&rem,m,n)>=0);
        if (ge) {
            u64 borrow=0;
            for (int i=0;i<n;i++) {
                u64 d=(u64)rem.a[i]-m->a[i]-borrow;
                rem.a[i]=(u32)d; borrow=(d>>32)&1;
            }
        }
    }
    *out=rem;
}
static int flat_rsa_verify_generic(const u8 *msg, u32 mlen, const u8 *sig,
                                   u32 siglen, const u8 *mod, u32 modlen, u32 exp) {
    if (!msg || !sig || !mod || modlen<64 || modlen>512 || siglen!=modlen || exp==0)
        return -1;
    int n=(int)((modlen+3)/4);
    if (n<=0 || n>FLAT_BN_L) return -1;
    flat_bn mb, base, res, tmp;
    fbn_from_be(mod, modlen, &mb);
    fbn_from_be(sig, siglen, &base);
    if (fbn_cmp(&base,&mb,n)>=0) return -1;
    fbn_zero(&res); res.a[0]=1;
    for (int bit=31; bit>=0; bit--) {
        fbn_mulmod(&res,&res,&mb,n,&tmp); res=tmp;
        if ((exp>>bit)&1u) { fbn_mulmod(&res,&base,&mb,n,&tmp); res=tmp; }
    }
    u8 dec[512];
    fbn_to_be(&res, modlen, dec);
    u8 hash[32]; flat_sha256(msg, mlen, hash);
    static const u8 di[19]={0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,
        0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20};
    u32 tlen=19+32;
    if (modlen < 3+tlen) return -1;
    if (dec[0]!=0 || dec[1]!=1) return -1;
    u32 ps=modlen-3-tlen;
    for (u32 i=0;i<ps;i++) if (dec[2+i]!=0xff) return -1;
    if (dec[2+ps]!=0) return -1;
    const u8 *t=dec+3+ps;
    for (u32 i=0;i<19;i++) if (t[i]!=di[i]) return -1;
    for (u32 i=0;i<32;i++) if (t[19+i]!=hash[i]) return -1;
    return 0;
}
/* ---- GF(2^255-19) alan aritmetigi (Ed25519 icin) ---- */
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

static int flat_hexval(char c) {
    if (c>='0'&&c<='9') return c-'0';
    if (c>='a'&&c<='f') return c-'a'+10;
    if (c>='A'&&c<='F') return c-'A'+10;
    return -1;
}
static int tkey_line_prefix(const u8 *buf, u32 s, u32 e, const char *pfx) {
    u32 n = (u32)strlen(pfx);
    if (e - s < n) return 0;
    for (u32 i = 0; i < n; i++) if (buf[s+i] != (u8)pfx[i]) return 0;
    return 1;
}
static int flat_trusted_lookup_raw(const char *want, char *alg, u32 algcap,
                                   u8 *mod, u32 *modlen, u32 *exp,
                                   u8 edpub[32]) {
    if (!want || !want[0] || !mod || !modlen || !exp || !edpub) return -1;
    static const char *paths[2] = { "/etc/flatpak/trusted-keys", "/boot/apps/trusted-keys" };
    static u8 buf[4096];
    for (int pi = 0; pi < 2; pi++) {
        u32 n = 0;
        if (flat_read_file(paths[pi], buf, sizeof(buf)-1, &n) != 0) continue;
        buf[n] = 0;
        u32 pos = 0;
        while (pos < n) {
            u32 le = pos; while (le < n && buf[le] != '\n') le++;
            if (!tkey_line_prefix(buf, pos, le, "keyid=")) { pos = (le < n) ? le + 1 : n; continue; }
            u32 rec_start = pos, rec_end = n;
            u32 scan = (le < n) ? le + 1 : n;
            while (scan < n) {
                u32 se = scan; while (se < n && buf[se] != '\n') se++;
                if (tkey_line_prefix(buf, scan, se, "keyid=")) { rec_end = scan; break; }
                scan = (se < n) ? se + 1 : n;
            }
            char kid[32]; u32 ki = 0; char ralg[24]; ralg[0] = 0;
            u8 rmod[512]; u32 rmodlen = 0; u32 rexp = 0; int got_mod = 0, got_exp = 0;
            u8 rpub[32]; int got_pub = 0;
            u32 i = rec_start;
            while (i < rec_end) {
                u32 e = i; while (e < rec_end && buf[e] != '\n') e++;
                u32 l = e - i;
                if (tkey_line_prefix(buf, i, e, "keyid=")) {
                    ki = 0; for (u32 j = i + 6; j < e && ki < 31; j++) kid[ki++] = (char)buf[j];
                    kid[ki] = 0;
                } else if (tkey_line_prefix(buf, i, e, "alg=")) {
                    u32 k = 0; for (u32 j = i + 4; j < e && k < sizeof(ralg)-1; j++) ralg[k++] = (char)buf[j];
                    ralg[k] = 0;
                } else if (tkey_line_prefix(buf, i, e, "mod=")) {
                    u32 hl = l - 4; if (hl >= 2 && hl/2 <= 512) {
                        u32 m = 0; int ok = 1;
                        for (u32 j = 0; j + 1 < hl; j += 2) {
                            int a = flat_hexval((char)buf[i+4+j]);
                            int b = flat_hexval((char)buf[i+4+j+1]);
                            if (a < 0 || b < 0) { ok = 0; break; }
                            rmod[m++] = (u8)((a << 4) | b);
                        }
                        if (ok) { rmodlen = m; got_mod = 1; }
                    }
                } else if (tkey_line_prefix(buf, i, e, "exp=")) {
                    u32 v = 0, any = 0;
                    for (u32 j = i + 4; j < e; j++) {
                        if (buf[j] < '0' || buf[j] > '9') break;
                        v = v * 10u + (u32)(buf[j] - '0'); any = 1;
                    }
                    if (any) { rexp = v; got_exp = 1; }
                } else if (tkey_line_prefix(buf, i, e, "pub=")) {
                    u32 hl = l - 4;
                    if (hl == 64) {
                        int ok = 1;
                        for (u32 j = 0; j < 32; j++) {
                            int a = flat_hexval((char)buf[i+4+j*2]);
                            int b = flat_hexval((char)buf[i+4+j*2+1]);
                            if (a < 0 || b < 0) { ok = 0; break; }
                            rpub[j] = (u8)((a << 4) | b);
                        }
                        if (ok) got_pub = 1;
                    }
                }
                i = (e < rec_end) ? e + 1 : e;
            }
            if (ki && strcmp(kid, want) == 0) {
                if ((ralg[0] == 0 && got_mod && got_exp) || strcmp(ralg, "rsa-sha256") == 0) {
                    if (!got_mod || !got_exp) return -1;
                    for (u32 j = 0; j < rmodlen; j++) mod[j] = rmod[j];
                    *modlen = rmodlen; *exp = rexp;
                    const char *an = "rsa-sha256";
                    u32 al = (u32)strlen(an); if (al >= algcap) al = algcap - 1;
                    for (u32 j = 0; j < al; j++) alg[j] = an[j]; alg[al] = 0;
                    return 0;
                }
                if (strcmp(ralg, "ed25519") == 0) {
                    if (!got_pub) return -1;
                    for (u32 j = 0; j < 32; j++) edpub[j] = rpub[j];
                    const char *an = "ed25519";
                    u32 al = (u32)strlen(an); if (al >= algcap) al = algcap - 1;
                    for (u32 j = 0; j < al; j++) alg[j] = an[j]; alg[al] = 0;
                    return 0;
                }
            }
            pos = rec_end;
        }
    }
    return -1;
}
int flat_trusted_key_lookup(const char *keyid, u8 *mod, u32 *modlen, u32 *exp) {
    char alg[24]; u8 ep[32];
    if (flat_trusted_lookup_raw(keyid, alg, sizeof(alg), mod, modlen, exp, ep) != 0)
        return -1;
    return strcmp(alg, "rsa-sha256") == 0 ? 0 : -1;
}
int flat_trusted_ed25519_lookup(const char *keyid, u8 pub[32]) {
    char alg[24]; u8 mod[512]; u32 ml = 0, ex = 0;
    if (flat_trusted_lookup_raw(keyid, alg, sizeof(alg), mod, &ml, &ex, pub) != 0)
        return -1;
    return strcmp(alg, "ed25519") == 0 ? 0 : -1;
}
int flat_key_alg(const char *keyid, char *alg, u32 cap) {
    if (!cap) return -1;
    if (!keyid || !keyid[0]) {
        const char *rsa = "rsa-sha256";
        u32 l = (u32)strlen(rsa); if (l >= cap) l = cap - 1;
        for (u32 i = 0; i < l; i++) alg[i] = rsa[i];
        alg[l] = 0; return 0;
    }
    u8 mod[512], ep[32]; u32 ml = 0, ex = 0;
    return flat_trusted_lookup_raw(keyid, alg, cap, mod, &ml, &ex, ep);
}
void flat_hex_string(const u8 *data, u32 len, char *out) {
    static const char hx[] = "0123456789abcdef";
    for (u32 i = 0; i < len; i++) {
        out[i*2] = hx[data[i] >> 4];
        out[i*2+1] = hx[data[i] & 15];
    }
    out[len*2] = 0;
}
u32 flat_fnv1a(const u8 *data, u32 len) {
    u32 h = 0x811c9dc5u;
    for (u32 i = 0; i < len; i++) { h ^= data[i]; h *= 0x01000193u; }
    return h;
}
void flat_id_key(const char *id, char out[9]) {
    u8 d[32];
    flat_sha256((const u8 *)id, strlen(id), d);
    flat_hex_string(d, 4, out);
}
void flat_sha_key(const u8 sha[32], char out[13]) {
    flat_hex_string(sha, 6, out);
}
int flat_read_file(const char *path, u8 *buf, u32 cap, u32 *outlen) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    u32 n = 0;
    while (n < cap) {
        long r = read(fd, buf + n, cap - n);
        if (r == 0) break;
        if (r < 0) { close(fd); return -1; }
        n += (u32)r;
        if (n == cap) {
            char extra;
            long e = read(fd, &extra, 1);
            if (e > 0) { close(fd); return -2; }
            break;
        }
    }
    close(fd);
    if (outlen) *outlen = n;
    return 0;
}
int flat_write_file(const char *path, const u8 *buf, u32 len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) return -1;
    u32 off = 0;
    while (off < len) {
        long r = write(fd, buf + off, len - off);
        if (r <= 0) { close(fd); return -1; }
        off += (u32)r;
    }
    close(fd);
    return 0;
}
int flat_mkdir_p(const char *path) {
    if (!path || path[0] != '/') return -1;
    char tmp[80];
    u32 n = (u32)strlen(path);
    if (n >= sizeof(tmp)) return -1;
    memcpy(tmp, path, n + 1);
    for (u32 i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == 0) {
            char save = tmp[i];
            tmp[i] = 0;
            if (tmp[0] && strcmp(tmp, "/") != 0) (void)mkdir(tmp, 0755);
            tmp[i] = save;
        }
    }
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    return 0;
}
static void makepath(char *out, u32 cap, const char *a, const char *b, const char *c) {
    u32 o = 0;
    const char *parts[3] = { a, b, c };
    for (int k = 0; k < 3; k++) {
        if (!parts[k] || !parts[k][0]) continue;
        if (o > 0 && out[o-1] != '/' && o + 1 < cap) out[o++] = '/';
        for (u32 i = 0; parts[k][i] && o + 1 < cap; i++) out[o++] = parts[k][i];
    }
    out[o] = 0;
}
static void ref_key(const char *ref, char out[16]) {
    u8 d[32];
    flat_sha256((const u8 *)ref, strlen(ref), d);
    out[0] = 'r';
    flat_hex_string(d, 4, out + 1);
}
int flat_repo_init(const char *repo) {
    char p[80];
    if (flat_mkdir_p(repo) != 0) return -1;
    makepath(p, sizeof(p), repo, "objects", "");
    if (flat_mkdir_p(p) != 0) return -1;
    makepath(p, sizeof(p), repo, "refs", "");
    if (flat_mkdir_p(p) != 0) return -1;
    makepath(p, sizeof(p), repo, "meta", "");
    return flat_mkdir_p(p);
}
int flat_repo_store(const char *repo, const char *ref, const u8 *data, u32 len,
                    char hex[65]) {
    u8 d[32]; char obj[80], objpath[80], rf[16], refpath[80];
    flat_sha256(data, len, d);
    flat_hex_string(d, 32, hex);
    flat_sha_key(d, obj);
    makepath(objpath, sizeof(objpath), repo, "objects", obj);
    if (access(objpath, 0) != 0)
        if (flat_write_file(objpath, data, len) != 0) return -1;
    ref_key(ref, rf);
    makepath(refpath, sizeof(refpath), repo, "refs", rf);
    char txt[160];
    snprintf(txt, sizeof(txt), "ref=%s\nsha256=%s\nsize=%u\n", ref, hex, len);
    return flat_write_file(refpath, (const u8 *)txt, (u32)strlen(txt));
}
int flat_repo_lookup(const char *repo, const char *ref, char hex[65], u32 *size) {
    char rf[16], refpath[80];
    static char txt[2048];
    u32 n = 0;
    ref_key(ref, rf);
    makepath(refpath, sizeof(refpath), repo, "refs", rf);
    if (flat_read_file(refpath, (u8 *)txt, sizeof(txt) - 1, &n) != 0) return -1;
    txt[n] = 0;
    int got_h = 0, got_s = 0;
    for (u32 i = 0; i < n; ) {
        u32 e = i; while (e < n && txt[e] != '\n') e++;
        if (e - i > 7 && txt[i] == 's' && txt[i+1] == 'h' && txt[i+2] == 'a' &&
            txt[i+3] == '2' && txt[i+4] == '5' && txt[i+5] == '6' && txt[i+6] == '=') {
            u32 l = e - i - 7;
            if (l > 64) l = 64;
            for (u32 k = 0; k < l; k++) hex[k] = txt[i + 7 + k];
            hex[l] = 0; got_h = 1;
        } else if (e - i > 5 && txt[i] == 's' && txt[i+1] == 'i' && txt[i+2] == 'z' &&
                   txt[i+3] == 'e' && txt[i+4] == '=') {
            u32 v = 0; int any = 0;
            for (u32 k = i + 5; k < e; k++) {
                if (txt[k] < '0' || txt[k] > '9') break;
                v = v * 10u + (u32)(txt[k] - '0'); any = 1;
            }
            if (any) { if (size) *size = v; got_s = 1; }
        }
        i = (e < n) ? e + 1 : e;
    }
    return (got_h && got_s) ? 0 : -1;
}
int flat_repo_verify(const char *repo, const char *ref, u32 *size) {
    char hex[65], obj[13], objpath[80], calc[65];
    u32 sz = 0, n = 0;
    if (flat_repo_lookup(repo, ref, hex, &sz) != 0) return -1;
    if (strlen(hex) != 64) return -1;
    /* hash ilk 12 karakter -> obje dosyasi */
    for (int i = 0; i < 12; i++) obj[i] = hex[i];
    obj[12] = 0;
    makepath(objpath, sizeof(objpath), repo, "objects", obj);
    static u8 tmp[65536];
    if (flat_read_file(objpath, tmp, sizeof(tmp), &n) != 0) return -1;
    if (n != sz) return -1;
    u8 d[32];
    flat_sha256(tmp, n, d);
    flat_hex_string(d, 32, calc);
    if (strcmp(calc, hex) != 0) return -1;
    if (size) *size = sz;
    return 0;
}
int flat_repo_checkout(const char *repo, const char *ref, const char *out) {
    char hex[65], obj[13], objpath[80];
    u32 sz = 0, n = 0;
    if (flat_repo_lookup(repo, ref, hex, &sz) != 0) return -1;
    if (flat_repo_verify(repo, ref, &sz) != 0) return -1;
    for (int i = 0; i < 12; i++) obj[i] = hex[i];
    obj[12] = 0;
    makepath(objpath, sizeof(objpath), repo, "objects", obj);
    static u8 tmp[65536];
    if (flat_read_file(objpath, tmp, sizeof(tmp), &n) != 0) return -1;
    return flat_write_file(out, tmp, n);
}
int flat_repo_store_signed(const char *repo, const char *ref, const u8 *data,
                           u32 len, const char *keyid, const u8 *sig, u32 siglen) {
    if (!keyid || !keyid[0] || !sig || siglen < 64 || siglen > 512) return -1;
    char hex[65];
    if (flat_repo_store(repo, ref, data, len, hex) != 0) return -1;
    char base[256]; u32 bn=0; char rf[16], refpath[80];
    ref_key(ref, rf);
    makepath(refpath, sizeof(refpath), repo, "refs", rf);
    if (flat_read_file(refpath, (u8 *)base, sizeof(base)-1, &bn) != 0) return -1;
    base[bn]=0;
    static char txt[1600];
    u32 o=0;
    for (u32 i=0;i<bn && o+1<sizeof(txt);i++) txt[o++]=base[i];
    int w=snprintf(txt+o, sizeof(txt)-o, "keyid=%s\nsig=", keyid);
    if (w<0) return -1; o+=(u32)w;
    for (u32 i=0;i<siglen && o+3<sizeof(txt);i++) {
        static const char hx[]="0123456789abcdef";
        txt[o++]=hx[sig[i]>>4]; txt[o++]=hx[sig[i]&15];
    }
    txt[o++]='\n'; txt[o]=0;
    return flat_write_file(refpath, (const u8 *)txt, o);
}
int flat_repo_verify_signed(const char *repo, const char *ref, u32 *size) {
    char rf[16], refpath[80];
    ref_key(ref, rf);
    makepath(refpath, sizeof(refpath), repo, "refs", rf);
    static char txt[2048];
    u32 n=0;
    if (flat_read_file(refpath, (u8 *)txt, sizeof(txt)-1, &n) != 0) return -1;
    txt[n]=0;
    u32 kid_off=0; int found_kid=0;
    for (u32 i=0;i<n;) {
        u32 e=i; while (e<n && txt[e]!='\n') e++;
        if (e-i>6 && memcmp(txt+i,"keyid=",6)==0) { kid_off=i; found_kid=1; break; }
        i=(e<n)?e+1:e;
    }
    if (!found_kid) return -1;
    char keyid[32]; u32 ki=0;
    for (u32 i=kid_off+6;i<n && txt[i]!='\n' && ki<31;i++) keyid[ki++]=txt[i];
    keyid[ki]=0;
    u32 sigoff=0; int found_sig=0;
    for (u32 i=kid_off;i<n;) {
        u32 e=i; while (e<n && txt[e]!='\n') e++;
        if (e-i>4 && memcmp(txt+i,"sig=",4)==0) { sigoff=i+4; found_sig=1; break; }
        i=(e<n)?e+1:e;
    }
    if (!found_sig) return -1;
    u8 sig[512]; u32 siglen=0;
    for (u32 i=sigoff;i+1<n && txt[i]!='\n';i+=2) {
        int a=flat_hexval(txt[i]), b=flat_hexval(txt[i+1]);
        if (a<0||b<0||siglen>=sizeof(sig)) break;
        sig[siglen++]=(u8)((a<<4)|b);
    }
    if (siglen<64) return -1;
    char alg[24];
    if (flat_key_alg(keyid, alg, sizeof(alg)) != 0) return -1;
    if (strcmp(alg, "ed25519") == 0) {
        u8 pub[32];
        if (flat_trusted_ed25519_lookup(keyid, pub) != 0) return -1;
        if (siglen != 64 || ed25519_verify((const u8 *)txt, kid_off, sig, siglen, pub, 32) != 0)
            return -1;
    } else {
        u8 mod[512]; u32 modlen=0, exp=0;
        if (flat_trusted_key_lookup(keyid, mod, &modlen, &exp) != 0) return -1;
        if (flat_rsa_verify_generic((const u8 *)txt, kid_off, sig, siglen, mod, modlen, exp) != 0)
            return -1;
    }
    u32 sz=0;
    if (flat_repo_verify(repo, ref, &sz) != 0) return -1;
    if (size) *size=sz;
    return 0;
}

static u64 rd64(const u8 *p) {
    u64 v = 0;
    for (int i = 0; i < 8; i++) v |= (u64)p[i] << (i * 8);
    return v;
}
static void wr64(u8 *p, u64 v) {
    for (int i = 0; i < 8; i++) p[i] = (u8)(v >> (i * 8));
}
static void wr32(u8 *p, u32 v) {
    for (int i = 0; i < 4; i++) p[i] = (u8)(v >> (i * 8));
}
static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
int flat_bundle_write(const char *out, const char *id, const char *version,
                      const char *entry, const char *runtime,
                      const char *path_in, const u8 *data, u32 len) {
    if (!out || !id || !version || !entry || !runtime || !path_in || !data) return -1;
    if (strlen(id) >= 64 || strlen(version) >= 16 || strlen(entry) >= 32 ||
        strlen(runtime) >= 64 || strlen(path_in) >= 64) return -1;
    static u8 bundle[FLAT_BUNDLE_HDR + FLAT_BUNDLE_ENT + 65536];
    if (len > 65536 || sizeof(bundle) < FLAT_BUNDLE_HDR + FLAT_BUNDLE_ENT + len) return -1;
    u32 total = FLAT_BUNDLE_HDR + FLAT_BUNDLE_ENT + len;
    for (u32 i = 0; i < total; i++) bundle[i] = 0;
    memcpy(bundle, FLAT_BUNDLE_MAGIC, 8);
    memcpy(bundle + 8, id, strlen(id));
    memcpy(bundle + 72, version, strlen(version));
    memcpy(bundle + 88, entry, strlen(entry));
    wr32(bundle + 120, 1);
    memcpy(bundle + 128, runtime, strlen(runtime));
    u8 *e = bundle + FLAT_BUNDLE_HDR;
    memcpy(e, path_in, strlen(path_in));
    wr64(e + 64, len);
    wr64(e + 72, FLAT_BUNDLE_HDR + FLAT_BUNDLE_ENT);
    flat_sha256(data, len, e + 80);
    memcpy(bundle + FLAT_BUNDLE_HDR + FLAT_BUNDLE_ENT, data, len);
    return flat_write_file(out, bundle, total);
}
int flat_bundle_parse(const u8 *raw, u32 len, struct flat_bundle *b) {
    if (!raw || !b || len < FLAT_BUNDLE_HDR) return -1;
    if (memcmp(raw, FLAT_BUNDLE_MAGIC, 8) != 0) return -1;
    for (u32 i = 0; i < sizeof(*b); i++) ((u8 *)b)[i] = 0;
    for (int i = 0; i < 63 && raw[8 + i]; i++) b->id[i] = (char)raw[8 + i];
    for (int i = 0; i < 15 && raw[72 + i]; i++) b->version[i] = (char)raw[72 + i];
    for (int i = 0; i < 31 && raw[88 + i]; i++) b->entry[i] = (char)raw[88 + i];
    for (int i = 0; i < 63 && raw[128 + i]; i++) b->runtime[i] = (char)raw[128 + i];
    b->flags = rd32(raw + 124);
    for (int i = 0; i < 16; i++) b->key_id[i] = (char)raw[192 + i];
    b->key_id[16] = 0;
    u32 sig_len = rd32(raw + 208);
    u32 nf = rd32(raw + 120);
    if (nf == 0 || nf > FLAT_BUNDLE_MAXF) return -1;
    u64 table_end = (u64)FLAT_BUNDLE_HDR + (u64)nf * FLAT_BUNDLE_ENT;
    if (table_end > len) return -1;
    u64 max_end = table_end;
    for (u32 k = 0; k < nf; k++) {
        const u8 *e = raw + FLAT_BUNDLE_HDR + k * FLAT_BUNDLE_ENT;
        for (int i = 0; i < 63 && e[i]; i++) b->files[k].path[i] = (char)e[i];
        if (!b->files[k].path[0]) return -1;
        for (int i = 0; i < 63; i++) if (b->files[k].path[i] == '/') return -1;
        b->files[k].size = rd64(e + 64);
        b->files[k].off = rd64(e + 72);
        for (int i = 0; i < 32; i++) b->files[k].sha[i] = e[80 + i];
        if (b->files[k].off < table_end ||
            b->files[k].off + b->files[k].size > len) return -1;
        if (b->files[k].off + b->files[k].size > max_end)
            max_end = b->files[k].off + b->files[k].size;
    }
    if (b->flags & FLAT_BUNDLE_FLAG_SIGNED) {
        u32 sl = sig_len ? sig_len : 128u;
        if (sl < 64u || sl > 512u || (u64)len != max_end + sl) return -1;
        b->sig_off = (u32)max_end;
        b->sig_len = sl;
        b->sig = raw + max_end;
    } else {
        if ((u64)len < max_end) return -1;
        b->sig_off = 0; b->sig = 0;
    }
    b->nfiles = nf; b->raw = raw; b->rawlen = len;
    return 0;
}
int flat_bundle_verify_signature(const struct flat_bundle *b) {
    if (!b || !b->raw || !(b->flags & FLAT_BUNDLE_FLAG_SIGNED) || !b->sig)
        return -1;
    if (b->rawlen != b->sig_off + b->sig_len) return -1;
    if (!b->key_id[0]) {
        if (b->sig_len != 128u) return -1;
        return flat_rsa_verify_sha256(b->raw, b->sig_off, b->sig);
    }
    char alg[24];
    if (flat_key_alg(b->key_id, alg, sizeof(alg)) != 0) return -1;
    if (strcmp(alg, "ed25519") == 0) {
        u8 pub[32];
        if (flat_trusted_ed25519_lookup(b->key_id, pub) != 0) return -1;
        if (b->sig_len != 64) return -1;
        return ed25519_verify(b->raw, b->sig_off, b->sig, b->sig_len, pub, 32);
    }
    u8 mod[512]; u32 modlen=0, exp=0;
    if (flat_trusted_key_lookup(b->key_id, mod, &modlen, &exp) != 0) return -1;
    return flat_rsa_verify_generic(b->raw, b->sig_off, b->sig, b->sig_len,
                                   mod, modlen, exp);
}
int flat_meta_get(const char *path, const char *key, char *out, u32 cap) {
    char txt[512];
    u32 n = 0;
    if (cap == 0) return -1;
    out[0] = 0;
    if (flat_read_file(path, (u8 *)txt, sizeof(txt) - 1, &n) != 0) return -1;
    txt[n] = 0;
    u32 kl = (u32)strlen(key);
    for (u32 i = 0; i < n; ) {
        u32 e = i; while (e < n && txt[e] != '\n') e++;
        if (e - i > kl + 1 && memcmp(txt + i, key, kl) == 0 && txt[i + kl] == '=') {
            u32 l = e - i - kl - 1;
            if (l >= cap) l = cap - 1;
            for (u32 k = 0; k < l; k++) out[k] = txt[i + kl + 1 + k];
            out[l] = 0;
            return 0;
        }
        i = (e < n) ? e + 1 : e;
    }
    return -1;
}
int flat_meta_write(const char *path, const char *id, const char *ver,
                    const char *entry, const char *runtime, const char *sha) {
    char txt[384];
    snprintf(txt, sizeof(txt), "id=%s\nversion=%s\nentry=%s\nruntime=%s\nsha256=%s\n",
             id, ver, entry, runtime, sha);
    return flat_write_file(path, (const u8 *)txt, (u32)strlen(txt));
}

/* ---- Faz 4.15: gercek OSTree GVariant commit/commitmeta ---- */
struct gv_arr_ctx {
    const u8 *buf; u32 len; u32 data_len; u32 n;
    u32 offw; u32 off_start; int be;
};
struct gv_var_ctx { const u8 *val; u32 vlen; char type[24]; };
static u32 gv_align(u32 off, u32 align) {
    if (align <= 1) return off;
    return (off + align - 1u) & ~(align - 1u);
}
static u16 gv_get_u16(const u8 *p, int be) {
    return be ? (u16)(((u16)p[0] << 8) | p[1]) : (u16)(p[0] | ((u16)p[1] << 8));
}
static u32 gv_get_u32(const u8 *p, int be) {
    if (be) return ((u32)p[0]<<24)|((u32)p[1]<<16)|((u32)p[2]<<8)|p[3];
    return (u32)p[0]|((u32)p[1]<<8)|((u32)p[2]<<16)|((u32)p[3]<<24);
}
static u64 gv_get_u64(const u8 *p, int be) {
    u64 v = 0;
    if (be) for (int i=0;i<8;i++) v=(v<<8)|p[i];
    else for (int i=7;i>=0;i--) v=(v<<8)|p[i];
    return v;
}
static u8 gv_off_w(u32 total) {
    if (total <= 0xffu) return 1;
    if (total <= 0xffffu) return 2;
    if (total <= 0xffffffffu) return 4;
    return 8;
}
static u64 gv_off_get(const u8 *p, u8 w, int be) {
    if (w == 1) return p[0];
    if (w == 2) return gv_get_u16(p, be);
    if (w == 4) return gv_get_u32(p, be);
    return gv_get_u64(p, be);
}
static int gv_arr_init(const u8 *buf, u32 len, int be, struct gv_arr_ctx *a) {
    if (!a) return -1;
    a->buf = buf; a->len = len; a->be = be;
    a->data_len = 0; a->n = 0; a->off_start = 0; a->offw = gv_off_w(len);
    if (len == 0) return 0;
    if (!buf || len < a->offw) return -1;
    u64 dl = gv_off_get(buf + len - a->offw, a->offw, be);
    if (dl > len) return -1;
    u32 table = len - (u32)dl;
    if (table % a->offw != 0) return -1;
    a->data_len = (u32)dl; a->n = table / a->offw;
    a->off_start = (u32)dl;
    return 0;
}
static int gv_arr_end(const struct gv_arr_ctx *a, u32 i, u32 *out) {
    if (!a || !out || i >= a->n) return -1;
    u64 v = gv_off_get(a->buf + a->off_start + i * a->offw, a->offw, a->be);
    if (v > a->data_len) return -1;
    *out = (u32)v;
    return 0;
}
static int gv_str_copy(const u8 *base, u32 start, u32 end, char *out, u32 cap) {
    if (!base || start > end) return -1;
    u32 i = start;
    while (i < end && base[i]) i++;
    if (i >= end) return -1;
    if (out && cap) {
        u32 n = i - start;
        if (n >= cap) n = cap - 1;
        memcpy(out, base + start, n);
        out[n] = 0;
    }
    return 0;
}
static int gv_var_split(const u8 *buf, u32 len, struct gv_var_ctx *v) {
    if (!buf || !len || !v) return -1;
    int sep = -1;
    for (int i = (int)len - 1; i >= 0; i--) if (buf[i] == 0) { sep = i; break; }
    if (sep < 0) return -1;
    u32 tl = len - (u32)sep - 1;
    if (tl == 0 || tl >= sizeof(v->type)) return -1;
    memcpy(v->type, buf + sep + 1, tl);
    v->type[tl] = 0;
    v->val = buf; v->vlen = (u32)sep;
    return 0;
}
static int gv_dict_find(const u8 *buf, u32 len, int be, const char *want,
                        struct gv_var_ctx *val_out) {
    struct gv_arr_ctx arr;
    if (gv_arr_init(buf, len, be, &arr) != 0) return -1;
    u32 start = 0;
    u32 wl = (u32)strlen(want);
    for (u32 i = 0; i < arr.n; i++) {
        u32 end = 0;
        if (gv_arr_end(&arr, i, &end) != 0 || end < start || end > arr.data_len)
            return -1;
        u32 elen = end - start;
        u8 ew = gv_off_w(elen);
        if (elen < ew) return -1;
        const u8 *e = buf + start;
        u64 ke64 = gv_off_get(e + elen - ew, ew, be);
        if (ke64 > elen - ew) return -1;
        u32 ke = (u32)ke64;
        if (ke == 0 || e[ke - 1] != 0) return -1;
        u32 vstart = gv_align(ke, 8);
        if (vstart > elen - ew) return -1;
        struct gv_var_ctx var;
        if (gv_var_split(e + vstart, elen - ew - vstart, &var) != 0) return -1;
        if (ke - 1 == wl && memcmp(e, want, wl) == 0) {
            if (val_out) *val_out = var;
            return 0;
        }
        start = gv_align(end, 8);
    }
    return -1;
}
static int gv_parse_as_first(const u8 *buf, u32 len, int be, char *out, u32 cap) {
    struct gv_arr_ctx arr;
    if (gv_arr_init(buf, len, be, &arr) != 0) return -1;
    if (arr.n == 0) { if (out && cap) out[0] = 0; return 0; }
    u32 start = 0, end = 0;
    if (gv_arr_end(&arr, 0, &end) != 0 || end < start || end > arr.data_len)
        return -1;
    return gv_str_copy(buf, start, end, out, cap);
}
static int flat_ed25519_verify_any(const u8 *msg, u32 mlen, const u8 *sig) {
    static const char *paths[2] = { "/etc/flatpak/trusted-keys", "/boot/apps/trusted-keys" };
    static u8 buf[4096];
    for (int pi = 0; pi < 2; pi++) {
        u32 n = 0;
        if (flat_read_file(paths[pi], buf, sizeof(buf) - 1, &n) != 0) continue;
        buf[n] = 0;
        char alg[24]; alg[0] = 0;
        u8 pub[32]; int got_pub = 0;
        u32 i = 0;
        while (i < n) {
            u32 e = i; while (e < n && buf[e] != '\n') e++;
            u32 l = e - i;
            if (l > 6 && memcmp(buf + i, "keyid=", 6) == 0) {
                alg[0] = 0; got_pub = 0;
            } else if (l > 4 && memcmp(buf + i, "alg=", 4) == 0) {
                u32 k = 0;
                for (u32 j = i + 4; j < e && k < sizeof(alg) - 1; j++)
                    alg[k++] = (char)buf[j];
                alg[k] = 0;
            } else if (l > 4 && memcmp(buf + i, "pub=", 4) == 0) {
                u32 hl = l - 4;
                if (hl == 64 && strcmp(alg, "ed25519") == 0) {
                    int ok = 1;
                    for (u32 j = 0; j < 32; j++) {
                        int a = flat_hexval((char)buf[i + 4 + j * 2]);
                        int b = flat_hexval((char)buf[i + 4 + j * 2 + 1]);
                        if (a < 0 || b < 0) { ok = 0; break; }
                        pub[j] = (u8)((a << 4) | b);
                    }
                    if (ok) { got_pub = 1; }
                }
            }
            if (got_pub && strcmp(alg, "ed25519") == 0) {
                if (ed25519_verify(msg, mlen, sig, 64, pub, 32) == 0) return 0;
                got_pub = 0;
            }
            i = (e < n) ? e + 1 : e;
        }
    }
    return -1;
}
int flat_ostree_parse_commit(const u8 *raw, u32 len, struct flat_ostree_commit *out) {
    if (!raw || !out || len < 16) return -1;
    for (u32 i = 0; i < sizeof(*out); i++) ((u8 *)out)[i] = 0;
    const int be = 1; /* OSTree commit GVariant big-endian saklanir */
    u32 offw = gv_off_w(len);
    const int noff = 6; /* alanlar 0,1,2,3,4,6 (son alan 7 offset'siz) */
    if ((u64)noff * offw > len) return -1;
    u32 tab = len - (u32)noff * offw;
    static const int order[6] = { 6, 4, 3, 2, 1, 0 };
    u32 ends[8];
    for (int i = 0; i < 8; i++) ends[i] = 0;
    for (int i = 0; i < noff; i++) {
        u64 v = gv_off_get(raw + tab + (u32)i * offw, (u8)offw, be);
        if (v > tab) return -1;
        ends[order[i]] = (u32)v;
    }
    u32 start0 = 0, end0 = ends[0];
    if (end0 > tab) return -1;
    struct gv_var_ctx refv;
    if (gv_dict_find(raw, end0, be, "ostree.ref-binding", &refv) == 0) {
        if (strcmp(refv.type, "as") != 0) return -1;
        if (gv_parse_as_first(refv.val, refv.vlen, be, out->ref, sizeof(out->ref)) != 0)
            return -1;
    }
    u32 start1 = end0, end1 = ends[1];
    if (end1 < start1 || end1 > tab) return -1;
    if (end1 - start1 == 32) {
        memcpy(out->parent, raw + start1, 32);
        out->has_parent = 1;
    } else if (end1 - start1 != 0) return -1;
    u32 start2 = end1, end2 = ends[2];
    if (end2 < start2 || end2 > tab) return -1;
    u32 start3 = end2, end3 = ends[3];
    if (end3 < start3 || end3 > tab) return -1;
    if (gv_str_copy(raw, start3, end3, out->subject, sizeof(out->subject)) != 0)
        return -1;
    u32 start4 = end3, end4 = ends[4];
    if (end4 < start4 || end4 > tab) return -1;
    if (gv_str_copy(raw, start4, end4, out->body, sizeof(out->body)) != 0)
        return -1;
    u32 start5 = gv_align(end4, 8);
    if (start5 + 8 > tab) return -1;
    out->timestamp = gv_get_u64(raw + start5, be);
    u32 start6 = start5 + 8, end6 = ends[6];
    if (end6 < start6 || end6 > tab || end6 - start6 != 32) return -1;
    memcpy(out->root, raw + start6, 32);
    u32 start7 = end6, end7 = tab;
    if (end7 < start7 || end7 - start7 != 32) return -1;
    memcpy(out->root_meta, raw + start7, 32);
    return 0;
}
int flat_ostree_commitmeta_build(const u8 sig[64], u8 *out, u32 cap) {
    if (!sig || !out || cap < 95) return -1;
    for (u32 i = 0; i < 95; i++) out[i] = 0;
    static const char key[] = "ostree.sign.ed25519";
    for (u32 i = 0; i < sizeof(key) - 1; i++) out[i] = (u8)key[i];
    memcpy(out + 24, sig, 64);
    out[88] = 0x40;
    out[89] = 0x00;
    out[90] = 'a'; out[91] = 'a'; out[92] = 'y';
    out[93] = 20;
    out[94] = 94;
    return 95;
}
int flat_ostree_verify_commit(const u8 *commit, u32 clen, const u8 *meta, u32 mlen) {
    struct flat_ostree_commit ci;
    if (flat_ostree_parse_commit(commit, clen, &ci) != 0) return -1;
    struct gv_var_ctx sv;
    if (gv_dict_find(meta, mlen, 0, "ostree.sign.ed25519", &sv) != 0) return -1;
    if (strcmp(sv.type, "aay") != 0) return -1;
    struct gv_arr_ctx arr;
    if (gv_arr_init(sv.val, sv.vlen, 0, &arr) != 0 || arr.n == 0) return -1;
    u32 start = 0;
    for (u32 i = 0; i < arr.n; i++) {
        u32 end = 0;
        if (gv_arr_end(&arr, i, &end) != 0 || end < start || end > arr.data_len)
            return -1;
        if (end - start == 64 &&
            flat_ed25519_verify_any(commit, clen, sv.val + start) == 0)
            return 0;
        start = end;
    }
    return -1;
}
static void flat_repo_meta_path(const char *repo, const char *ref, char out[80]) {
    char rf[16];
    ref_key(ref, rf);
    makepath(out, 80, repo, "meta", rf);
}
int flat_repo_store_ostree(const char *repo, const char *ref,
                           const u8 *commit, u32 clen,
                           const u8 *meta, u32 mlen, char hex[65]) {
    if (!repo || !ref || !commit || !meta || clen == 0 || mlen == 0) return -1;
    struct flat_ostree_commit ci;
    if (flat_ostree_parse_commit(commit, clen, &ci) != 0) return -1;
    if (ci.ref[0] && strcmp(ci.ref, ref) != 0) return -1;
    if (flat_repo_store(repo, ref, commit, clen, hex) != 0) return -1;
    char dir[80], mp[80];
    makepath(dir, sizeof(dir), repo, "meta", "");
    if (flat_mkdir_p(dir) != 0) return -1;
    flat_repo_meta_path(repo, ref, mp);
    return flat_write_file(mp, meta, mlen);
}
int flat_repo_store_ostree_meta(const char *repo, const char *ref,
                                const u8 *meta, u32 mlen) {
    if (!repo || !ref || !meta || mlen == 0) return -1;
    char dir[80], mp[80], hex[65]; u32 sz = 0;
    if (flat_repo_lookup(repo, ref, hex, &sz) != 0) return -1;
    makepath(dir, sizeof(dir), repo, "meta", "");
    if (flat_mkdir_p(dir) != 0) return -1;
    flat_repo_meta_path(repo, ref, mp);
    return flat_write_file(mp, meta, mlen);
}
int flat_repo_load_ostree(const char *repo, const char *ref,
                          u8 *commit, u32 cap, u32 *clen,
                          struct flat_ostree_commit *info) {
    if (!repo || !ref || !commit || cap == 0) return -1;
    u32 sz = 0;
    if (flat_repo_verify(repo, ref, &sz) != 0 || sz > cap) return -1;
    char hex[65], obj[13], objpath[80];
    if (flat_repo_lookup(repo, ref, hex, &sz) != 0 || strlen(hex) < 12) return -1;
    for (int i = 0; i < 12; i++) obj[i] = hex[i];
    obj[12] = 0;
    makepath(objpath, sizeof(objpath), repo, "objects", obj);
    u32 n = 0;
    if (flat_read_file(objpath, commit, cap, &n) != 0) return -1;
    struct flat_ostree_commit tmp;
    if (flat_ostree_parse_commit(commit, n, &tmp) != 0) return -1;
    if (info) *info = tmp;
    if (clen) *clen = n;
    return 0;
}
int flat_repo_verify_ostree(const char *repo, const char *ref, u32 *size) {
    static u8 cbuf[65536];
    static u8 mbuf[4096];
    u32 clen = 0, mlen = 0;
    struct flat_ostree_commit ci;
    if (flat_repo_load_ostree(repo, ref, cbuf, sizeof(cbuf), &clen, &ci) != 0)
        return -1;
    char mp[80];
    flat_repo_meta_path(repo, ref, mp);
    if (flat_read_file(mp, mbuf, sizeof(mbuf), &mlen) != 0) return -1;
    if (flat_ostree_verify_commit(cbuf, clen, mbuf, mlen) != 0) return -1;
    if (ci.ref[0] && strcmp(ci.ref, ref) != 0) return -1;
    if (size) *size = clen;
    return 0;
}
