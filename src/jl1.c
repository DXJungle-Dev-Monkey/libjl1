/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * libjl1 public API: context, message encode (with fragmentation,
 * optional payload encryption and relay trailer) and streaming decode
 * (with fragment reassembly). DX Jungle -- https://dxjungle.nl.
 *
 * The DSP/protocol core is separate from user interface, audio
 * devices, network, PTT and CAT: the host feeds PCM in and takes PCM
 * out. No global mutable state; multiple contexts run independently.
 */
#include "jl1_internal.h"
#include <math.h>
#include <stdio.h>

/* Streaming RX bounds (see jl1.h "Continuous streaming" guarantee).
 * The largest possible packet needs 76800 samples (512 bytes, Robust:
 * (2+3+235) symbols x 320); the buffer cap leaves headroom for the
 * preamble search offset, so a frame straddling any internal boundary
 * is held whole. Input blocks of any size are appended in slices and
 * scanned between slices, so no audio is ever dropped to enforce the
 * cap. */
#define JL1_RX_CAP_SAMPLES 96000 /* 8 s at 12 kHz, hard bound */
#define JL1_RX_KEEP_SAMPLES 3600 /* 0.3 s retained after a fruitless
                                   scan: a preamble/header that started
                                   near the buffer end survives */
#define JL1_RX_MIN_SCAN 1920     /* 6 symbols: demodulator minimum */
#define JL1_RX_SLICE_SAMPLES 4096 /* max append between scans */
#define JL1_RX_SCAN_STEP 320     /* rescan after 1 symbol of new audio:
                                   bounds callback latency (see jl1.h) */
#define JL1_QUEUE_SIZE 8
#define JL1_MAX_PARTIALS 4
#define JL1_FRAGMENT_GAP_SAMPLES 1200 /* 100 ms between fragments */

typedef struct {
    int used;
    char src[JL1_MAX_IDENTITY + 1];
    char dst[JL1_MAX_IDENTITY + 1];
    int type;
    int flags;
    uint16_t session_id;
    uint16_t msg_id;
    int frag_count;
    int broadcast;
    int has_relay;
    jl1_relay relay;
    uint32_t bitmap;
    uint8_t data[JL1_MAX_MESSAGE_BYTES];
    size_t frag_len[JL1_MAX_FRAGMENTS];
} partial;

struct jl1_ctx {
    char callsign[JL1_MAX_IDENTITY + 1];
    char grid[JL1_GRID_LEN + 1];
    int speed;
    uint8_t key[JL1_KEY_LEN];
    int has_key;
    int encryption_enabled;
    jl1_message_cb on_message;
    void *user_data;
    uint16_t next_msg_id;
    float *rx_buffer;
    size_t rx_len;
    size_t rx_cap;
    size_t rx_pending_needed; /* >0: a valid header was seen; do not
                                 rescan until rx_len reaches this many
                                 samples (the packet end). Prevents
                                 rescanning the whole buffer for every
                                 tiny input block during a long frame. */
    size_t rx_since_scan;     /* samples appended since last scan */
    jl1_message queue[JL1_QUEUE_SIZE];
    int queue_head;
    int queue_count;
    partial partials[JL1_MAX_PARTIALS];
    double last_snr_db;
    double last_freq_offset_hz;
    int have_rx_stats;
};

const char *jl1_version(void)
{
    return JL1_VERSION_STRING;
}

jl1_ctx *jl1_create(void)
{
    jl1_ctx *ctx = calloc(1, sizeof(jl1_ctx));
    if (!ctx) return NULL;
    ctx->speed = JL1_SPEED_NORMAL;
    ctx->next_msg_id = 1;
    ctx->rx_since_scan = JL1_RX_SCAN_STEP; /* first scan is prompt */
    ctx->last_snr_db = NAN;
    ctx->last_freq_offset_hz = NAN;
    return ctx;
}

