/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * libjl1 continuous-streaming proof tests.
 *
 * Proves the jl1_process_audio() guarantee integrators rely on
 * (Jungle SDR and other external hosts): 12 kHz PCM in arbitrary
 * block sizes, no known frame start, callback on each successful
 * decode, bounded memory over long streams, no duplicates and no
 * false callbacks in noise/silence. Fictitious callsigns only.
 * Part of libjl1 by DX Jungle (https://dxjungle.nl).
 */
#include "libjl1/jl1.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures = 0;
static int checks = 0;

#define CHECK(name, cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        printf("FAIL: %s (%s:%d)\n", name, __FILE__, __LINE__); \
    } \
} while (0)

/* ------------------------------------------------------------ utilities */
static uint32_t rng_state = 0x12345678u;
static uint32_t rng_next(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}
static double rng_uniform(void) /* [0,1) */
{
    return (rng_next() >> 8) * (1.0 / 16777216.0);
}
static double rng_gauss(void) /* approx N(0,1), deterministic */
{
    double u1 = rng_uniform() + 1e-12, u2 = rng_uniform();
    return sqrt(-2.0 * log(u1)) * cos(2.0 * 3.141592653589793 * u2);
}

#define MAX_RECORDED 64
typedef struct {
    int count;
    char text[MAX_RECORDED][256];
    char src[MAX_RECORDED][JL1_MAX_IDENTITY + 1];
    char dst[MAX_RECORDED][JL1_MAX_IDENTITY + 1];
    char grid[MAX_RECORDED][JL1_GRID_LEN + 1];
    int type[MAX_RECORDED];
    int speed[MAX_RECORDED];
    double snr[MAX_RECORDED];
    double cfo[MAX_RECORDED];
    long fed_at[MAX_RECORDED]; /* stream samples delivered when fired */
    long fed;                  /* set by feeder before each call */
    jl1_ctx *encode_in_cb;     /* if set, callback jl1_encode()s on it */
    int encode_in_cb_ok;
    jl1_ctx *feed_in_cb;       /* if set, callback feeds this ctx once */
    const float *feed_pcm;
    size_t feed_len;
} recorder;

static void on_message(void *user_data, const jl1_message *msg)
{
    recorder *r = user_data;
    if (r->count < MAX_RECORDED) {
        int i = r->count;
        snprintf(r->text[i], sizeof(r->text[i]), "%.255s", msg->text);
        snprintf(r->src[i], sizeof(r->src[i]), "%s", msg->src);
        snprintf(r->dst[i], sizeof(r->dst[i]), "%s", msg->dst);
        snprintf(r->grid[i], sizeof(r->grid[i]), "%s", msg->grid);
        r->type[i] = msg->type;
        r->speed[i] = msg->speed;
        r->snr[i] = msg->snr_db;
        r->cfo[i] = msg->freq_offset_hz;
        r->fed_at[i] = r->fed;
    }
    r->count++;
    if (r->encode_in_cb) {
        /* Documented as safe: build an ACK from inside the callback. */
        jl1_tx_options opts;
        memset(&opts, 0, sizeof(opts));
        opts.type = JL1_TYPE_ACK;
        opts.dst = msg->src;
        opts.speed = -1;
        opts.encrypt = -1;
        opts.ack_msg_id = msg->msg_id;
        opts.ack_bitmap = 1;
        opts.ack_suggested_speed = 255;
        float pcm[8192];
        size_t len = 0;
        r->encode_in_cb_ok =
            jl1_encode(r->encode_in_cb, &opts, pcm, 8192, &len, NULL) ==
                JL1_OK && len > 0;
        r->encode_in_cb = NULL;
    }
    if (r->feed_in_cb) {
        jl1_ctx *other = r->feed_in_cb;
        r->feed_in_cb = NULL;
        jl1_process_audio(other, r->feed_pcm, r->feed_len);
        jl1_flush(other);
    }
}

static jl1_ctx *make_rx(recorder *r)
{
    jl1_ctx *ctx = jl1_create();
    jl1_config config;
    memset(&config, 0, sizeof(config));
    config.callsign = "PD1XYZ";
    config.speed = JL1_SPEED_NORMAL;
    if (r) {
        config.on_message = on_message;
        config.user_data = r;
    }
    jl1_configure(ctx, &config);
    return ctx;
}

