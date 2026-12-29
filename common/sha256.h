#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; } Sha256;
void sha256Init(Sha256 *c);
void sha256Update(Sha256 *c, const void *data, size_t len);
void sha256Final(Sha256 *c, uint8_t out[32]);
void hmacSha256(const uint8_t *key, size_t keyLen, const void *data, size_t len, uint8_t out[32]);
void toHex(const uint8_t *in, size_t n, char *out);          // writes 2n+1
int fromHex(const char *in, uint8_t *out, size_t n);         // 1 if there were 2n valid digits
int equalConstTime(const uint8_t *a, const uint8_t *b, size_t n);