int jl1_configure(jl1_ctx *ctx, const jl1_config *config)
{
    if (!ctx || !config) return JL1_ERR_INVALID;
    if (config->speed < 0 || config->speed > 2) return JL1_ERR_INVALID;
    ctx->callsign[0] = '\0';
    if (config->callsign && config->callsign[0]) {
        if (jl1_normalize_identity(config->callsign, ctx->callsign,
                                   sizeof(ctx->callsign)) != JL1_OK ||
            !jl_identity_valid_src(ctx->callsign))
            return JL1_ERR_INVALID;
    }
    ctx->grid[0] = '\0';
    if (config->grid && config->grid[0]) {
        char grid[JL1_GRID_LEN + 1];
        size_t n = strlen(config->grid);
        if (n > JL1_GRID_LEN) return JL1_ERR_INVALID;
        for (size_t i = 0; i < n; i++) {
            char c = config->grid[i];
            grid[i] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
        grid[n] = '\0';
        if (!jl_grid_valid(grid)) return JL1_ERR_INVALID;
        memcpy(ctx->grid, grid, n + 1);
    }
    ctx->speed = config->speed;
    ctx->has_key = 0;
    ctx->encryption_enabled = config->encryption_enabled;
    if (config->key) {
        memcpy(ctx->key, config->key, JL1_KEY_LEN);
        ctx->has_key = 1;
    } else if (config->passphrase) {
        int rc = jl1_derive_key(config->passphrase, ctx->key);
        if (rc != JL1_OK) return rc;
        ctx->has_key = 1;
    }
    ctx->on_message = config->on_message;
    ctx->user_data = config->user_data;
    return JL1_OK;
}

void jl1_reset(jl1_ctx *ctx)
{
    if (!ctx) return;
    ctx->rx_len = 0;
    ctx->rx_pending_needed = 0;
    ctx->rx_since_scan = JL1_RX_SCAN_STEP;
    ctx->queue_head = 0;
    ctx->queue_count = 0;
    memset(ctx->partials, 0, sizeof(ctx->partials));
    ctx->last_snr_db = NAN;
    ctx->last_freq_offset_hz = NAN;
    ctx->have_rx_stats = 0;
}

void jl1_destroy(jl1_ctx *ctx)
{
    if (!ctx) return;
    free(ctx->rx_buffer);
    memset(ctx, 0, sizeof(*ctx));
    free(ctx);
}

double jl1_get_snr(const jl1_ctx *ctx)
{
    return ctx ? ctx->last_snr_db : NAN;
}

double jl1_get_freq_offset(const jl1_ctx *ctx)
{
    return ctx ? ctx->last_freq_offset_hz : NAN;
}

double jl1_net_bit_rate(jl1_speed speed)
{
    if (speed < 0 || speed > 2) return 0;
    double coded = jl_bits_per_symbol(speed) /
                   ((double)JL_SYMBOL_SAMPLES / JL1_SAMPLE_RATE);
    return coded / 2.0; /* rate-1/2 FEC */
}

double jl1_airtime_ms(size_t frame_bytes, jl1_speed speed)
{
    if (speed < 0 || speed > 2) return 0;
    size_t payload_symbols =
        ((frame_bytes * 8 + 6) * 2 + jl_bits_per_symbol(speed) - 1) /
        jl_bits_per_symbol(speed);
    size_t symbols = 2 + 3 + payload_symbols;
    return (double)symbols * JL_SYMBOL_SAMPLES / JL1_SAMPLE_RATE * 1000.0 +
           60.0;
}

int jl1_suggest_speed(double snr_db)
{
    if (isnan(snr_db) || isinf(snr_db)) return 255;
    if (snr_db >= 11) return 2;
    if (snr_db >= 6) return 1;
    return 0;
}

int jl1_modulate(const uint8_t *bytes, size_t len, jl1_speed speed,
                 float *out, size_t out_cap, size_t *out_len)
{
    return jl_modem_modulate(bytes, len, speed, out, out_cap, out_len);
}

int jl1_demodulate(const float *samples, size_t count,
                   uint8_t *bytes, size_t *len, int *speed,
                   double *snr_db, double *freq_offset_hz,
                   size_t *end_sample)
{
    if (!bytes) return JL1_ERR_INVALID;
    size_t start = 0, needed = 0;
    double sync = 0;
    int rc = jl_modem_demodulate(samples, count, bytes, len, speed, snr_db,
                                 freq_offset_hz, &start, end_sample, &sync,
                                 &needed);
    return rc == 1 ? JL1_OK : JL1_ERR_INVALID;
}

/* ------------------------------------------------------------------ TX */
/* Build one frame with explicit flags/fragment fields (the public
 * jl1_frame_encode covers the simple case). */
static int build_frame(int type, int flags, uint16_t session_id,
                       uint16_t msg_id, int frag_index, int frag_count,
                       const char *src, const char *dst,
                       const uint8_t *payload, size_t payload_len,
                       uint8_t *out, size_t *out_len)
{
    jl1_tx_options opts;
    memset(&opts, 0, sizeof(opts));
    opts.type = type;
    opts.dst = dst;
    opts.session_id = session_id;
    opts.msg_id = msg_id;
    int rc = jl1_frame_encode(&opts, src, payload, payload_len,
                              out, JL1_MAX_PACKET_BYTES, out_len);
    if (rc != JL1_OK) return rc;
    out[3] = (uint8_t)flags;
    out[8] = (uint8_t)frag_index;
    out[9] = (uint8_t)frag_count;
    uint32_t crc = jl_crc32(out, *out_len - 4);
    out[*out_len - 4] = (uint8_t)(crc >> 24);
    out[*out_len - 3] = (uint8_t)(crc >> 16);
    out[*out_len - 2] = (uint8_t)(crc >> 8);
    out[*out_len - 1] = (uint8_t)crc;
    return JL1_OK;
}

/* Append relay trailer to a payload; returns new length or 0. */
static size_t append_relay(uint8_t *payload, size_t len, size_t cap,
                           const jl1_relay *relay)
{
    uint8_t trailer[255];
    size_t tlen = jl_ext_encode(relay, trailer, sizeof(trailer));
    if (!tlen || len + tlen > cap) return 0;
    memcpy(payload + len, trailer, tlen);
    return len + tlen;
}

int jl1_encode(jl1_ctx *ctx, const jl1_tx_options *options,
               float *out, size_t out_cap, size_t *out_len,
               uint16_t *msg_id_out)
{
    if (!ctx || !options) return JL1_ERR_INVALID;
    int type = options->type ? options->type : JL1_TYPE_CHAT;
    int speed = options->speed >= 0 ? options->speed : ctx->speed;
    if (speed < 0 || speed > 2) return JL1_ERR_INVALID;
    const char *src_in = options->src && options->src[0]
                             ? options->src : ctx->callsign;
    char src[JL1_MAX_IDENTITY + 1];
    if (!src_in[0] ||
        jl1_normalize_identity(src_in, src, sizeof(src)) != JL1_OK ||
        !jl_identity_valid_src(src))
        return JL1_ERR_STATE;
    char dst[JL1_MAX_IDENTITY + 1];
    const char *dst_in = options->dst && options->dst[0] ? options->dst : "*";
    if (jl1_normalize_identity(dst_in, dst, sizeof(dst)) != JL1_OK)
        return JL1_ERR_INVALID;
    int broadcast = jl_is_broadcast_identity(dst);
    const char *grid = options->grid ? options->grid : ctx->grid;
    char grid_norm[JL1_GRID_LEN + 1] = "";
    if (grid[0]) {
        size_t n = strlen(grid);
        if (n > JL1_GRID_LEN) return JL1_ERR_INVALID;
        for (size_t i = 0; i < n; i++) {
            char c = grid[i];
            grid_norm[i] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
        }
        grid_norm[n] = '\0';
        if (!jl_grid_valid(grid_norm)) return JL1_ERR_INVALID;
    }
    int encrypt = options->encrypt >= 0 ? options->encrypt
                                        : ctx->encryption_enabled;
    if (encrypt && type != JL1_TYPE_CHAT && type != JL1_TYPE_CQ)
        encrypt = 0;
    if (encrypt && !ctx->has_key) return JL1_ERR_STATE;

    uint16_t msg_id = options->msg_id;
    int auto_msg_id = 0;
    if (!msg_id && (type == JL1_TYPE_CHAT || type == JL1_TYPE_CQ ||
                    type == JL1_TYPE_CONNECT)) {
        /* Peek only: a size-query call must not consume the id. The
         * counter advances once the encode actually succeeds. */
        msg_id = ctx->next_msg_id;
        auto_msg_id = 1;
    }
    if (msg_id_out) *msg_id_out = msg_id;

    /* Payloads per fragment. */
    uint8_t payloads[JL1_MAX_FRAGMENTS][JL1_MAX_PACKET_BYTES];
    size_t payload_lens[JL1_MAX_FRAGMENTS];
    int frag_count = 1;
    int base_flags = 0;
    if (broadcast && (type == JL1_TYPE_CHAT || type == JL1_TYPE_CQ ||
                      type == JL1_TYPE_HELLO))
        base_flags |= JL1_FLAG_BROADCAST;
    if (options->ack_requested && !broadcast)
        base_flags |= JL1_FLAG_ACK_REQUESTED;

    const char *text = options->text ? options->text : "";
    if (type == JL1_TYPE_HELLO || type == JL1_TYPE_CONNECT ||
        type == JL1_TYPE_CONNECT_ACK) {
        payload_lens[0] = jl_hello_payload(grid_norm, 0x07,
                                           JL1_MAX_FRAGMENT_DATA, text,
                                           payloads[0],
                                           sizeof(payloads[0]));
        if (!payload_lens[0]) return JL1_ERR_TOO_LARGE;
        msg_id = type == JL1_TYPE_HELLO ? 0 : msg_id;
        if (msg_id_out) *msg_id_out = msg_id;
    } else if (type == JL1_TYPE_ACK) {
        int suggested = options->ack_suggested_speed;
        payload_lens[0] = jl_ack_payload(options->ack_msg_id,
                                         options->ack_bitmap,
                                         options->ack_has_snr,
                                         options->ack_snr_db, suggested,
                                         payloads[0]);
    } else if (type == JL1_TYPE_PING || type == JL1_TYPE_PONG ||
               type == JL1_TYPE_BYE) {
        payload_lens[0] = 0;
        if (text[0]) { /* allow an info payload if the caller insists */
            size_t n = strlen(text);
            if (n > JL1_MAX_FRAGMENT_DATA) return JL1_ERR_TOO_LARGE;
            memcpy(payloads[0], text, n);
            payload_lens[0] = n;
        }
    } else if (encrypt) {
        /* Readable prefix: "SRC GRID " / "CQ SRC GRID " (grid optional). */
        char prefix[64];
        if (type == JL1_TYPE_CQ)
            snprintf(prefix, sizeof(prefix), "CQ %s%s%s ", src,
                     grid_norm[0] ? " " : "", grid_norm);
        else
            snprintf(prefix, sizeof(prefix), "%s%s%s ", src,
                     grid_norm[0] ? " " : "", grid_norm);
        uint8_t nonce[JL1_NONCE_LEN];
        if (options->nonce) memcpy(nonce, options->nonce, JL1_NONCE_LEN);
        else jl_random_bytes(nonce, JL1_NONCE_LEN);
        int rc = jl_encrypt_payload(ctx->key, prefix, text, src, dst,
                                    msg_id, type, nonce, payloads[0],
                                    sizeof(payloads[0]), &payload_lens[0]);
        if (rc != JL1_OK) return rc;
        base_flags |= JL1_FLAG_ENCRYPTED;
    } else {
        /* Plain CHAT/CQ text with the callsign/grid convention when a
         * grid is set; plain words otherwise (older clients). */
        char full[JL1_MAX_MESSAGE_BYTES + 64];
        if (grid_norm[0] && type == JL1_TYPE_CQ && !text[0]) {
            snprintf(full, sizeof(full), "CQ %s %s", src, grid_norm);
        } else if (grid_norm[0] && type == JL1_TYPE_CQ) {
            snprintf(full, sizeof(full), "CQ %s %s %s", src, grid_norm, text);
        } else if (grid_norm[0]) {
            snprintf(full, sizeof(full), "%s %s %s", src, text, grid_norm);
        } else {
            snprintf(full, sizeof(full), "%s", text);
        }
        size_t full_len = strlen(full);
        if (full_len == 0) return JL1_ERR_INVALID;
        if (full_len > JL1_MAX_MESSAGE_BYTES) return JL1_ERR_TOO_LARGE;
        frag_count = (int)((full_len + JL1_MAX_FRAGMENT_DATA - 1) /
                           JL1_MAX_FRAGMENT_DATA);
        if (frag_count > JL1_MAX_FRAGMENTS) return JL1_ERR_TOO_LARGE;
        for (int i = 0; i < frag_count; i++) {
            size_t at = (size_t)i * JL1_MAX_FRAGMENT_DATA;
            size_t n = full_len - at;
            if (n > JL1_MAX_FRAGMENT_DATA) n = JL1_MAX_FRAGMENT_DATA;
            memcpy(payloads[i], full + at, n);
            payload_lens[i] = n;
        }
    }

    if (options->relay) {
        for (int i = 0; i < frag_count; i++) {
            size_t n = append_relay(payloads[i], payload_lens[i],
                                    sizeof(payloads[i]), options->relay);
            if (!n) return JL1_ERR_TOO_LARGE;
            payload_lens[i] = n;
        }
        base_flags |= JL1_FLAG_RELAYED | JL1_FLAG_EXT_TRAILER;
    }

    /* Modulate fragments, concatenated with a silence gap. First pass
     * computes the total size so the no-space contract holds. */
    uint8_t frames[JL1_MAX_FRAGMENTS][JL1_MAX_PACKET_BYTES];
    size_t frame_lens[JL1_MAX_FRAGMENTS];
    size_t total = 0;
    for (int i = 0; i < frag_count; i++) {
        int flags = base_flags;
        if (i < frag_count - 1) flags |= JL1_FLAG_MORE_FRAGMENTS;
        int rc = build_frame(type, flags, options->session_id, msg_id,
                             i, frag_count, src, dst, payloads[i],
                             payload_lens[i], frames[i], &frame_lens[i]);
        if (rc != JL1_OK) return rc;
        size_t need = 0;
        jl_modem_modulate(frames[i], frame_lens[i], speed, NULL, 0, &need);
        total += need;
        if (i < frag_count - 1) total += JL1_FRAGMENT_GAP_SAMPLES;
    }
    if (out_len) *out_len = total;
    if (!out || out_cap < total) return JL1_ERR_NO_SPACE;
    if (auto_msg_id) {
        ctx->next_msg_id = (uint16_t)(ctx->next_msg_id + 1);
        if (!ctx->next_msg_id) ctx->next_msg_id = 1;
    }
    size_t pos = 0;
    for (int i = 0; i < frag_count; i++) {
        size_t need = 0;
        int rc = jl_modem_modulate(frames[i], frame_lens[i], speed,
                                   out + pos, out_cap - pos, &need);
        if (rc != JL1_OK) return rc;
        pos += need;
        if (i < frag_count - 1) {
            memset(out + pos, 0,
                   JL1_FRAGMENT_GAP_SAMPLES * sizeof(float));
            pos += JL1_FRAGMENT_GAP_SAMPLES;
        }
    }
    return JL1_OK;
}

/* ------------------------------------------------------------------ RX */
static void deliver(jl1_ctx *ctx, const jl1_message *msg)
{
    if (ctx->queue_count < JL1_QUEUE_SIZE) {
        int at = (ctx->queue_head + ctx->queue_count) % JL1_QUEUE_SIZE;
        ctx->queue[at] = *msg;
        ctx->queue_count++;
    }
    if (ctx->on_message) ctx->on_message(ctx->user_data, msg);
}

int jl1_poll(jl1_ctx *ctx, jl1_message *msg)
{
    if (!ctx || !msg || ctx->queue_count == 0) return 0;
    *msg = ctx->queue[ctx->queue_head];
    ctx->queue_head = (ctx->queue_head + 1) % JL1_QUEUE_SIZE;
    ctx->queue_count--;
    return 1;
}

/* Turn one decoded frame into a message event (reassembling CHAT
 * fragments). Returns 1 when a complete message was delivered. */
static int handle_frame(jl1_ctx *ctx, jl1_message *msg,
                        const uint8_t *payload, size_t payload_len)
{
    size_t core_len = payload_len;
    jl_relay_init(&msg->relay);
    msg->has_relay = jl_ext_parse(payload, payload_len, msg->flags,
                                  &msg->relay, &core_len);
    if ((msg->flags & JL1_FLAG_RELAYED) && !msg->has_relay) {
        /* Relayed flag without a valid trailer: still report relayed. */
        msg->has_relay = 1;
    }
    const uint8_t *core = payload;

    if (msg->type == JL1_TYPE_HELLO || msg->type == JL1_TYPE_CONNECT ||
        msg->type == JL1_TYPE_CONNECT_ACK) {
        char info[128] = "";
        if (jl_parse_hello_payload(core, core_len, msg->grid,
                                   sizeof(msg->grid), info, sizeof(info))) {
            snprintf(msg->text, sizeof(msg->text), "%s", info);
            snprintf(msg->raw_text, sizeof(msg->raw_text), "%s", info);
            msg->is_beacon = msg->type == JL1_TYPE_HELLO &&
                             strcmp(info, "JungleLink beacon") == 0;
        }
        deliver(ctx, msg);
        return 1;
    }
    if (msg->type == JL1_TYPE_ACK) {
        if (core_len >= 8) {
            msg->ack_msg_id = (uint16_t)((core[0] << 8) | core[1]);
            msg->ack_bitmap = ((uint32_t)core[2] << 24) |
                              ((uint32_t)core[3] << 16) |
                              ((uint32_t)core[4] << 8) | core[5];
            msg->ack_has_snr = core[6] != 0x80;
            msg->ack_snr_db = (int8_t)core[6];
            msg->ack_suggested_speed = core[7];
        }
        deliver(ctx, msg);
        return 1;
    }
    if (msg->type != JL1_TYPE_CHAT && msg->type != JL1_TYPE_CQ) {
        /* PING/PONG/BYE and reserved/unknown types: observed, reported,
         * never acted on automatically. */
        size_t n = core_len < sizeof(msg->raw_text) - 1
                       ? core_len : sizeof(msg->raw_text) - 1;
        memcpy(msg->raw_text, core, n);
        msg->raw_text[n] = '\0';
        snprintf(msg->text, sizeof(msg->text), "%s", msg->raw_text);
        deliver(ctx, msg);
        return 1;
    }

    /* CHAT/CQ: decrypt first when flagged (trailer already stripped). */
    char plain[JL1_MAX_MESSAGE_BYTES + 1];
    char enc_words[JL1_MAX_MESSAGE_BYTES + 1] = "";
    size_t plain_len;
    if (msg->encrypted) {
        char words[JL1_MAX_MESSAGE_BYTES + 1];
        msg->decrypted = jl_decrypt_payload(
            ctx->has_key ? ctx->key : NULL, core, core_len, msg->src,
            msg->dst, msg->msg_id, msg->type, msg->enc_prefix,
            sizeof(msg->enc_prefix), words, sizeof(words));
        if (msg->decrypted) {
            snprintf(enc_words, sizeof(enc_words), "%s", words);
            snprintf(plain, sizeof(plain), "%.63s%.4000s", msg->enc_prefix, words);
        } else {
            /* Locked placeholder, as in JL1 Chat. */
            snprintf(plain, sizeof(plain), "%s",
                     "\xF0\x9F\x94\x92 Encrypted message");
        }
        plain_len = strlen(plain);
    } else {
        plain_len = core_len < JL1_MAX_MESSAGE_BYTES
                        ? core_len : JL1_MAX_MESSAGE_BYTES;
        memcpy(plain, core, plain_len);
        plain[plain_len] = '\0';
    }

    if (msg->frag_count <= 1) {
        snprintf(msg->raw_text, sizeof(msg->raw_text), "%s", plain);
        jl_parse_text_convention(msg->src, msg->type, plain, msg->grid,
                                 sizeof(msg->grid), msg->text,
                                 sizeof(msg->text));
        if (msg->encrypted && msg->decrypted) {
            /* Words are known exactly; grid comes from the readable
             * prefix ("SRC GRID " / "CQ SRC GRID "). */
            char ignored[JL1_MAX_MESSAGE_BYTES + 1];
            jl_parse_text_convention(msg->src, msg->type, msg->enc_prefix,
                                     msg->grid, sizeof(msg->grid),
                                     ignored, sizeof(ignored));
            if (!msg->grid[0]) {
                /* Prefix without trailing words: grid is its last
                 * token; the convention parser needs a body, so retry
                 * with a dummy word appended. */
                char probe[80];
                snprintf(probe, sizeof(probe), "%sx", msg->enc_prefix);
                jl_parse_text_convention(msg->src, msg->type, probe,
                                         msg->grid, sizeof(msg->grid),
                                         ignored, sizeof(ignored));
            }
            snprintf(msg->text, sizeof(msg->text), "%s", enc_words);
        }
        if (msg->encrypted && !msg->decrypted) {
            /* Keep the placeholder as display text; grid from prefix. */
            snprintf(msg->text, sizeof(msg->text), "%s", plain);
            jl_parse_text_convention(msg->src, msg->type, msg->enc_prefix,
                                     msg->grid, sizeof(msg->grid),
                                     msg->raw_text, sizeof(msg->raw_text));
            snprintf(msg->raw_text, sizeof(msg->raw_text), "%s", plain);
        }
        deliver(ctx, msg);
        return 1;
    }

    /* Fragmented CHAT: reassemble per src+msg_id. */
    partial *slot = NULL;
    for (int i = 0; i < JL1_MAX_PARTIALS; i++) {
        if (ctx->partials[i].used &&
            strcmp(ctx->partials[i].src, msg->src) == 0 &&
            ctx->partials[i].msg_id == msg->msg_id) {
            slot = &ctx->partials[i];
            break;
        }
    }
    if (!slot) {
        for (int i = 0; i < JL1_MAX_PARTIALS; i++) {
            if (!ctx->partials[i].used) { slot = &ctx->partials[i]; break; }
        }
        if (!slot) slot = &ctx->partials[0]; /* evict oldest slot */
        memset(slot, 0, sizeof(*slot));
        slot->used = 1;
        snprintf(slot->src, sizeof(slot->src), "%s", msg->src);
        slot->msg_id = msg->msg_id;
        slot->frag_count = msg->frag_count;
        snprintf(slot->dst, sizeof(slot->dst), "%s", msg->dst);
        slot->type = msg->type;
        slot->flags = msg->flags;
        slot->session_id = msg->session_id;
        slot->broadcast = msg->broadcast;
        slot->has_relay = msg->has_relay;
        slot->relay = msg->relay;
    }
    if (slot->frag_count != msg->frag_count) return 0;
    size_t at = (size_t)msg->frag_index * JL1_MAX_FRAGMENT_DATA;
    if (at + plain_len > JL1_MAX_MESSAGE_BYTES) return 0;
    memcpy(slot->data + at, plain, plain_len);
    slot->frag_len[msg->frag_index] = plain_len;
    slot->bitmap |= 1u << msg->frag_index;
    uint32_t full = msg->frag_count >= 32 ? 0xffffffffu
                                          : ((1u << msg->frag_count) - 1);
    if ((slot->bitmap & full) != full) return 0;
    jl1_message complete;
    memset(&complete, 0, sizeof(complete));
    complete.type = slot->type;
    complete.flags = slot->flags;
    snprintf(complete.src, sizeof(complete.src), "%s", slot->src);
    snprintf(complete.dst, sizeof(complete.dst), "%s", slot->dst);
    complete.session_id = slot->session_id;
    complete.msg_id = slot->msg_id;
    complete.frag_count = slot->frag_count;
    complete.broadcast = slot->broadcast;
    complete.has_relay = slot->has_relay;
    complete.relay = slot->relay;
    complete.frag_index = msg->frag_index;
    complete.snr_db = msg->snr_db;
    complete.freq_offset_hz = msg->freq_offset_hz;
    complete.sync_quality = msg->sync_quality;
    complete.speed = msg->speed;
    size_t total = 0;
    for (int i = 0; i < slot->frag_count; i++) {
        memcpy(complete.raw_text + total,
               slot->data + (size_t)i * JL1_MAX_FRAGMENT_DATA,
               slot->frag_len[i]);
        total += slot->frag_len[i];
    }
    complete.raw_text[total] = '\0';
    jl_parse_text_convention(complete.src, complete.type,
                             complete.raw_text, complete.grid,
                             sizeof(complete.grid), complete.text,
                             sizeof(complete.text));
    slot->used = 0;
    deliver(ctx, &complete);
    return 1;
}

/* Scan the RX buffer once (looping while packets complete).
 * flush=0 is the continuous-streaming path: scans are scheduled so a
 * completed frame is reported within JL1_RX_SCAN_STEP samples of new
 * audio after its payload end, without rescanning on every tiny
 * block. flush=1 (end of stream) scans unconditionally. */
static int scan_rx(jl1_ctx *ctx, int flush)
{
    int delivered = 0;
    while (ctx->rx_len >= JL1_RX_MIN_SCAN) {
        if (!flush) {
            if (ctx->rx_pending_needed &&
                ctx->rx_len < ctx->rx_pending_needed)
                break; /* wait for the rest of this packet */
            if (ctx->rx_since_scan < JL1_RX_SCAN_STEP)
                break; /* not enough new audio to be worth a scan */
        }
        ctx->rx_pending_needed = 0;
        ctx->rx_since_scan = 0;
        uint8_t bytes[JL1_MAX_PACKET_BYTES];
        size_t len = 0, start = 0, end = 0, needed = 0;
        int speed = 0;
        double snr = 0, cfo = 0, sync = 0;
        int rc = jl_modem_demodulate(ctx->rx_buffer, ctx->rx_len, bytes,
                                     &len, &speed, &snr, &cfo, &start,
                                     &end, &sync, &needed);
        if (rc == 0) {
            /* No packet: discard all but the tail, in which a frame
             * may have started (its header cannot be complete yet, or
             * it would have been reported incomplete below). This is
             * what keeps noise/silence streaming memory-bounded. */
            if (ctx->rx_len > JL1_RX_KEEP_SAMPLES) {
                memmove(ctx->rx_buffer,
                        ctx->rx_buffer + (ctx->rx_len - JL1_RX_KEEP_SAMPLES),
                        JL1_RX_KEEP_SAMPLES * sizeof(float));
                ctx->rx_len = JL1_RX_KEEP_SAMPLES;
            }
            break;
        }
        if (rc < 0) { /* valid header, packet incomplete: hold it whole */
            if (start > 0) {
                memmove(ctx->rx_buffer, ctx->rx_buffer + start,
                        (ctx->rx_len - start) * sizeof(float));
                ctx->rx_len -= start;
                needed -= start;
            }
            ctx->rx_pending_needed = needed;
            break;
        }
        ctx->last_snr_db = snr;
        ctx->last_freq_offset_hz = cfo;
        ctx->have_rx_stats = 1;
        jl1_message msg;
        uint8_t payload[JL1_MAX_PACKET_BYTES];
        size_t payload_len = 0;
        if (jl1_frame_decode(bytes, len, &msg, payload, sizeof(payload),
                             &payload_len) == JL1_OK) {
            msg.speed = speed;
            msg.snr_db = snr;
            msg.freq_offset_hz = cfo;
            msg.sync_quality = sync;
            delivered += handle_frame(ctx, &msg, payload, payload_len);
        }
        /* Consume through the end of this packet (exactly-once: the
         * same frame can never be reported again) and keep scanning:
         * a back-to-back frame may already be fully buffered. */
        if (end >= ctx->rx_len) {
            ctx->rx_len = 0;
        } else {
            memmove(ctx->rx_buffer, ctx->rx_buffer + end,
                    (ctx->rx_len - end) * sizeof(float));
            ctx->rx_len -= end;
        }
        ctx->rx_since_scan = JL1_RX_SCAN_STEP; /* rescan immediately */
    }
    return delivered;
}

static int process_audio(jl1_ctx *ctx, const float *samples, size_t count,
                         int flush)
{
    if (!ctx || (!samples && count)) return JL1_ERR_INVALID;
    int delivered = 0;
    size_t pos = 0;
    while (pos < count) {
        /* Append in slices bounded by the buffer cap and scan between
         * slices: blocks of any size (1 sample to minutes of audio in
         * one call) are processed without dropping audio. */
        if (ctx->rx_len >= JL1_RX_CAP_SAMPLES) {
            delivered += scan_rx(ctx, 0);
            if (ctx->rx_len >= JL1_RX_CAP_SAMPLES) {
                /* Unreachable in practice (a pending packet needs at
                 * most 76800 samples, a fruitless scan trims to the
                 * keep tail, a decode consumes), but guarantee
                 * progress and the memory bound regardless. */
                size_t drop = ctx->rx_len - JL1_RX_KEEP_SAMPLES;
                memmove(ctx->rx_buffer, ctx->rx_buffer + drop,
                        JL1_RX_KEEP_SAMPLES * sizeof(float));
                ctx->rx_len = JL1_RX_KEEP_SAMPLES;
                ctx->rx_pending_needed = 0;
            }
        }
        size_t room = JL1_RX_CAP_SAMPLES - ctx->rx_len;
        size_t take = count - pos < room ? count - pos : room;
        if (take > JL1_RX_SLICE_SAMPLES) take = JL1_RX_SLICE_SAMPLES;
        if (ctx->rx_len + take > ctx->rx_cap) {
            size_t cap = ctx->rx_cap ? ctx->rx_cap : JL1_SAMPLE_RATE;
            while (cap < ctx->rx_len + take) cap *= 2;
            if (cap > JL1_RX_CAP_SAMPLES) cap = JL1_RX_CAP_SAMPLES;
            float *grown = realloc(ctx->rx_buffer, cap * sizeof(float));
            if (!grown) return JL1_ERR_NO_MEMORY;
            ctx->rx_buffer = grown;
            ctx->rx_cap = cap;
        }
        memcpy(ctx->rx_buffer + ctx->rx_len, samples + pos,
               take * sizeof(float));
        ctx->rx_len += take;
        if (ctx->rx_since_scan < JL1_RX_CAP_SAMPLES)
            ctx->rx_since_scan += take;
        pos += take;
        delivered += scan_rx(ctx, 0);
    }
    if (flush) delivered += scan_rx(ctx, 1);
    return delivered;
}

size_t jl1_rx_buffered(const jl1_ctx *ctx)
{
    return ctx ? ctx->rx_len : 0;
}

int jl1_process_audio(jl1_ctx *ctx, const float *samples, size_t count)
{
    return process_audio(ctx, samples, count, 0);
}

int jl1_decode(jl1_ctx *ctx, const float *samples, size_t count)
{
    return process_audio(ctx, samples, count, 1);
}

int jl1_flush(jl1_ctx *ctx)
{
    if (!ctx) return JL1_ERR_INVALID;
    return process_audio(ctx, NULL, 0, 1);
}