static jl1_ctx *make_tx(void)
{
    jl1_ctx *ctx = jl1_create();
    jl1_config config;
    memset(&config, 0, sizeof(config));
    config.callsign = "PD1ABC";
    config.grid = "JO22NC";
    config.speed = JL1_SPEED_NORMAL;
    jl1_configure(ctx, &config);
    return ctx;
}

/* Encode one CHAT frame; returns malloc'd PCM. */
static float *encode_chat(jl1_ctx *tx, const char *dst, const char *text,
                          int speed, size_t *len_out)
{
    jl1_tx_options opts;
    memset(&opts, 0, sizeof(opts));
    opts.type = JL1_TYPE_CHAT;
    opts.dst = dst;
    opts.text = text;
    opts.speed = speed;
    opts.encrypt = -1;
    size_t len = 0;
    if (jl1_encode(tx, &opts, NULL, 0, &len, NULL) != JL1_ERR_NO_SPACE)
        return NULL;
    float *pcm = malloc(sizeof(float) * len);
    if (jl1_encode(tx, &opts, pcm, len, &len, NULL) != JL1_OK) {
        free(pcm);
        return NULL;
    }
    *len_out = len;
    return pcm;
}

/* Growable stream builder. */
typedef struct { float *data; size_t len, cap; } stream;
static void stream_add(stream *s, const float *pcm, size_t n)
{
    if (s->len + n > s->cap) {
        s->cap = (s->len + n) * 2 + 1024;
        s->data = realloc(s->data, sizeof(float) * s->cap);
    }
    memcpy(s->data + s->len, pcm, sizeof(float) * n);
    s->len += n;
}
static void stream_silence(stream *s, size_t n)
{
    float *zeros = calloc(n ? n : 1, sizeof(float));
    stream_add(s, zeros, n);
    free(zeros);
}
static void stream_noise(stream *s, size_t n, double rms)
{
    float *buf = malloc(sizeof(float) * (n ? n : 1));
    for (size_t i = 0; i < n; i++) buf[i] = (float)(rng_gauss() * rms);
    stream_add(s, buf, n);
    free(buf);
}

/* Feed in fixed-size blocks; returns peak RX buffer occupancy seen. */
static size_t feed_blocks(jl1_ctx *rx, recorder *r, const float *pcm,
                          size_t len, size_t block)
{
    size_t peak = 0, pos = 0;
    while (pos < len) {
        size_t n = len - pos < block ? len - pos : block;
        if (r) r->fed = (long)(pos + n);
        jl1_process_audio(rx, pcm + pos, n);
        size_t buffered = jl1_rx_buffered(rx);
        if (buffered > peak) peak = buffered;
        pos += n;
    }
    return peak;
}

/* Feed in pseudo-random block sizes (1..5000), deterministic seed. */
static void feed_random_blocks(jl1_ctx *rx, recorder *r, const float *pcm,
                               size_t len, uint32_t seed)
{
    rng_state = seed;
    size_t pos = 0;
    while (pos < len) {
        size_t n = 1 + rng_next() % 5000;
        if (n > len - pos) n = len - pos;
        if (r) r->fed = (long)(pos + n);
        jl1_process_audio(rx, pcm + pos, n);
        pos += n;
    }
}

