/* SPDX-License-Identifier: GPL-3.0-or-later */
/* libjl1 unit tests. Fictitious callsigns only (PD1ABC, PD1XYZ, ...).
 * Part of libjl1 by DX Jungle (https://dxjungle.nl). */
#include "libjl1/jl1.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static int checks = 0;

#define CHECK(name, cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("FAIL: %s (%s:%d)\n", name, __FILE__, __LINE__); \
    } \
} while (0)

static jl1_ctx *make_ctx(const char *call, const char *grid, int speed,
                         const char *passphrase, int encryption)
{
    jl1_ctx *ctx = jl1_create();
    jl1_config config;
    memset(&config, 0, sizeof(config));
    config.callsign = call;
    config.grid = grid;
    config.speed = (jl1_speed)speed;
    config.passphrase = passphrase;
    config.encryption_enabled = encryption;
    if (jl1_configure(ctx, &config) != JL1_OK) {
        printf("FAIL: configure %s\n", call ? call : "(null)");
        failures++;
    }
    return ctx;
}

/* Encode with tx, decode with rx, return decoded count; msg filled. */
static int roundtrip(jl1_ctx *tx, jl1_ctx *rx, jl1_tx_options *options,
                     jl1_message *msg)
{
    size_t count = 0;
    int rc = jl1_encode(tx, options, NULL, 0, &count, NULL);
    if (rc != JL1_ERR_NO_SPACE) return -100 - rc;
    float *pcm = malloc(sizeof(float) * count);
    rc = jl1_encode(tx, options, pcm, count, &count, NULL);
    if (rc != JL1_OK) { free(pcm); return -200 - rc; }
    int decoded = jl1_decode(rx, pcm, count);
    free(pcm);
    if (decoded > 0 && msg) {
        if (!jl1_poll(rx, msg)) return -300;
    }
    return decoded;
}

static jl1_tx_options chat_options(const char *dst, const char *text)
{
    jl1_tx_options options;
    memset(&options, 0, sizeof(options));
    options.type = JL1_TYPE_CHAT;
    options.dst = dst;
    options.text = text;
    options.speed = -1;
    options.encrypt = -1;
    return options;
}

static void test_identity(void)
{
    char out[64];
    CHECK("normalize ssid", jl1_normalize_identity("pd1abc-07", out,
          sizeof(out)) == JL1_OK && strcmp(out, "PD1ABC-7") == 0);
    CHECK("normalize ssid 0", jl1_normalize_identity("PD1ABC-0", out,
          sizeof(out)) == JL1_OK && strcmp(out, "PD1ABC") == 0);
    CHECK("normalize broadcast", jl1_normalize_identity("*", out,
          sizeof(out)) == JL1_OK && strcmp(out, "*") == 0);
    CHECK("normalize group", jl1_normalize_identity("@jungle", out,
          sizeof(out)) == JL1_OK && strcmp(out, "@JUNGLE") == 0);
    CHECK("reject ssid 16",
          jl1_normalize_identity("PD1ABC-16", out, sizeof(out)) != JL1_OK);
    CHECK("reject junk",
          jl1_normalize_identity("PD1 ABC!", out, sizeof(out)) != JL1_OK);
}

static void test_roundtrip_speeds(void)
{
    const char *names[3] = {"robust", "normal", "fast"};
    for (int speed = 0; speed < 3; speed++) {
        jl1_ctx *tx = make_ctx("PD1ABC", "JO22NC", speed, NULL, 0);
        jl1_ctx *rx = make_ctx("PD1XYZ", NULL, speed, NULL, 0);
        jl1_tx_options options = chat_options("PD1XYZ", "Hello Jungle");
        options.ack_requested = 1;
        jl1_message msg;
        int decoded = roundtrip(tx, rx, &options, &msg);
        char name[64];
        snprintf(name, sizeof(name), "roundtrip %s decoded", names[speed]);
        CHECK(name, decoded == 1);
        if (decoded == 1) {
            snprintf(name, sizeof(name), "roundtrip %s fields", names[speed]);
            CHECK(name, strcmp(msg.src, "PD1ABC") == 0 &&
                        strcmp(msg.dst, "PD1XYZ") == 0 &&
                        strcmp(msg.grid, "JO22NC") == 0 &&
                        strcmp(msg.text, "Hello Jungle") == 0 &&
                        msg.type == JL1_TYPE_CHAT && msg.speed == speed &&
                        (msg.flags & JL1_FLAG_ACK_REQUESTED) != 0);
            snprintf(name, sizeof(name), "roundtrip %s snr", names[speed]);
            CHECK(name, msg.snr_db > 10 && msg.snr_db <= 40);
        }
        jl1_destroy(tx);
        jl1_destroy(rx);
    }
}

