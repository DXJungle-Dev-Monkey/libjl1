/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * libjl1 -- the official standalone modem library for JungleLink JL1.
 * One protocol. Any radio. Any platform.
 * Open-source digital radio messaging by DX Jungle (https://dxjungle.nl).
 *
 * JungleLink (JL1) -- created and originally developed in 2026 by
 * PD1TWO (Dev-Monkey), founder of DX Jungle, the Netherlands.
 * https://dxjungle.nl -- see AUTHORS.md and NOTICE.
 *
 * This header is the stable C interface. The library is a faithful C11
 * port of the proven JungleLink Studio (JavaScript) and JL1 Chat
 * (Java) implementations; the wire protocol and waveform are unchanged.
 *
 * Audio format everywhere in this API: mono float PCM at
 * JL1_SAMPLE_RATE (12000 Hz), nominal range -1.0..1.0. The library
 * contains no user interface, audio-device, PTT, CAT or network code:
 * the host application owns those.
 *
 * Threading: one jl1_ctx may be used from one thread at a time.
 * Different contexts are fully independent (no shared mutable state),
 * so multiple simultaneous decoder instances are supported.
 */
#ifndef LIBJL1_JL1_H
#define LIBJL1_JL1_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define JL1_VERSION_MAJOR 0
#define JL1_VERSION_MINOR 1
#define JL1_VERSION_PATCH 0
#define JL1_VERSION_STRING "0.1.0-alpha"

#define JL1_SAMPLE_RATE 12000
#define JL1_MAX_PACKET_BYTES 512   /* one modem packet (one JL1 frame) */
#define JL1_MAX_IDENTITY 32
#define JL1_MAX_FRAGMENT_DATA 180
#define JL1_MAX_MESSAGE_BYTES 4096
#define JL1_MAX_FRAGMENTS 24
#define JL1_GRID_LEN 6
#define JL1_KEY_LEN 32
#define JL1_NONCE_LEN 12
/* Hard bound on the streaming RX buffer, in samples (8 s). See the
 * continuous-streaming guarantee at jl1_process_audio(). */
#define JL1_RX_BUFFER_MAX_SAMPLES 96000

/* Return codes (0 = success, negative = error). */
enum {
    JL1_OK = 0,
    JL1_ERR_INVALID = -1,   /* bad argument / invalid identity / text */
    JL1_ERR_TOO_LARGE = -2, /* message or payload exceeds JL1 limits */
    JL1_ERR_NO_SPACE = -3,  /* caller output buffer too small */
    JL1_ERR_NO_MEMORY = -4,
    JL1_ERR_STATE = -5      /* e.g. encode before jl1_configure() */
};

/* Speed profiles (wire values; do not renumber). */
typedef enum {
    JL1_SPEED_ROBUST = 0, /* BPSK,   35 coded bits/symbol */
    JL1_SPEED_NORMAL = 1, /* QPSK,   70 coded bits/symbol */
    JL1_SPEED_FAST = 2    /* 16-QAM, 140 coded bits/symbol */
} jl1_speed;

/* Frame types (low nibble of frame byte 2; wire values). A beacon is a
 * HELLO broadcast whose info text is "JungleLink beacon" -- there is no
 * separate beacon type on the wire. */
typedef enum {
    JL1_TYPE_HELLO = 0x1,
    JL1_TYPE_CONNECT = 0x2,
    JL1_TYPE_CONNECT_ACK = 0x3,
    JL1_TYPE_CHAT = 0x4,
    JL1_TYPE_CQ = 0x5,
    JL1_TYPE_ACK = 0x6,
    JL1_TYPE_BYE = 0x7,
    JL1_TYPE_PING = 0x8,
    JL1_TYPE_PONG = 0x9
} jl1_frame_type;

/* Frame flags (frame byte 3; wire values). */
enum {
    JL1_FLAG_ACK_REQUESTED = 0x01,
    JL1_FLAG_BROADCAST = 0x02,
    JL1_FLAG_RETRANSMISSION = 0x04,
    JL1_FLAG_MORE_FRAGMENTS = 0x08,
    JL1_FLAG_ENCRYPTED = 0x10,
    JL1_FLAG_RELAYED = 0x20,
    JL1_FLAG_EXT_TRAILER = 0x40,
    JL1_FLAG_RESERVED = 0x80
};

typedef struct jl1_ctx jl1_ctx;

/* Relay / multihop extension trailer (Jl1Ext wire format). Used both
 * for encoding (fill in and point jl1_tx_options.relay at it) and for
 * reporting a received trailer in jl1_message. Empty strings / -1 mean
 * "absent". Unknown TLVs received are kept verbatim in unknown_tlvs so
 * a repeater can forward headers it does not understand. */
typedef struct {
    int hop_count;
    int hop_limit;
    char origin[JL1_MAX_IDENTITY + 1];
    char last_relay[JL1_MAX_IDENTITY + 1];
    char path[4][JL1_MAX_IDENTITY + 1];
    int path_count;
    int origin_msg; /* -1 = absent */
    char gateway[JL1_MAX_IDENTITY + 1];
    int has_rx_snr;
    int rx_snr_db;
    int64_t freq_hz;    /* -1 = absent */
    int64_t timestamp;  /* -1 = absent, unix seconds */
    int role;           /* -1 = absent; bits: 1 repeater, 2 gateway,
                           4 BBS, 8 internet bridge */
    uint8_t session_binding[64];
    size_t session_binding_len; /* 0 = absent */
    uint8_t unknown_tlvs[128];
    size_t unknown_tlvs_len;
} jl1_relay;

/* One decoded (and, for fragmented CHAT, reassembled) message. Also
 * used as the event delivered to the callback / poll queue. */
typedef struct {
    int type; /* jl1_frame_type */
    int flags;
    char src[JL1_MAX_IDENTITY + 1]; /* full identity, SSID included */
    char dst[JL1_MAX_IDENTITY + 1]; /* "*" = broadcast, "@GROUP" = group */
    char grid[JL1_GRID_LEN + 1];    /* Maidenhead locator, "" if none */
    /* Display text. For CHAT/CQ following the callsign/grid text
     * convention this is the message words with the leading identity
     * and trailing grid removed; raw_text always holds the exact
     * payload text. For HELLO this is the station-info text. */
    char text[JL1_MAX_MESSAGE_BYTES + 1];
    char raw_text[JL1_MAX_MESSAGE_BYTES + 1];
    uint16_t session_id;
    uint16_t msg_id;
    int frag_index; /* of the frame that completed the message */
    int frag_count;
    int broadcast;
    int is_beacon;  /* HELLO with info "JungleLink beacon" */
    int encrypted;  /* FLAG_ENCRYPTED was set */
    int decrypted;  /* encrypted and successfully opened with our key */
    char enc_prefix[64]; /* readable callsign/grid prefix, if encrypted */
    /* ACK payload (type == JL1_TYPE_ACK only): */
    uint16_t ack_msg_id;
    uint32_t ack_bitmap;
    int ack_snr_db;        /* valid when ack_has_snr */
    int ack_has_snr;
    int ack_suggested_speed; /* 0..2, or 255 = no suggestion */
    /* Reception metadata: */
    int speed;            /* jl1_speed the packet was received at */
    double snr_db;        /* constellation SNR estimate, dB */
    double freq_offset_hz;
    double sync_quality;  /* normalized preamble correlation, 0..1 */
    int has_relay;
    jl1_relay relay;
} jl1_message;

/* Callback invoked for every decoded message (see the streaming
 * guarantee at jl1_process_audio()). The message is complete:
 * type, src/dst identities (SSID included), grid, text (reassembled
 * across fragments), speed, SNR and frequency offset are all filled.
 * The pointer is only valid during the call; copy what you keep.
 *
 * Threading/reentrancy: the callback runs synchronously in the
 * caller's thread, inside jl1_process_audio()/jl1_decode()/
 * jl1_flush(), before that call returns. From inside the callback
 * you may call jl1_encode() on the same context (e.g. to build an
 * ACK) and any function on other contexts. You must NOT call
 * jl1_process_audio(), jl1_decode(), jl1_flush(), jl1_reset(),
 * jl1_configure() or jl1_destroy() on the same context from inside
 * its callback. */
typedef void (*jl1_message_cb)(void *user_data, const jl1_message *msg);

typedef struct {
    /* Local station identity: "CALL", "CALL-SSID" (SSID 0..15; 0 is the
     * bare call) or "CALL[-SSID]@username". May be NULL for a
     * receive-only context (jl1_encode then fails with JL1_ERR_STATE
     * unless jl1_tx_options.src overrides it). */
    const char *callsign;
    /* Maidenhead grid (4 or 6 chars), or NULL/"" for none. Location is
     * opt-in: with a grid set, CHAT/CQ text follows the JL1 convention
     * "CALL words GRID" / "CQ CALL GRID". */
    const char *grid;
    jl1_speed speed; /* default TX speed */
    /* Optional payload encryption (CHAT/CQ, per JL1 spec). Set either
     * passphrase (key derived with PBKDF2-HMAC-SHA256, 8192 rounds,
     * salt "JL1 payload encryption v1") or a raw 32-byte key.
     * encryption_enabled controls TX; RX decryption is attempted
     * whenever a key is configured.
     * WARNING: encrypted traffic may not be allowed on amateur / PMR /
     * CB bands in many countries; checking local rules is the
     * operator's responsibility. */
    const char *passphrase;
    const uint8_t *key; /* JL1_KEY_LEN bytes, or NULL */
    int encryption_enabled;
    jl1_message_cb on_message; /* may be NULL; then use jl1_poll() */
    void *user_data;
} jl1_config;

/* Per-transmission options for jl1_encode(). Zero-initialize, then set
 * the fields you need; defaults: type CHAT, dst broadcast "*", speed
 * from the configuration, automatic msg_id, grid from configuration. */
typedef struct {
    int type;              /* jl1_frame_type; 0 = CHAT */
    const char *src;       /* NULL = configured callsign */
    const char *dst;       /* NULL = "*"; directed identity otherwise */
    const char *text;      /* UTF-8 words (CHAT/CQ) or info (HELLO) */
    const char *grid;      /* NULL = configured grid; "" = no grid */
    int speed;             /* -1 = configured speed, else jl1_speed */
    uint16_t session_id;
    uint16_t msg_id;       /* 0 = automatic (CHAT/CQ); ignored for
                              HELLO/PING/BYE which use 0 on the wire */
    int ack_requested;     /* directed CHAT: set ACK_REQUESTED */
    int encrypt;           /* -1 = configuration default, 0/1 = force */
    const uint8_t *nonce;  /* JL1_NONCE_LEN bytes; NULL = random.
                              For tests / reproducible vectors only --
                              never reuse a nonce with the same key. */
    /* ACK frames (type == JL1_TYPE_ACK): */
    uint16_t ack_msg_id;
    uint32_t ack_bitmap;
    int ack_snr_db;            /* used when ack_has_snr */
    int ack_has_snr;
    int ack_suggested_speed;   /* 0..2 or 255 */
    /* Relay trailer to append (repeater/gateway forwarding), or NULL.
     * The core payload and header stay byte-identical to the original;
     * only FLAG_RELAYED/FLAG_EXT_TRAILER and the trailer are added. */
    const jl1_relay *relay;
} jl1_tx_options;

/* ---- lifecycle ---------------------------------------------------- */

/* Create a context with default configuration (Normal speed, no
 * callsign, no encryption). Returns NULL on allocation failure. */
jl1_ctx *jl1_create(void);

/* Apply configuration (copies all strings/key). May be called again to
 * reconfigure; the RX buffer and reassembly state are kept. Deriving a
 * key from a passphrase takes a noticeable moment (8192 PBKDF2 rounds)
 * -- call from a non-realtime thread. */
int jl1_configure(jl1_ctx *ctx, const jl1_config *config);

/* Clear the RX streaming buffer, reassembly state, queued messages and
 * SNR estimate. Configuration is kept. Safe mid-frame: a partial frame
 * is discarded and the next frame decodes cleanly. */
void jl1_reset(jl1_ctx *ctx);

void jl1_destroy(jl1_ctx *ctx);

const char *jl1_version(void);

/* ---- transmit ----------------------------------------------------- */

/* Encode one message to PCM float samples at JL1_SAMPLE_RATE,
 * including the modem's silence guards and raised-cosine edges.
 * Long CHAT text is fragmented per spec (180 bytes/fragment, max 24
 * fragments / 4096 bytes); fragment waveforms are concatenated with
 * 100 ms of silence between them. Encrypted CHAT/CQ is always a single
 * fragment (120-byte payload cap) and is refused, never truncated,
 * when too long.
 *
 * On success *out_len is the number of samples written. If out is NULL
 * or out_cap too small, returns JL1_ERR_NO_SPACE and *out_len is the
 * number of samples required. If msg_id_out is non-NULL it receives
 * the message id used. */
int jl1_encode(jl1_ctx *ctx, const jl1_tx_options *options,
               float *out, size_t out_cap, size_t *out_len,
               uint16_t *msg_id_out);

/* ---- receive ------------------------------------------------------ */

/* Feed streaming PCM. Returns the number of messages decoded by this
 * call, or a negative error.
 *
 * CONTINUOUS-STREAMING GUARANTEE (the Jungle SDR / integrator path):
 * - Arbitrary block sizes: count may be 1 sample, a sound-card period,
 *   or minutes of audio in one call. Block boundaries have no effect
 *   on what is decoded; the same audio fed in different block sizes
 *   yields the same messages, each exactly once, in stream order.
 * - No known frame start: frames may begin at any sample offset,
 *   preceded/followed by silence or noise. Synchronization and
 *   frequency-offset correction are internal.
 * - Callback on decode: with on_message configured, it fires during
 *   the jl1_process_audio() call that delivers the audio completing
 *   the frame -- at the latest after 320 further samples (26.7 ms of
 *   audio) beyond the frame's payload end have been delivered, plus
 *   the host's own block granularity. No jl1_flush() is needed while
 *   the stream continues; flush only at end-of-stream to scan a final
 *   frame whose trailing audio never arrives.
 * - Bounded memory: the internal RX buffer never exceeds
 *   JL1_RX_BUFFER_MAX_SAMPLES (96000 samples = 384 KB as float),
 *   however long the stream runs. Noise/silence is discarded as it is
 *   scanned; a frame in progress is held whole (the largest packet
 *   needs 76800 samples), including across internal buffer
 *   boundaries. jl1_rx_buffered() reports current occupancy.
 * - Back-to-back frames need no extra gap beyond the waveform's own
 *   30 ms guards; concatenated jl1_encode() outputs decode in order.
 * - The same messages are also queued for jl1_poll() (queue depth 8;
 *   when full, further messages are still delivered to the callback
 *   but no longer queued -- callback users should not rely on the
 *   queue, poll users must drain it regularly). */
int jl1_process_audio(jl1_ctx *ctx, const float *samples, size_t count);

/* Samples currently held in the streaming RX buffer (0 ..
 * JL1_RX_BUFFER_MAX_SAMPLES). For integrators monitoring latency and
 * memory; not needed for normal operation. */
size_t jl1_rx_buffered(const jl1_ctx *ctx);

/* Convenience one-shot decode of a complete buffer (same delivery
 * rules as jl1_process_audio, but also scans a final short packet
 * below the streaming threshold). Returns messages decoded. */
int jl1_decode(jl1_ctx *ctx, const float *samples, size_t count);

/* Scan whatever audio is still buffered (end-of-stream flush for
 * jl1_process_audio users). Returns messages decoded. */
int jl1_flush(jl1_ctx *ctx);

/* Take the next queued decoded message. Returns 1 when *msg was
 * filled, 0 when the queue is empty. Messages are queued whether or
 * not a callback is configured. */
int jl1_poll(jl1_ctx *ctx, jl1_message *msg);

/* SNR estimate (dB) of the most recently decoded packet, or NAN when
 * nothing has been decoded yet. */
double jl1_get_snr(const jl1_ctx *ctx);

/* Frequency offset estimate (Hz) of the most recently decoded packet,
 * or NAN when nothing has been decoded yet. */
double jl1_get_freq_offset(const jl1_ctx *ctx);

/* ---- low-level modem / framing (for integrators and tests) -------- */

/* Modulate one opaque packet (1..512 bytes, normally one JL1 frame)
 * at the given speed. Same output-buffer rules as jl1_encode(). */
int jl1_modulate(const uint8_t *bytes, size_t len, jl1_speed speed,
                 float *out, size_t out_cap, size_t *out_len);

/* Demodulate the first complete packet in a buffer. On success returns
 * JL1_OK and fills bytes/len (buffer must hold JL1_MAX_PACKET_BYTES),
 * speed, snr_db, freq_offset_hz and end_sample (sample index just past
 * the packet, for scanning concatenated packets) when non-NULL.
 * Returns JL1_ERR_INVALID when no packet is found. */
int jl1_demodulate(const float *samples, size_t count,
                   uint8_t *bytes, size_t *len, int *speed,
                   double *snr_db, double *freq_offset_hz,
                   size_t *end_sample);

/* Serialize / parse one JL1 frame (no audio). jl1_frame_encode writes
 * to out (JL1_MAX_PACKET_BYTES is always enough for a valid frame
 * whose payload fits) and sets *out_len. jl1_frame_decode validates
 * magic, version, lengths and CRC32; the payload is copied to
 * payload_out when non-NULL (payload_cap bytes) and *payload_len set.
 * Header fields are reported through msg (text fields left empty). */
int jl1_frame_encode(const jl1_tx_options *options, const char *src,
                     const uint8_t *payload, size_t payload_len,
                     uint8_t *out, size_t out_cap, size_t *out_len);
int jl1_frame_decode(const uint8_t *bytes, size_t len, jl1_message *msg,
                     uint8_t *payload_out, size_t payload_cap,
                     size_t *payload_len);

/* Normalize an identity ("pd1abc-07" -> "PD1ABC-7", "PD1ABC-0" ->
 * "PD1ABC", "*" stays "*"). Returns JL1_OK or JL1_ERR_INVALID. */
int jl1_normalize_identity(const char *in, char *out, size_t out_cap);

/* Net information bit rate (large packet, ignoring preamble/header)
 * and approximate airtime, from the modem parameters. */
double jl1_net_bit_rate(jl1_speed speed);
double jl1_airtime_ms(size_t frame_bytes, jl1_speed speed);

/* Derive the 32-byte encryption key from a passphrase
 * (PBKDF2-HMAC-SHA256, 8192 iterations, salt
 * "JL1 payload encryption v1"). */
int jl1_derive_key(const char *passphrase, uint8_t key_out[JL1_KEY_LEN]);

/* Suggested speed for a reported SNR (ACK payload scale): 0, 1 or 2. */
int jl1_suggest_speed(double snr_db);

#ifdef __cplusplus
}
#endif

#endif /* LIBJL1_JL1_H */