/* ------------------------------------------- 1. arbitrary block sizes */
static void test_arbitrary_blocks(jl1_ctx *tx)
{
    size_t l1, l2, l3;
    float *f1 = encode_chat(tx, "PD1XYZ", "Robust one", JL1_SPEED_ROBUST, &l1);
    float *f2 = encode_chat(tx, "*", "Normal two", JL1_SPEED_NORMAL, &l2);
    float *f3 = encode_chat(tx, "PD1XYZ", "Fast three", JL1_SPEED_FAST, &l3);
    stream s = {0};
    rng_state = 42;
    stream_silence(&s, 5000);
    stream_add(&s, f1, l1);
    stream_noise(&s, 3000, 0.03);
    stream_add(&s, f2, l2);
    stream_silence(&s, 2000);
    stream_add(&s, f3, l3);
    stream_silence(&s, 6000);

    const size_t blocks[] = {1, 7, 128, 333, 1024, 4096, 12000};
    for (size_t b = 0; b < sizeof(blocks) / sizeof(blocks[0]); b++) {
        recorder r = {0};
        jl1_ctx *rx = make_rx(&r);
        feed_blocks(rx, &r, s.data, s.len, blocks[b]);
        char name[80];
        snprintf(name, sizeof(name), "block=%zu: 3 callbacks, no flush",
                 blocks[b]);
        CHECK(name, r.count == 3);
        snprintf(name, sizeof(name), "block=%zu: identical order/text",
                 blocks[b]);
        CHECK(name, r.count == 3 &&
                    strcmp(r.text[0], "Robust one") == 0 &&
                    strcmp(r.text[1], "Normal two") == 0 &&
                    strcmp(r.text[2], "Fast three") == 0 &&
                    strcmp(r.src[0], "PD1ABC") == 0 &&
                    strcmp(r.dst[0], "PD1XYZ") == 0 &&
                    strcmp(r.dst[1], "*") == 0 &&
                    strcmp(r.grid[0], "JO22NC") == 0 &&
                    r.speed[0] == 0 && r.speed[1] == 1 && r.speed[2] == 2 &&
                    r.snr[0] > 0 && r.cfo[0] > -10 && r.cfo[0] < 10);
        /* Trailing audio must not re-report any frame. */
        stream tail = {0};
        rng_state = 7;
        stream_noise(&tail, 60000, 0.03);
        feed_blocks(rx, &r, tail.data, tail.len, 999);
        snprintf(name, sizeof(name), "block=%zu: no duplicates after",
                 blocks[b]);
        CHECK(name, r.count == 3);
        free(tail.data);
        jl1_destroy(rx);
    }

    /* Pseudo-random block sequence. */
    recorder r = {0};
    jl1_ctx *rx = make_rx(&r);
    feed_random_blocks(rx, &r, s.data, s.len, 0xC0FFEE);
    CHECK("random blocks: 3 callbacks identical",
          r.count == 3 && strcmp(r.text[0], "Robust one") == 0 &&
          strcmp(r.text[1], "Normal two") == 0 &&
          strcmp(r.text[2], "Fast three") == 0);
    jl1_destroy(rx);

    /* Poll-queue equivalence: no callback, drain with jl1_poll(). */
    jl1_ctx *poll_rx = make_rx(NULL);
    feed_blocks(poll_rx, NULL, s.data, s.len, 333);
    jl1_message msg;
    int polled = 0;
    char texts[3][256] = {{0}};
    while (jl1_poll(poll_rx, &msg) && polled < 3)
        snprintf(texts[polled++], 256, "%.255s", msg.text);
    CHECK("poll equivalence: same 3 messages",
          polled == 3 && strcmp(texts[0], "Robust one") == 0 &&
          strcmp(texts[1], "Normal two") == 0 &&
          strcmp(texts[2], "Fast three") == 0);
    jl1_destroy(poll_rx);

    free(f1); free(f2); free(f3); free(s.data);
}

/* --------------------------------------------- 2. unknown frame start */
static void test_unknown_start(jl1_ctx *tx)
{
    size_t flen;
    float *frame = encode_chat(tx, "PD1XYZ", "Offset test",
                               JL1_SPEED_NORMAL, &flen);
    const size_t offsets[] = {0, 1, 12345, 100000};
    long worst_latency = 0;
    for (int noise = 0; noise < 2; noise++) {
        for (size_t o = 0; o < sizeof(offsets) / sizeof(offsets[0]); o++) {
            stream s = {0};
            rng_state = 1000 + (uint32_t)offsets[o];
            if (noise) stream_noise(&s, offsets[o], 0.03);
            else stream_silence(&s, offsets[o]);
            size_t frame_at = s.len;
            stream_add(&s, frame, flen);
            if (noise) stream_noise(&s, 24000, 0.03);
            else stream_silence(&s, 24000);
            recorder r = {0};
            jl1_ctx *rx = make_rx(&r);
            feed_blocks(rx, &r, s.data, s.len, 333);
            char name[96];
            snprintf(name, sizeof(name),
                     "offset %zu in %s: callback without flush",
                     offsets[o], noise ? "noise" : "silence");
            CHECK(name, r.count == 1 &&
                        strcmp(r.text[0], "Offset test") == 0);
            if (r.count == 1) {
                /* Payload end = frame start + waveform - trailing guard. */
                long payload_end = (long)(frame_at + flen - 360);
                long latency = r.fed_at[0] - payload_end;
                if (latency > worst_latency) worst_latency = latency;
                snprintf(name, sizeof(name),
                         "offset %zu in %s: latency %ld <= 320+block",
                         offsets[o], noise ? "noise" : "silence", latency);
                CHECK(name, latency <= 320 + 333);
            }
            jl1_destroy(rx);
            free(s.data);
        }
    }
    printf("info: worst callback latency (333-sample blocks): %ld samples "
           "(%.1f ms of audio past payload end)\n",
           worst_latency, worst_latency * 1000.0 / JL1_SAMPLE_RATE);
    free(frame);
}