static void test_broadcast_and_ssid(void)
{
    jl1_ctx *tx = make_ctx("PD1ABC-7", "JO22NC", JL1_SPEED_NORMAL, NULL, 0);
    jl1_ctx *rx = make_ctx("PD1XYZ", NULL, JL1_SPEED_NORMAL, NULL, 0);
    jl1_tx_options options = chat_options("*", "CQ all stations");
    jl1_message msg;
    CHECK("broadcast decoded", roundtrip(tx, rx, &options, &msg) == 1);
    CHECK("broadcast fields", msg.broadcast &&
          strcmp(msg.src, "PD1ABC-7") == 0 && strcmp(msg.dst, "*") == 0 &&
          strcmp(msg.text, "CQ all stations") == 0 &&
          strcmp(msg.grid, "JO22NC") == 0);
    jl1_destroy(tx);
    jl1_destroy(rx);
}

static void test_frame_types(void)
{
    jl1_ctx *tx = make_ctx("PD1ABC", "JO22NC", JL1_SPEED_NORMAL, NULL, 0);
    jl1_ctx *rx = make_ctx("PD1XYZ", NULL, JL1_SPEED_NORMAL, NULL, 0);
    jl1_message msg;

    jl1_tx_options hello = chat_options("*", "JungleLink beacon");
    hello.type = JL1_TYPE_HELLO;
    CHECK("beacon decoded", roundtrip(tx, rx, &hello, &msg) == 1);
    CHECK("beacon fields", msg.type == JL1_TYPE_HELLO && msg.is_beacon &&
          strcmp(msg.grid, "JO22NC") == 0 && msg.msg_id == 0);

    jl1_tx_options ping = chat_options("PD1XYZ", "");
    ping.type = JL1_TYPE_PING;
    CHECK("ping decoded", roundtrip(tx, rx, &ping, &msg) == 1);
    CHECK("ping fields", msg.type == JL1_TYPE_PING &&
          strcmp(msg.dst, "PD1XYZ") == 0);

    jl1_tx_options ack = chat_options("PD1ABC", "");
    ack.type = JL1_TYPE_ACK;
    ack.ack_msg_id = 0x1234;
    ack.ack_bitmap = 0x5;
    ack.ack_has_snr = 1;
    ack.ack_snr_db = 9;
    ack.ack_suggested_speed = 1;
    /* ACK is sent by the peer; swap roles via src override. */
    ack.src = "PD1XYZ";
    CHECK("ack decoded", roundtrip(tx, rx, &ack, &msg) == 1);
    CHECK("ack fields", msg.type == JL1_TYPE_ACK &&
          msg.ack_msg_id == 0x1234 && msg.ack_bitmap == 0x5 &&
          msg.ack_has_snr && msg.ack_snr_db == 9 &&
          msg.ack_suggested_speed == 1);

    jl1_tx_options cq = chat_options("*", "");
    cq.type = JL1_TYPE_CQ;
    CHECK("cq decoded", roundtrip(tx, rx, &cq, &msg) == 1);
    CHECK("cq fields", msg.type == JL1_TYPE_CQ &&
          strcmp(msg.grid, "JO22NC") == 0);
    jl1_destroy(tx);
    jl1_destroy(rx);
}

static void test_fragmentation(void)
{
    jl1_ctx *tx = make_ctx("PD1ABC", NULL, JL1_SPEED_FAST, NULL, 0);
    jl1_ctx *rx = make_ctx("PD1XYZ", NULL, JL1_SPEED_FAST, NULL, 0);
    char text[1000];
    memset(text, 'A', sizeof(text) - 1);
    text[sizeof(text) - 1] = '\0';
    for (int i = 0; i < 999; i += 10) text[i] = '0' + (i / 10) % 10;
    jl1_tx_options options = chat_options("PD1XYZ", text);
    jl1_message msg;
    CHECK("fragmented decoded", roundtrip(tx, rx, &options, &msg) == 1);
    CHECK("fragmented text intact", strcmp(msg.text, text) == 0 &&
          msg.frag_count == 6);
    jl1_destroy(tx);
    jl1_destroy(rx);
}

