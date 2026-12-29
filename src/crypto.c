/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * libjl1 payload encryption: ChaCha20-Poly1305 IETF (RFC 8439) with
 * PBKDF2-HMAC-SHA256 key derivation, per the JL1 specification.
 * Ported from Jl1Crypto.java (JL1 Chat, DX Jungle), which is the
 * shared wire spec with the Monkey Talkie firmware; the SHA-256,
 * ChaCha20 and Poly1305 primitives below are straightforward
 * implementations of FIPS 180-4 and RFC 8439 written for libjl1.
 *
 * Only the CHAT/CQ payload words are encrypted; the frame header and a
 * readable prefix (callsign/grid) stay in the clear so stations stay
 * identifiable. Payload layout:
 *   [prefix_len u8][plain prefix][nonce 12][ciphertext][tag 16]
 * AAD = "JL1ENC1" || src || 0 || dst || 0 || msg_id u16 BE || kind u8.
 * One fragment, payload at most 120 bytes; too-long words are refused,
 * never truncated.
 *
 * WARNING: encrypted traffic may not be allowed on amateur / PMR / CB
 * bands in many countries. Checking the local rules is the operator's
 * responsibility.
 */
#include "jl1_internal.h"
#include <stdio.h>
#include <time.h>

#if defined(__linux__) || defined(__APPLE__) || defined(__unix__)
#include <fcntl.h>
#include <unistd.h>
#endif
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

/* --------------------------------------------------------------- SHA-256 */
static const uint32_t SHA256_K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,
    0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
    0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,
    0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,
    0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
    0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,
    0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,
    0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
    0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

#define ROTR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

typedef struct {
    uint32_t state[8];
    uint64_t bit_len;
    uint8_t block[64];
    size_t block_len;
} sha256_ctx;

static void sha256_init(sha256_ctx *ctx)
{
    static const uint32_t init[8] = {
        0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
        0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
    };
    memcpy(ctx->state, init, sizeof(init));
    ctx->bit_len = 0;
    ctx->block_len = 0;
}