/* ------------------------------------------- 3. continuous mixed stream */
static void test_continuous(jl1_ctx *tx)
{
    struct { const char *dst, *text; int speed; size_t gap; int noise; }
    plan[] = {
        {"PD1XYZ", "Frame A robust", JL1_SPEED_ROBUST, 0, 0},
        {"*",      "Frame B normal", JL1_SPEED_NORMAL, 100, 0},
        {"PD1XYZ", "Frame C fast",   JL1_SPEED_FAST,   1200, 1},
        {"*",      "Frame D robust", JL1_SPEED_ROBUST, 12000, 1},
        {"PD1XYZ", "Frame E normal", JL1_SPEED_NORMAL, 0, 0},
        {"*",      "Frame F fast",   JL1_SPEED_FAST,   0, 0},
    };
    stream s = {0};
    rng_state = 99;
    stream_noise(&s, 8000, 0.03);
    for (size_t i = 0; i < sizeof(plan) / sizeof(plan[0]); i++) {
        size_t len;
        float *f = encode_chat(tx, plan[i].dst, plan[i].text,
                               plan[i].speed, &len);
        stream_add(&s, f, len);
        free(f);
        if (plan[i].noise) stream_noise(&s, plan[i].gap, 0.03);
        else stream_silence(&s, plan[i].gap);
    }
    stream_silence(&s, 12000);
    recorder r = {0};
    jl1_ctx *rx = make_rx(&r);
    feed_random_blocks(rx, &r, s.data, s.len, 0xBADC0DE);
    CHECK("continuous mixed: all 6 in order, no duplicates",
          r.count == 6);
    int order_ok = r.count == 6;
    for (size_t i = 0; order_ok && i < 6; i++)
        order_ok = strcmp(r.text[i], plan[i].text) == 0 &&
                   r.speed[i] == plan[i].speed;
    CHECK("continuous mixed: texts/speeds match plan", order_ok);
    jl1_destroy(rx);
    free(s.data);

    /* Minimum gap: strip both 30 ms guards, butt payloads together. */
    size_t la, lb;
    float *a = encode_chat(tx, "PD1XYZ", "No gap A", JL1_SPEED_NORMAL, &la);
    float *b = encode_chat(tx, "PD1XYZ", "No gap B", JL1_SPEED_FAST, &lb);
    stream g = {0};
    stream_silence(&g, 4000);
    stream_add(&g, a + 360, la - 720); /* preamble..payload end */
    stream_add(&g, b + 360, lb - 720); /* zero silence between */
    stream_silence(&g, 12000);
    recorder gr = {0};
    jl1_ctx *grx = make_rx(&gr);
    feed_blocks(grx, &gr, g.data, g.len, 128);
    CHECK("zero gap (guards stripped): both decode",
          gr.count == 2 && strcmp(gr.text[0], "No gap A") == 0 &&
          strcmp(gr.text[1], "No gap B") == 0);
    printf("info: minimum inter-frame gap that works: 0 samples beyond "
           "the waveform (guards stripped, payloads butted)\n");
    jl1_destroy(grx);
    free(a); free(b); free(g.data);
}