static void test_encryption(void)
{
    /* Shared app/firmware test vector (Jl1Crypto): PBKDF2 key for
     * passphrase "jungle-test-key". */
    uint8_t key[JL1_KEY_LEN];
    CHECK("derive key", jl1_derive_key("jungle-test-key", key) == JL1_OK);
    static const uint8_t expected_key[JL1_KEY_LEN] = {
        0x59,0x79,0xf6,0xdf,0xb2,0xdb,0x63,0xc9,0xf4,0x7a,0x2d,0x15,
        0xc5,0xb8,0xdd,0x66,0x95,0x16,0x99,0x02,0x01,0x67,0x80,0x37,
        0xc9,0x93,0xa4,0x13,0x86,0x50,0xfa,0xc5
    };
    CHECK("derived key matches Java vector",
          memcmp(key, expected_key, JL1_KEY_LEN) == 0);

    jl1_ctx *tx = make_ctx("PD1ABC", "JO22NC", JL1_SPEED_NORMAL,
                           "jungle-test-key", 1);
    jl1_ctx *rx = make_ctx("PD1XYZ", NULL, JL1_SPEED_NORMAL,
                           "jungle-test-key", 0);
    jl1_ctx *rx_wrong = make_ctx("PD1XYZ", NULL, JL1_SPEED_NORMAL,
                                 "wrong-passphrase", 0);
    jl1_ctx *rx_nokey = make_ctx("PD1XYZ", NULL, JL1_SPEED_NORMAL,
                                 NULL, 0);
    jl1_tx_options options = chat_options("PD1XYZ", "secret banana");
    options.msg_id = 0x1234;
    jl1_message msg;
    CHECK("encrypted decoded", roundtrip(tx, rx, &options, &msg) == 1);
    CHECK("encrypted fields", msg.encrypted && msg.decrypted &&
          strcmp(msg.text, "secret banana") == 0 &&
          strcmp(msg.grid, "JO22NC") == 0 &&
          strcmp(msg.enc_prefix, "PD1ABC JO22NC ") == 0);

    CHECK("wrong key decoded as locked",
          roundtrip(tx, rx_wrong, &options, &msg) == 1);
    CHECK("wrong key not decrypted", msg.encrypted && !msg.decrypted &&
          strstr(msg.text, "Encrypted message") != NULL &&
          strcmp(msg.grid, "JO22NC") == 0);

    CHECK("no key decoded as locked",
          roundtrip(tx, rx_nokey, &options, &msg) == 1);
    CHECK("no key not decrypted", msg.encrypted && !msg.decrypted);

    /* Too-long encrypted text is refused, never truncated. */
    char long_text[200];
    memset(long_text, 'x', sizeof(long_text) - 1);
    long_text[sizeof(long_text) - 1] = '\0';
    jl1_tx_options too_long = chat_options("PD1XYZ", long_text);
    size_t count = 0;
    CHECK("encrypted too long refused",
          jl1_encode(tx, &too_long, NULL, 0, &count, NULL) ==
          JL1_ERR_TOO_LARGE);
    jl1_destroy(tx);
    jl1_destroy(rx);
    jl1_destroy(rx_wrong);
    jl1_destroy(rx_nokey);
}

