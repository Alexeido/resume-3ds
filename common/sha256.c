#include "sha256.h"
#include <string.h>

static const uint32_t K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void block(uint32_t h[8], const uint8_t *p)
{
    uint32_t w[64], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (int i = 0; i < 16; i++, p += 4)
        w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    for (int i = 16; i < 64; i++) {
        uint32_t x = w[i - 15], y = w[i - 2];
        w[i] = w[i - 16] + (ROR(x, 7) ^ ROR(x, 18) ^ (x >> 3)) + w[i - 7] + (ROR(y, 17) ^ ROR(y, 19) ^ (y >> 10));
    }
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

void sha256Init(Sha256 *c)
{
    static const uint32_t iv[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    memcpy(c->h, iv, sizeof(iv));
    c->len = 0;
}

void sha256Update(Sha256 *c, const void *data, size_t len)
{
    const uint8_t *p = data;
    size_t used = c->len % 64;
    if (len == 0) return;
    c->len += len;
    if (used) {
        size_t n = 64 - used < len ? 64 - used : len;
        memcpy(c->buf + used, p, n);
        p += n; len -= n;
        if (used + n < 64) return;
        block(c->h, c->buf);
    }
    for (; len >= 64; p += 64, len -= 64) block(c->h, p);
    memcpy(c->buf, p, len);
}

void sha256Final(Sha256 *c, uint8_t out[32])
{
    uint64_t bits = c->len * 8;
    uint8_t pad[72] = {0x80}, n = (uint8_t)((c->len % 64 < 56 ? 56 : 120) - c->len % 64);
    for (int i = 0; i < 8; i++) pad[n + i] = (uint8_t)(bits >> (56 - 8 * i));
    sha256Update(c, pad, n + 8u);
    for (int i = 0; i < 32; i++) out[i] = (uint8_t)(c->h[i / 4] >> (24 - 8 * (i % 4)));
}

void hmacSha256(const uint8_t *key, size_t keyLen, const void *data, size_t len, uint8_t out[32])
{
    uint8_t k[64] = {0}, pad[64];
    Sha256 c;
    if (keyLen > 64) { sha256Init(&c); sha256Update(&c, key, keyLen); sha256Final(&c, k); }
    else memcpy(k, key, keyLen);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha256Init(&c); sha256Update(&c, pad, 64); sha256Update(&c, data, len); sha256Final(&c, out);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    sha256Init(&c); sha256Update(&c, pad, 64); sha256Update(&c, out, 32); sha256Final(&c, out);
}

void toHex(const uint8_t *in, size_t n, char *out)
{
    static const char d[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) { *out++ = d[in[i] >> 4]; *out++ = d[in[i] & 15]; }
    *out = '\0';
}

static int nib(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int fromHex(const char *in, uint8_t *out, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int a = nib(in[2 * i]), b = a < 0 ? -1 : nib(in[2 * i + 1]);
        if (b < 0) return 0;
        out[i] = (uint8_t)(a << 4 | b);
    }
    return 1;
}

int equalConstTime(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t x = 0;
    while (n--) x |= *a++ ^ *b++;
    return x == 0;
}
