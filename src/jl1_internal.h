/* SPDX-License-Identifier: GPL-3.0-or-later */
/* libjl1 internal interfaces. Not installed. */
#ifndef LIBJL1_INTERNAL_H
#define LIBJL1_INTERNAL_H

#include "libjl1/jl1.h"
#include <stdlib.h>
#include <string.h>

/* Modem constants (wire format -- see PROTOCOL.md). */
#define JL_FFT_SIZE 256
#define JL_CP 64
#define JL_SYMBOL_SAMPLES (JL_FFT_SIZE + JL_CP)
#define JL_FIRST_BIN 11
#define JL_LAST_BIN 53
#define JL_CARRIER_COUNT (JL_LAST_BIN - JL_FIRST_BIN + 1) /* 43 */
#define JL_PILOT_COUNT 8
#define JL_DATA_COUNT (JL_CARRIER_COUNT - JL_PILOT_COUNT) /* 35 */

int jl_bits_per_carrier(int speed);
int jl_bits_per_symbol(int speed);
int jl_is_pilot(int carrier_index);
/* data position 0..34 -> carrier index */
int jl_data_carrier_index(int data_pos);

/* modem.c */
int jl_modem_modulate(const uint8_t *bytes, size_t len, int speed,
                      float *out, size_t out_cap, size_t *out_len);
/* Returns 1 = packet, 0 = none, -1 = incomplete (header valid but
 * payload not fully buffered; needed/start outputs set). */
int jl_modem_demodulate(const float *samples, size_t count,
                        uint8_t *bytes, size_t *len, int *speed,
                        double *snr_db, double *freq_offset_hz,
                        size_t *start_sample, size_t *end_sample,
                        double *sync_quality, size_t *needed_samples);

/* protocol.c */
uint32_t jl_crc32(const uint8_t *bytes, size_t len);
int jl_identity_valid_src(const char *normalized);
int jl_is_broadcast_identity(const char *normalized);
void jl_relay_init(jl1_relay *relay);
/* Parse ext trailer; returns 1 when a valid trailer is present.
 * *core_len receives payload length without the trailer. */
int jl_ext_parse(const uint8_t *payload, size_t len, int flags,
                 jl1_relay *relay, size_t *core_len);
/* Encode trailer into out (<=255 bytes); returns length or 0. */
size_t jl_ext_encode(const jl1_relay *relay, uint8_t *out, size_t cap);
size_t jl_hello_payload(const char *grid, int speeds, int max_fragment,
                        const char *info, uint8_t *out, size_t cap);
int jl_parse_hello_payload(const uint8_t *payload, size_t len,
                           char *grid, size_t grid_cap,
                           char *info, size_t info_cap);
size_t jl_ack_payload(uint16_t msg_id, uint32_t bitmap, int has_snr,
                      int snr_db, int suggested_speed, uint8_t *out);
/* Parse the callsign/grid text convention. Fills grid ("" if none) and
 * words (message text with identity/grid tokens removed; equals the
 * input when the convention is not present). */
void jl_parse_text_convention(const char *src, int type, const char *raw,
                              char *grid, size_t grid_cap,
                              char *words, size_t words_cap);
int jl_grid_valid(const char *grid); /* 4 or 6 char Maidenhead */

/* crypto.c */
void jl_sha256(const uint8_t *data, size_t len, uint8_t out[32]);
int jl_pbkdf2_hmac_sha256(const uint8_t *password, size_t password_len,
                          const uint8_t *salt, size_t salt_len,
                          int iterations, uint8_t *out, size_t out_len);
/* ChaCha20-Poly1305 AEAD (RFC 8439). Encrypt writes ct||tag. */
int jl_aead_encrypt(const uint8_t key[32], const uint8_t nonce[12],
                    const uint8_t *plain, size_t plain_len,
                    const uint8_t *aad, size_t aad_len,
                    uint8_t *out, size_t out_cap, size_t *out_len);
int jl_aead_decrypt(const uint8_t key[32], const uint8_t nonce[12],
                    const uint8_t *sealed, size_t sealed_len,
                    const uint8_t *aad, size_t aad_len,
                    uint8_t *out, size_t out_cap, size_t *out_len);
/* JL1 payload encryption wrapper (prefix||nonce||ct||tag layout). */
#define JL_ENC_MAX_PAYLOAD 120
int jl_encrypt_payload(const uint8_t key[32], const char *prefix,
                       const char *words, const char *src, const char *dst,
                       uint16_t msg_id, int kind, const uint8_t nonce[12],
                       uint8_t *out, size_t out_cap, size_t *out_len);
/* Returns 1 when decrypted. prefix_out always filled when parseable. */
int jl_decrypt_payload(const uint8_t *key, const uint8_t *payload,
                       size_t len, const char *src, const char *dst,
                       uint16_t msg_id, int kind,
                       char *prefix_out, size_t prefix_cap,
                       char *words_out, size_t words_cap);
void jl_random_bytes(uint8_t *out, size_t len);

#endif