static void test_relay(void)
{
    jl1_ctx *tx = make_ctx("PD1ABC", "JO22NC", JL1_SPEED_NORMAL, NULL, 0);
    jl1_ctx *rx = make_ctx("PD1XYZ", NULL, JL1_SPEED_NORMAL, NULL, 0);
    jl1_relay relay;
    memset(&relay, 0, sizeof(relay));
    relay.hop_count = 2;
    relay.hop_limit = 4;
    snprintf(relay.origin, sizeof(relay.origin), "PD1ABC");
    snprintf(relay.last_relay, sizeof(relay.last_relay), "PD1RPT");
    snprintf(relay.path[0], sizeof(relay.path[0]), "PD1GW1");
    snprintf(relay.path[1], sizeof(relay.path[1]), "PD1RPT");
    relay.path_count = 2;
    relay.origin_msg = 0x1234;
    relay.has_rx_snr = 1;
    relay.rx_snr_db = 7;
    relay.freq_hz = 434750000;
    relay.timestamp = 1767000000;
    relay.role = 1; /* repeater */
    jl1_tx_options options = chat_options("PD1XYZ", "via repeater");
    options.relay = &relay;
    jl1_message msg;
    CHECK("relay decoded", roundtrip(tx, rx, &options, &msg) == 1);
    CHECK("relay fields", msg.has_relay &&
          (msg.flags & JL1_FLAG_RELAYED) != 0 &&
          (msg.flags & JL1_FLAG_EXT_TRAILER) != 0 &&
          msg.relay.hop_count == 2 && msg.relay.hop_limit == 4 &&
          strcmp(msg.relay.origin, "PD1ABC") == 0 &&
          strcmp(msg.relay.last_relay, "PD1RPT") == 0 &&
          msg.relay.path_count == 2 &&
          strcmp(msg.relay.path[0], "PD1GW1") == 0 &&
          msg.relay.origin_msg == 0x1234 &&
          msg.relay.has_rx_snr && msg.relay.rx_snr_db == 7 &&
          msg.relay.freq_hz == 434750000 &&
          msg.relay.timestamp == 1767000000 && msg.relay.role == 1 &&
          strcmp(msg.text, "via repeater") == 0);
    jl1_destroy(tx);
    jl1_destroy(rx);
}

static void test_corruption(void)
{
    /* Frame-level: a flipped payload byte must fail CRC32. */
    jl1_tx_options options = chat_options("PD1XYZ", "Hello");
    options.msg_id = 42;
    uint8_t frame[JL1_MAX_PACKET_BYTES];
    size_t frame_len = 0;
    CHECK("frame encode",
          jl1_frame_encode(&options, "PD1ABC", (const uint8_t *)"Hello", 5,
                           frame, sizeof(frame), &frame_len) == JL1_OK);
    jl1_message msg;
    uint8_t payload[JL1_MAX_PACKET_BYTES];
    size_t payload_len = 0;
    CHECK("frame decode",
          jl1_frame_decode(frame, frame_len, &msg, payload,
                           sizeof(payload), &payload_len) == JL1_OK &&
          payload_len == 5 && memcmp(payload, "Hello", 5) == 0);
    frame[frame_len - 6] ^= 0x01;
    CHECK("corrupted frame rejected",
          jl1_frame_decode(frame, frame_len, &msg, payload,
                           sizeof(payload), &payload_len) != JL1_OK);

    /* Audio-level: silence and pure noise decode to nothing. */
    jl1_ctx *rx = make_ctx("PD1XYZ", NULL, JL1_SPEED_NORMAL, NULL, 0);
    float silence[JL1_SAMPLE_RATE] = {0};
    CHECK("silence no decode", jl1_decode(rx, silence,
          JL1_SAMPLE_RATE) == 0);
    float noise[JL1_SAMPLE_RATE * 2];
    uint32_t state = 0x12345678;
    for (size_t i = 0; i < sizeof(noise) / sizeof(noise[0]); i++) {
        state = state * 1664525u + 1013904223u;
        noise[i] = ((state >> 8) / 16777216.0f - 0.5f) * 0.8f;
    }
    jl1_reset(rx);
    CHECK("noise no decode", jl1_decode(rx, noise,
          sizeof(noise) / sizeof(noise[0])) == 0);
    jl1_destroy(rx);
}