static void sha256_block(sha256_ctx *ctx, const uint8_t *block)
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | block[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROTR(w[i - 15], 7) ^ ROTR(w[i - 15], 18) ^
                      (w[i - 15] >> 3);
        uint32_t s1 = ROTR(w[i - 2], 17) ^ ROTR(w[i - 2], 19) ^
                      (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2],
             d = ctx->state[3], e = ctx->state[4], f = ctx->state[5],
             g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t s1 = ROTR(e, 6) ^ ROTR(e, 11) ^ ROTR(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + s1 + ch + SHA256_K[i] + w[i];
        uint32_t s0 = ROTR(a, 2) ^ ROTR(a, 13) ^ ROTR(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c;
    ctx->state[3] += d; ctx->state[4] += e; ctx->state[5] += f;
    ctx->state[6] += g; ctx->state[7] += h;
}

static void sha256_update(sha256_ctx *ctx, const uint8_t *data, size_t len)
{
    ctx->bit_len += (uint64_t)len * 8;
    while (len > 0) {
        size_t take = 64 - ctx->block_len;
        if (take > len) take = len;
        memcpy(ctx->block + ctx->block_len, data, take);
        ctx->block_len += take;
        data += take;
        len -= take;
        if (ctx->block_len == 64) {
            sha256_block(ctx, ctx->block);
            ctx->block_len = 0;
        }
    }
}

static void sha256_final(sha256_ctx *ctx, uint8_t out[32])
{
    uint64_t bits = ctx->bit_len;
    uint8_t pad = 0x80;
    sha256_update(ctx, &pad, 1);
    /* bit_len was incremented by the padding update; restore logic by
     * padding with zeros until the length field fits. */
    uint8_t zero = 0;
    while (ctx->block_len != 56) sha256_update(ctx, &zero, 1);
    uint8_t len_bytes[8];
    for (int i = 0; i < 8; i++)
        len_bytes[i] = (uint8_t)(bits >> (56 - 8 * i));
    /* Feed length without disturbing the saved bit count. */
    for (int i = 0; i < 8; i++) {
        ctx->block[ctx->block_len++] = len_bytes[i];
        if (ctx->block_len == 64) {
            sha256_block(ctx, ctx->block);
            ctx->block_len = 0;
        }
    }
    for (int i = 0; i < 8; i++) {
        out[i * 4] = (uint8_t)(ctx->state[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        out[i * 4 + 3] = (uint8_t)ctx->state[i];
    }
}

void jl_sha256(const uint8_t *data, size_t len, uint8_t out[32])
{
    sha256_ctx ctx;
    sha256_init(&ctx);
    if (len) sha256_update(&ctx, data, len);
    sha256_final(&ctx, out);
}

/* ------------------------------------------------------------ HMAC/PBKDF2 */
static void hmac_sha256(const uint8_t *key, size_t key_len,
                        const uint8_t *message, size_t message_len,
                        uint8_t out[32])
{
    uint8_t key_block[64] = {0};
    if (key_len > 64) {
        jl_sha256(key, key_len, key_block);
    } else if (key_len) {
        memcpy(key_block, key, key_len);
    }
    uint8_t pad[64];
    sha256_ctx ctx;
    for (int i = 0; i < 64; i++) pad[i] = (uint8_t)(key_block[i] ^ 0x36);
    sha256_init(&ctx);
    sha256_update(&ctx, pad, 64);
    if (message_len) sha256_update(&ctx, message, message_len);
    uint8_t inner[32];
    sha256_final(&ctx, inner);
    for (int i = 0; i < 64; i++) pad[i] = (uint8_t)(key_block[i] ^ 0x5c);
    sha256_init(&ctx);
    sha256_update(&ctx, pad, 64);
    sha256_update(&ctx, inner, 32);
    sha256_final(&ctx, out);
}

int jl_pbkdf2_hmac_sha256(const uint8_t *password, size_t password_len,
                          const uint8_t *salt, size_t salt_len,
                          int iterations, uint8_t *out, size_t out_len)
{
    if (!out || iterations < 1) return JL1_ERR_INVALID;
    size_t blocks = (out_len + 31) / 32;
    for (size_t block = 1; block <= blocks; block++) {
        uint8_t *first = malloc(salt_len + 4);
        if (!first) return JL1_ERR_NO_MEMORY;
        memcpy(first, salt, salt_len);
        first[salt_len] = (uint8_t)(block >> 24);
        first[salt_len + 1] = (uint8_t)(block >> 16);
        first[salt_len + 2] = (uint8_t)(block >> 8);
        first[salt_len + 3] = (uint8_t)block;
        uint8_t u[32], t[32];
        hmac_sha256(password, password_len, first, salt_len + 4, u);
        free(first);
        memcpy(t, u, 32);
        for (int i = 1; i < iterations; i++) {
            hmac_sha256(password, password_len, u, 32, u);
            for (int j = 0; j < 32; j++) t[j] ^= u[j];
        }
        size_t take = out_len - (block - 1) * 32;
        if (take > 32) take = 32;
        memcpy(out + (block - 1) * 32, t, take);
    }
    return JL1_OK;
}

int jl1_derive_key(const char *passphrase, uint8_t key_out[JL1_KEY_LEN])
{
    static const char salt[] = "JL1 payload encryption v1";
    const char *pass = passphrase ? passphrase : "";
    /* 8192 rounds: must match app/firmware exactly. */
    return jl_pbkdf2_hmac_sha256((const uint8_t *)pass, strlen(pass),
                                 (const uint8_t *)salt, strlen(salt),
                                 8192, key_out, JL1_KEY_LEN);
}

/* --------------------------------------------------------------- ChaCha20 */
static uint32_t le32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

#define ROTL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
#define QUARTER(x, a, b, c, d) do { \
    x[a] += x[b]; x[d] = ROTL(x[d] ^ x[a], 16); \
    x[c] += x[d]; x[b] = ROTL(x[b] ^ x[c], 12); \
    x[a] += x[b]; x[d] = ROTL(x[d] ^ x[a], 8); \
    x[c] += x[d]; x[b] = ROTL(x[b] ^ x[c], 7); \
} while (0)

static void chacha_block(const uint8_t key[32], const uint8_t nonce[12],
                         uint32_t counter, uint8_t out[64])
{
    uint32_t state[16], work[16];
    state[0] = 0x61707865; /* "expa" */
    state[1] = 0x3320646e; /* "nd 3" */
    state[2] = 0x79622d32; /* "2-by" */
    state[3] = 0x6b206574; /* "te k" */
    for (int i = 0; i < 8; i++) state[4 + i] = le32(key + i * 4);
    state[12] = counter;
    for (int i = 0; i < 3; i++) state[13 + i] = le32(nonce + i * 4);
    memcpy(work, state, sizeof(work));
    for (int round = 0; round < 10; round++) {
        QUARTER(work, 0, 4, 8, 12);
        QUARTER(work, 1, 5, 9, 13);
        QUARTER(work, 2, 6, 10, 14);
        QUARTER(work, 3, 7, 11, 15);
        QUARTER(work, 0, 5, 10, 15);
        QUARTER(work, 1, 6, 11, 12);
        QUARTER(work, 2, 7, 8, 13);
        QUARTER(work, 3, 4, 9, 14);
    }
    for (int i = 0; i < 16; i++) {
        uint32_t v = work[i] + state[i];
        out[i * 4] = (uint8_t)v;
        out[i * 4 + 1] = (uint8_t)(v >> 8);
        out[i * 4 + 2] = (uint8_t)(v >> 16);
        out[i * 4 + 3] = (uint8_t)(v >> 24);
    }
}

static void chacha20_xor(const uint8_t key[32], const uint8_t nonce[12],
                         uint32_t counter, const uint8_t *in, size_t len,
                         uint8_t *out)
{
    size_t pos = 0;
    while (pos < len) {
        uint8_t block[64];
        chacha_block(key, nonce, counter++, block);
        size_t take = len - pos > 64 ? 64 : len - pos;
        for (size_t i = 0; i < take; i++) out[pos + i] = in[pos + i] ^ block[i];
        pos += take;
    }
}

/* --------------------------------------------------------------- Poly1305 */
/* RFC 8439 section 2.5, 26-bit limbs in 64-bit integers (same
 * construction as Jl1Crypto.java). */
static void poly1305(const uint8_t *message, size_t len,
                     const uint8_t key32[32], uint8_t tag[16])
{
    uint64_t t0 = le32(key32), t1 = le32(key32 + 4),
             t2 = le32(key32 + 8), t3 = le32(key32 + 12);
    uint64_t r0 = t0 & 0x3ffffff;
    uint64_t r1 = ((t0 >> 26) | (t1 << 6)) & 0x3ffff03;
    uint64_t r2 = ((t1 >> 20) | (t2 << 12)) & 0x3ffc0ff;
    uint64_t r3 = ((t2 >> 14) | (t3 << 18)) & 0x3f03fff;
    uint64_t r4 = (t3 >> 8) & 0x00fffff;
    uint64_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint64_t h0 = 0, h1 = 0, h2 = 0, h3 = 0, h4 = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t take = len - pos > 16 ? 16 : len - pos;
        uint8_t block[17] = {0};
        memcpy(block, message + pos, take);
        block[take] = 1; /* appended 1 byte */
        uint64_t b0 = le32(block), b1 = le32(block + 4),
                 b2 = le32(block + 8), b3 = le32(block + 12);
        h0 += b0 & 0x3ffffff;
        h1 += ((b0 >> 26) | (b1 << 6)) & 0x3ffffff;
        h2 += ((b1 >> 20) | (b2 << 12)) & 0x3ffffff;
        h3 += ((b2 >> 14) | (b3 << 18)) & 0x3ffffff;
        h4 += (b3 >> 8) | ((uint64_t)block[16] << 24);

        uint64_t d0 = h0 * r0 + h1 * s4 + h2 * s3 + h3 * s2 + h4 * s1;
        uint64_t d1 = h0 * r1 + h1 * r0 + h2 * s4 + h3 * s3 + h4 * s2;
        uint64_t d2 = h0 * r2 + h1 * r1 + h2 * r0 + h3 * s4 + h4 * s3;
        uint64_t d3 = h0 * r3 + h1 * r2 + h2 * r1 + h3 * r0 + h4 * s4;
        uint64_t d4 = h0 * r4 + h1 * r3 + h2 * r2 + h3 * r1 + h4 * r0;

        uint64_t c = d0 >> 26; h0 = d0 & 0x3ffffff;
        d1 += c; c = d1 >> 26; h1 = d1 & 0x3ffffff;
        d2 += c; c = d2 >> 26; h2 = d2 & 0x3ffffff;
        d3 += c; c = d3 >> 26; h3 = d3 & 0x3ffffff;
        d4 += c; c = d4 >> 26; h4 = d4 & 0x3ffffff;
        h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff;
        h1 += c;
        pos += take;
    }
    uint64_t c = h1 >> 26; h1 &= 0x3ffffff; h2 += c;
    c = h2 >> 26; h2 &= 0x3ffffff; h3 += c;
    c = h3 >> 26; h3 &= 0x3ffffff; h4 += c;
    c = h4 >> 26; h4 &= 0x3ffffff; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;

    /* h + -p, select h if h < p else h - p. */
    uint64_t g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
    uint64_t g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    uint64_t g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    uint64_t g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    /* g4 computed in signed arithmetic: negative iff h < p. */
    int64_t g4 = (int64_t)(h4 + c) - (1LL << 26);
    uint64_t mask = g4 < 0 ? 0 : ~(uint64_t)0;
    uint64_t not_mask = ~mask;
    h0 = (h0 & not_mask) | (g0 & mask);
    h1 = (h1 & not_mask) | (g1 & mask);
    h2 = (h2 & not_mask) | (g2 & mask);
    h3 = (h3 & not_mask) | (g3 & mask);
    h4 = (h4 & not_mask) | ((uint64_t)g4 & mask);

    uint64_t f0 = (h0 | (h1 << 26)) & 0xffffffff;
    uint64_t f1 = ((h1 >> 6) | (h2 << 20)) & 0xffffffff;
    uint64_t f2 = ((h2 >> 12) | (h3 << 14)) & 0xffffffff;
    uint64_t f3 = ((h3 >> 18) | (h4 << 8)) & 0xffffffff;
    uint64_t sum = f0 + le32(key32 + 16);
    uint32_t out0 = (uint32_t)sum;
    sum = f1 + le32(key32 + 20) + (sum >> 32);
    uint32_t out1 = (uint32_t)sum;
    sum = f2 + le32(key32 + 24) + (sum >> 32);
    uint32_t out2 = (uint32_t)sum;
    sum = f3 + le32(key32 + 28) + (sum >> 32);
    uint32_t out3 = (uint32_t)sum;
    uint32_t words[4] = {out0, out1, out2, out3};
    for (int i = 0; i < 4; i++) {
        tag[i * 4] = (uint8_t)words[i];
        tag[i * 4 + 1] = (uint8_t)(words[i] >> 8);
        tag[i * 4 + 2] = (uint8_t)(words[i] >> 16);
        tag[i * 4 + 3] = (uint8_t)(words[i] >> 24);
    }
}

static void poly1305_tag(const uint8_t poly_key[64], const uint8_t *aad,
                         size_t aad_len, const uint8_t *cipher,
                         size_t cipher_len, uint8_t tag[16])
{
    size_t aad_pad = (16 - (aad_len % 16)) % 16;
    size_t cipher_pad = (16 - (cipher_len % 16)) % 16;
    size_t mac_len = aad_len + aad_pad + cipher_len + cipher_pad + 16;
    uint8_t *mac = calloc(mac_len, 1);
    if (!mac) { memset(tag, 0, 16); return; }
    size_t i = 0;
    memcpy(mac, aad, aad_len);
    i += aad_len + aad_pad;
    memcpy(mac + i, cipher, cipher_len);
    i += cipher_len + cipher_pad;
    for (int b = 0; b < 8; b++) {
        mac[i + b] = (uint8_t)((uint64_t)aad_len >> (8 * b));
        mac[i + 8 + b] = (uint8_t)((uint64_t)cipher_len >> (8 * b));
    }
    poly1305(mac, mac_len, poly_key, tag);
    free(mac);
}

int jl_aead_encrypt(const uint8_t key[32], const uint8_t nonce[12],
                    const uint8_t *plain, size_t plain_len,
                    const uint8_t *aad, size_t aad_len,
                    uint8_t *out, size_t out_cap, size_t *out_len)
{
    if (out_len) *out_len = plain_len + 16;
    if (!out || out_cap < plain_len + 16) return JL1_ERR_NO_SPACE;
    uint8_t poly_key[64];
    chacha_block(key, nonce, 0, poly_key);
    chacha20_xor(key, nonce, 1, plain, plain_len, out);
    poly1305_tag(poly_key, aad, aad_len, out, plain_len, out + plain_len);
    memset(poly_key, 0, sizeof(poly_key));
    return JL1_OK;
}

int jl_aead_decrypt(const uint8_t key[32], const uint8_t nonce[12],
                    const uint8_t *sealed, size_t sealed_len,
                    const uint8_t *aad, size_t aad_len,
                    uint8_t *out, size_t out_cap, size_t *out_len)
{
    if (!sealed || sealed_len < 16) return JL1_ERR_INVALID;
    size_t cipher_len = sealed_len - 16;
    if (out_len) *out_len = cipher_len;
    if (!out || out_cap < cipher_len) return JL1_ERR_NO_SPACE;
    uint8_t poly_key[64];
    chacha_block(key, nonce, 0, poly_key);
    uint8_t expected[16];
    poly1305_tag(poly_key, aad, aad_len, sealed, cipher_len, expected);
    memset(poly_key, 0, sizeof(poly_key));
    int diff = 0;
    for (int i = 0; i < 16; i++) diff |= sealed[cipher_len + i] ^ expected[i];
    if (diff != 0) return JL1_ERR_INVALID;
    chacha20_xor(key, nonce, 1, sealed, cipher_len, out);
    return JL1_OK;
}

/* ------------------------------------------------------ payload wrapper */
static size_t build_aad(const char *src, const char *dst, uint16_t msg_id,
                        int kind, uint8_t *out, size_t cap)
{
    static const char magic[] = "JL1ENC1";
    size_t src_len = strlen(src), dst_len = strlen(dst);
    size_t total = 7 + src_len + 1 + dst_len + 1 + 2 + 1;
    if (cap < total) return 0;
    size_t i = 0;
    memcpy(out, magic, 7); i += 7;
    memcpy(out + i, src, src_len); i += src_len;
    out[i++] = 0;
    memcpy(out + i, dst, dst_len); i += dst_len;
    out[i++] = 0;
    out[i++] = (uint8_t)(msg_id >> 8);
    out[i++] = (uint8_t)msg_id;
    out[i++] = (uint8_t)kind;
    return i;
}

int jl_encrypt_payload(const uint8_t key[32], const char *prefix,
                       const char *words, const char *src, const char *dst,
                       uint16_t msg_id, int kind, const uint8_t nonce[12],
                       uint8_t *out, size_t out_cap, size_t *out_len)
{
    size_t prefix_len = prefix ? strlen(prefix) : 0;
    size_t words_len = words ? strlen(words) : 0;
    size_t total = 1 + prefix_len + 12 + words_len + 16;
    if (prefix_len > 255) return JL1_ERR_INVALID;
    if (total > JL_ENC_MAX_PAYLOAD) return JL1_ERR_TOO_LARGE;
    if (out_len) *out_len = total;
    if (!out || out_cap < total) return JL1_ERR_NO_SPACE;
    uint8_t aad[7 + JL1_MAX_IDENTITY + 1 + JL1_MAX_IDENTITY + 1 + 3];
    size_t aad_len = build_aad(src, dst, msg_id, kind, aad, sizeof(aad));
    out[0] = (uint8_t)prefix_len;
    if (prefix_len) memcpy(out + 1, prefix, prefix_len);
    memcpy(out + 1 + prefix_len, nonce, 12);
    size_t sealed_len = 0;
    return jl_aead_encrypt(key, nonce, (const uint8_t *)(words ? words : ""),
                           words_len, aad, aad_len,
                           out + 1 + prefix_len + 12,
                           out_cap - (1 + prefix_len + 12), &sealed_len);
}

int jl_decrypt_payload(const uint8_t *key, const uint8_t *payload,
                       size_t len, const char *src, const char *dst,
                       uint16_t msg_id, int kind,
                       char *prefix_out, size_t prefix_cap,
                       char *words_out, size_t words_cap)
{
    if (prefix_out && prefix_cap) prefix_out[0] = '\0';
    if (words_out && words_cap) words_out[0] = '\0';
    if (!payload || len < 1 + 12 + 16) return 0;
    size_t prefix_len = payload[0];
    if (1 + prefix_len + 12 + 16 > len) return 0;
    if (prefix_out && prefix_cap) {
        size_t n = prefix_len < prefix_cap - 1 ? prefix_len : prefix_cap - 1;
        memcpy(prefix_out, payload + 1, n);
        prefix_out[n] = '\0';
    }
    if (!key) return 0;
    const uint8_t *nonce = payload + 1 + prefix_len;
    const uint8_t *sealed = nonce + 12;
    size_t sealed_len = len - (1 + prefix_len + 12);
    uint8_t aad[7 + JL1_MAX_IDENTITY + 1 + JL1_MAX_IDENTITY + 1 + 3];
    size_t aad_len = build_aad(src, dst, msg_id, kind, aad, sizeof(aad));
    uint8_t plain[JL_ENC_MAX_PAYLOAD];
    size_t plain_len = 0;
    if (sealed_len > sizeof(plain) + 16) return 0;
    if (jl_aead_decrypt(key, nonce, sealed, sealed_len, aad, aad_len,
                        plain, sizeof(plain), &plain_len) != JL1_OK)
        return 0;
    if (words_out && words_cap) {
        size_t n = plain_len < words_cap - 1 ? plain_len : words_cap - 1;
        memcpy(words_out, plain, n);
        words_out[n] = '\0';
    }
    return 1;
}

/* ---------------------------------------------------------------- random */
void jl_random_bytes(uint8_t *out, size_t len)
{
#ifdef _WIN32
    if (BCryptGenRandom(NULL, out, (ULONG)len,
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0)
        return;
#elif defined(__linux__) || defined(__APPLE__) || defined(__unix__)
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        size_t got = 0;
        while (got < len) {
            ssize_t n = read(fd, out + got, len - got);
            if (n <= 0) break;
            got += (size_t)n;
        }
        close(fd);
        if (got == len) return;
    }
#endif
    /* Last-resort fallback (embedded targets without an OS RNG should
     * supply nonces via jl1_tx_options.nonce from their own CSPRNG). */
    static uint32_t state;
    if (!state)
        state = (uint32_t)time(NULL) ^ (uint32_t)(uintptr_t)out ^ 0x9e3779b9u;
    for (size_t i = 0; i < len; i++) {
        state = state * 1664525u + 1013904223u;
        out[i] = (uint8_t)(state >> 24);
    }
}