static void test_noise_silence_no_false(jl1_ctx *tx)
{
    /* 60 s noise, then a frame must still decode; 60 s silence. */
    stream s = {0};
    rng_state = 2024;
    stream_noise(&s, 60 * JL1_SAMPLE_RATE, 0.05);
    recorder r = {0};
    jl1_ctx *rx = make_rx(&r);
    size_t peak = feed_blocks(rx, &r, s.data, s.len, 1024);
    CHECK("60 s noise (RMS 0.05): no false callbacks", r.count == 0);
    CHECK("60 s noise: buffer bounded", peak <= JL1_RX_BUFFER_MAX_SAMPLES);
    printf("info: peak RX buffer during 60 s noise: %zu samples\n", peak);
    size_t flen;
    float *frame = encode_chat(tx, "PD1XYZ", "After noise",
                               JL1_SPEED_ROBUST, &flen);
    stream tail = {0};
    stream_add(&tail, frame, flen);
    stream_silence(&tail, 12000);
    feed_blocks(rx, &r, tail.data, tail.len, 1024);
    CHECK("frame after 60 s noise decodes",
          r.count == 1 && strcmp(r.text[0], "After noise") == 0);
    jl1_destroy(rx);
    free(s.data); free(tail.data); free(frame);

    stream z = {0};
    stream_silence(&z, 60 * JL1_SAMPLE_RATE);
    recorder zr = {0};
    jl1_ctx *zrx = make_rx(&zr);
    peak = feed_blocks(zrx, &zr, z.data, z.len, 4096);
    CHECK("60 s silence: no false callbacks", zr.count == 0);
    printf("info: peak RX buffer during 60 s silence: %zu samples\n", peak);
    jl1_destroy(zrx);
    free(z.data);
}

/* ------------------------------------------------- 4. long-running/bounds */
static long rss_kb(void)
{
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return -1;
    char line[128];
    long kb = -1;
    while (fgets(line, sizeof(line), f))
        if (sscanf(line, "VmRSS: %ld kB", &kb) == 1) break;
    fclose(f);
    return kb;
}

static void test_long_running(jl1_ctx *tx)
{
    /* ~3 minutes: noise with a frame every 20 s, 128-sample blocks. */
    stream s = {0};
    rng_state = 555;
    char expect[9][64];
    for (int i = 0; i < 9; i++) {
        stream_noise(&s, 20 * JL1_SAMPLE_RATE, 0.04);
        snprintf(expect[i], sizeof(expect[i]), "Beacon %d", i);
        size_t len;
        float *f = encode_chat(tx, "*", expect[i], i % 3, &len);
        stream_add(&s, f, len);
        free(f);
    }
    stream_noise(&s, 12000, 0.04);
    recorder r = {0};
    jl1_ctx *rx = make_rx(&r);
    long rss_before = rss_kb();
    size_t peak = feed_blocks(rx, &r, s.data, s.len, 128);
    long rss_after = rss_kb();
    CHECK("3 min stream: all 9 periodic frames, in order", r.count == 9);
    int ok = r.count == 9;
    for (int i = 0; ok && i < 9; i++)
        ok = strcmp(r.text[i], expect[i]) == 0;
    CHECK("3 min stream: texts match", ok);
    CHECK("3 min stream: buffer bounded by cap",
          peak <= JL1_RX_BUFFER_MAX_SAMPLES);
    printf("info: 3 min stream (%zu samples, 128-blocks): peak RX buffer "
           "%zu samples, RSS %ld -> %ld kB\n",
           s.len, peak, rss_before, rss_after);
    jl1_destroy(rx);
    free(s.data);

    /* Frame straddling internal boundaries: long noise (buffer trims
     * repeatedly), then a long Robust frame in 7-sample blocks. */
    char long_text[171];
    memset(long_text, 'x', 170);
    long_text[170] = '\0';
    memcpy(long_text, "Long robust frame ", 18);
    size_t flen;
    float *frame = encode_chat(tx, "PD1XYZ", long_text,
                               JL1_SPEED_ROBUST, &flen);
    stream t = {0};
    rng_state = 31337;
    stream_noise(&t, 200000, 0.03);
    stream_add(&t, frame, flen);
    stream_noise(&t, 24000, 0.03);
    recorder tr = {0};
    jl1_ctx *trx = make_rx(&tr);
    peak = feed_blocks(trx, &tr, t.data, t.len, 7);
    CHECK("long robust frame after 200k noise, 7-blocks: decodes",
          tr.count == 1 && strcmp(tr.text[0], long_text) == 0);
    printf("info: long-frame peak RX buffer: %zu samples "
           "(frame waveform %zu)\n", peak, flen);
    jl1_destroy(trx);
    free(t.data); free(frame);

    /* One giant block: > cap, frames at start/middle/end. Nothing may
     * be dropped to enforce the buffer bound. */
    stream big = {0};
    rng_state = 777;
    const char *names[3] = {"Giant start", "Giant middle", "Giant end"};
    for (int i = 0; i < 3; i++) {
        size_t len;
        float *f = encode_chat(tx, "PD1XYZ", names[i], JL1_SPEED_NORMAL,
                               &len);
        stream_add(&big, f, len);
        free(f);
        stream_noise(&big, 60000, 0.03);
    }
    recorder br = {0};
    jl1_ctx *brx = make_rx(&br);
    br.fed = (long)big.len;
    int delivered = jl1_process_audio(brx, big.data, big.len);
    CHECK("single giant block (>cap): all 3 frames decode",
          delivered == 3 && br.count == 3 &&
          strcmp(br.text[0], names[0]) == 0 &&
          strcmp(br.text[1], names[1]) == 0 &&
          strcmp(br.text[2], names[2]) == 0);
    printf("info: giant block was %zu samples in one call (cap %d)\n",
           big.len, JL1_RX_BUFFER_MAX_SAMPLES);
    jl1_destroy(brx);
    free(big.data);
}