static void test_multiple_instances(void)
{
    /* Two decoders fed interleaved chunks of different packets. */
    jl1_ctx *tx_a = make_ctx("PD1ABC", NULL, JL1_SPEED_ROBUST, NULL, 0);
    jl1_ctx *tx_b = make_ctx("PD1DEF", NULL, JL1_SPEED_FAST, NULL, 0);
    jl1_ctx *rx_a = make_ctx("PD1XYZ", NULL, JL1_SPEED_ROBUST, NULL, 0);
    jl1_ctx *rx_b = make_ctx("PD1XYZ", NULL, JL1_SPEED_FAST, NULL, 0);
    jl1_tx_options opt_a = chat_options("PD1XYZ", "message A");
    jl1_tx_options opt_b = chat_options("PD1XYZ", "message B");
    size_t count_a = 0, count_b = 0;
    jl1_encode(tx_a, &opt_a, NULL, 0, &count_a, NULL);
    jl1_encode(tx_b, &opt_b, NULL, 0, &count_b, NULL);
    float *pcm_a = malloc(sizeof(float) * count_a);
    float *pcm_b = malloc(sizeof(float) * count_b);
    jl1_encode(tx_a, &opt_a, pcm_a, count_a, &count_a, NULL);
    jl1_encode(tx_b, &opt_b, pcm_b, count_b, &count_b, NULL);
    size_t chunk = 240, pos_a = 0, pos_b = 0;
    int decoded_a = 0, decoded_b = 0;
    while (pos_a < count_a || pos_b < count_b) {
        if (pos_a < count_a) {
            size_t n = count_a - pos_a < chunk ? count_a - pos_a : chunk;
            decoded_a += jl1_process_audio(rx_a, pcm_a + pos_a, n);
            pos_a += n;
        }
        if (pos_b < count_b) {
            size_t n = count_b - pos_b < chunk ? count_b - pos_b : chunk;
            decoded_b += jl1_process_audio(rx_b, pcm_b + pos_b, n);
            pos_b += n;
        }
    }
    decoded_a += jl1_flush(rx_a);
    decoded_b += jl1_flush(rx_b);
    jl1_message msg_a, msg_b;
    CHECK("instance A decoded", decoded_a == 1 &&
          jl1_poll(rx_a, &msg_a) == 1 &&
          strcmp(msg_a.text, "message A") == 0 &&
          strcmp(msg_a.src, "PD1ABC") == 0);
    CHECK("instance B decoded", decoded_b == 1 &&
          jl1_poll(rx_b, &msg_b) == 1 &&
          strcmp(msg_b.text, "message B") == 0 &&
          strcmp(msg_b.src, "PD1DEF") == 0);
    free(pcm_a);
    free(pcm_b);
    jl1_destroy(tx_a);
    jl1_destroy(tx_b);
    jl1_destroy(rx_a);
    jl1_destroy(rx_b);
}

static void test_streaming_and_reset(void)
{
    jl1_ctx *tx = make_ctx("PD1ABC", NULL, JL1_SPEED_NORMAL, NULL, 0);
    jl1_ctx *rx = make_ctx("PD1XYZ", NULL, JL1_SPEED_NORMAL, NULL, 0);
    jl1_tx_options options = chat_options("PD1XYZ", "streamed");
    size_t count = 0;
    jl1_encode(tx, &options, NULL, 0, &count, NULL);
    float *pcm = malloc(sizeof(float) * count);
    jl1_encode(tx, &options, pcm, count, &count, NULL);
    /* Tiny chunks, with leading silence. */
    float silence[6000] = {0};
    jl1_process_audio(rx, silence, 6000);
    int decoded = 0;
    for (size_t pos = 0; pos < count; pos += 97) {
        size_t n = count - pos < 97 ? count - pos : 97;
        decoded += jl1_process_audio(rx, pcm + pos, n);
    }
    jl1_message msg;
    CHECK("streaming decoded", decoded == 1 &&
          jl1_poll(rx, &msg) == 1 && strcmp(msg.text, "streamed") == 0);
    CHECK("snr available", !isnan(jl1_get_snr(rx)));
    jl1_reset(rx);
    CHECK("reset clears snr", isnan(jl1_get_snr(rx)));
    CHECK("reset clears queue", jl1_poll(rx, &msg) == 0);
    free(pcm);
    jl1_destroy(tx);
    jl1_destroy(rx);
}

int main(void)
{
    printf("libjl1 %s tests\n", jl1_version());
    test_identity();
    test_roundtrip_speeds();
    test_broadcast_and_ssid();
    test_frame_types();
    test_fragmentation();
    test_encryption();
    test_relay();
    test_corruption();
    test_multiple_instances();
    test_streaming_and_reset();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