/* ------------------------------------- 5/6. callback semantics, reset etc */
static void test_callback_semantics(jl1_ctx *tx)
{
    size_t la, lb;
    float *a = encode_chat(tx, "PD1XYZ", "Callback fields",
                           JL1_SPEED_NORMAL, &la);
    float *b = encode_chat(tx, "*", "Nested other ctx",
                           JL1_SPEED_FAST, &lb);
    stream sa = {0}, sb = {0};
    stream_silence(&sa, 3000);
    stream_add(&sa, a, la);
    stream_silence(&sa, 12000);
    stream_silence(&sb, 3000);
    stream_add(&sb, b, lb);
    stream_silence(&sb, 12000);

    recorder ra = {0}, rb = {0};
    jl1_ctx *rxa = make_rx(&ra);
    jl1_ctx *rxb = make_rx(&rb);
    ra.encode_in_cb = rxa;      /* jl1_encode on same ctx in callback */
    ra.feed_in_cb = rxb;        /* feed other ctx from callback */
    ra.feed_pcm = sb.data;
    ra.feed_len = sb.len;
    feed_blocks(rxa, &ra, sa.data, sa.len, 256);
    CHECK("callback: complete fields",
          ra.count == 1 && ra.type[0] == JL1_TYPE_CHAT &&
          strcmp(ra.src[0], "PD1ABC") == 0 &&
          strcmp(ra.dst[0], "PD1XYZ") == 0 &&
          strcmp(ra.grid[0], "JO22NC") == 0 &&
          strcmp(ra.text[0], "Callback fields") == 0 &&
          ra.speed[0] == JL1_SPEED_NORMAL && ra.snr[0] > 0);
    CHECK("callback: jl1_encode on same ctx inside callback works",
          ra.encode_in_cb_ok == 1);
    CHECK("callback: feeding other ctx inside callback works",
          rb.count == 1 && strcmp(rb.text[0], "Nested other ctx") == 0);
    jl1_destroy(rxa);
    jl1_destroy(rxb);
    free(a); free(b); free(sa.data); free(sb.data);
}

static void test_reset_and_two_contexts(jl1_ctx *tx)
{
    size_t la, lb;
    float *a = encode_chat(tx, "PD1XYZ", "Partial then reset",
                           JL1_SPEED_ROBUST, &la);
    float *b = encode_chat(tx, "PD1XYZ", "Clean after reset",
                           JL1_SPEED_NORMAL, &lb);
    recorder r = {0};
    jl1_ctx *rx = make_rx(&r);
    feed_blocks(rx, &r, a, la / 2, 128); /* partial frame */
    jl1_reset(rx);
    stream s = {0};
    stream_silence(&s, 2000);
    stream_add(&s, b, lb);
    stream_silence(&s, 12000);
    feed_blocks(rx, &r, s.data, s.len, 128);
    CHECK("partial frame + reset + new frame: only new decodes",
          r.count == 1 && strcmp(r.text[0], "Clean after reset") == 0);
    jl1_destroy(rx);
    free(s.data);

    /* Destroy mid-frame must not crash. */
    recorder dr = {0};
    jl1_ctx *drx = make_rx(&dr);
    feed_blocks(drx, &dr, a, la / 2, 333);
    jl1_destroy(drx);
    CHECK("destroy mid-frame: no crash, no callback", dr.count == 0);

    /* Two contexts, interleaved arbitrary blocks, independent streams. */
    stream s1 = {0}, s2 = {0};
    rng_state = 11;
    stream_noise(&s1, 7000, 0.03);
    stream_add(&s1, a, la);
    stream_silence(&s1, 12000);
    stream_silence(&s2, 1234);
    stream_add(&s2, b, lb);
    stream_noise(&s2, 12000, 0.03);
    recorder r1 = {0}, r2 = {0};
    jl1_ctx *rx1 = make_rx(&r1);
    jl1_ctx *rx2 = make_rx(&r2);
    rng_state = 0xFEED;
    size_t p1 = 0, p2 = 0;
    while (p1 < s1.len || p2 < s2.len) {
        if (p1 < s1.len) {
            size_t n = 1 + rng_next() % 3000;
            if (n > s1.len - p1) n = s1.len - p1;
            r1.fed = (long)(p1 + n);
            jl1_process_audio(rx1, s1.data + p1, n);
            p1 += n;
        }
        if (p2 < s2.len) {
            size_t n = 1 + rng_next() % 3000;
            if (n > s2.len - p2) n = s2.len - p2;
            r2.fed = (long)(p2 + n);
            jl1_process_audio(rx2, s2.data + p2, n);
            p2 += n;
        }
    }
    CHECK("two contexts interleaved: independent decodes",
          r1.count == 1 && strcmp(r1.text[0], "Partial then reset") == 0 &&
          r2.count == 1 && strcmp(r2.text[0], "Clean after reset") == 0);
    jl1_destroy(rx1);
    jl1_destroy(rx2);
    free(a); free(b); free(s1.data); free(s2.data);
}

static void test_tiny_block_cpu(jl1_ctx *tx)
{
    /* 1-sample blocks must not rescan the buffer per sample: a long
     * Robust frame and 60 s of noise, one sample per call. */
    char long_text[171];
    memset(long_text, 'y', 170);
    long_text[170] = '\0';
    size_t flen;
    float *frame = encode_chat(tx, "PD1XYZ", long_text,
                               JL1_SPEED_ROBUST, &flen);
    stream s = {0};
    rng_state = 4242;
    stream_noise(&s, 60 * JL1_SAMPLE_RATE, 0.04);
    stream_add(&s, frame, flen);
    stream_silence(&s, 12000);
    recorder r = {0};
    jl1_ctx *rx = make_rx(&r);
    clock_t t0 = clock();
    feed_blocks(rx, &r, s.data, s.len, 1);
    double secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    CHECK("1-sample blocks: frame after 60 s noise decodes once",
          r.count == 1 && strcmp(r.text[0], long_text) == 0);
    CHECK("1-sample blocks: CPU sane (<5 s for 62 s of audio)", secs < 5.0);
    printf("info: %zu samples fed 1-by-1 in %.2f s CPU\n", s.len, secs);
    jl1_destroy(rx);
    free(s.data); free(frame);
}

int main(void)
{
    jl1_ctx *tx = make_tx();
    test_arbitrary_blocks(tx);
    test_unknown_start(tx);
    test_continuous(tx);
    test_noise_silence_no_false(tx);
    test_long_running(tx);
    test_callback_semantics(tx);
    test_reset_and_two_contexts(tx);
    test_tiny_block_cpu(tx);
    jl1_destroy(tx);
    printf("streaming: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
