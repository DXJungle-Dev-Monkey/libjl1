# libjl1 API reference

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

> **Powered by JungleLink JL1 — DX Jungle**
> **https://dxjungle.nl**
>
> libjl1 is GPL-3.0-or-later with an additional attribution term under
> GPLv3 section 7(b) (full wording in the `NOTICE` file). Preserve the
> official attribution line above, with the backlink, in the README
> and documentation of derived works and in the Appropriate Legal
> Notices your work displays — and show it visibly in your About or
> credits screen. See [Attribution](#attribution) below.

This document describes the public C interface declared in
`include/libjl1/jl1.h`. The header is the normative reference: if this
document and the header ever disagree, the header (and the version
returned by `jl1_version()`) wins, and the discrepancy is a
documentation bug — please report it.

The API is plain C11 with no required dependencies. It is designed so
that a first encode/decode takes a handful of calls; the same core
embeds in a desktop application, an SDR tool, a Raspberry Pi service,
or embedded firmware; several independent instances (e.g. one per
receiver channel) can run in one process; and the library never
touches audio devices, PTT, CAT, the network, or the filesystem. The
host owns all of that (see [INTEGRATION.md](INTEGRATION.md)).

> **Alpha note (v0.1.0-alpha):** the wire protocol is stable (JL1 wire
> version 1, unchanged and compatible with JungleLink Studio, JL1 Chat
> and Monkey Talkie firmware), the C API is not yet frozen. Expect
> possible signature refinements before 1.0; `jl1_version()` and the
> changelog will call them out.

## Concepts

### Audio format

All audio crossing the API is **mono PCM, float samples, 12,000 Hz**
(`JL1_SAMPLE_RATE`), nominally in the range −1.0…+1.0. This matches
the JL1 waveform definition and, conveniently, the internal receive
sample rate of WSJT-X. Hosts that run at 48 kHz (most sound cards and
SDR frameworks) decimate/interpolate by exactly 4; see
[INTEGRATION.md](INTEGRATION.md#sample-rate-conversion-48-khz--12-khz).

Encoded output includes the modem preamble, header and payload
symbols plus the waveform's quiet guards and shaped edges, exactly as
transmitted by the other JL1 implementations. The host keys PTT,
plays the buffer, and unkeys — libjl1 does not insert PTT delays or
manage TX/RX switching.

### Instances

`jl1_create()` returns an opaque `jl1_ctx`. Each context holds its
own configuration, decoder state, reassembly buffers and statistics.
There is no shared mutable state, so multiple contexts can decode
different channels concurrently (threading rules below).

### Streaming decode, block encode

Encoding is a block operation: one message (or fragment set) in, one
PCM buffer out. Decoding is **continuous streaming**: feed 12 kHz PCM
in blocks of any size, with no knowledge of where frames start, and
get a callback for every decoded message. See the
[continuous-streaming guarantee](#continuous-streaming-guarantee) —
this is the headline integration path for Jungle SDR and external
hosts.

## Types and constants

```c
#include <libjl1/jl1.h>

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
#define JL1_RX_BUFFER_MAX_SAMPLES 96000  /* streaming RX buffer hard cap */

/* Return codes (0 = success, negative = error) */
enum {
    JL1_OK = 0,
    JL1_ERR_INVALID = -1,   /* bad argument / invalid identity / text */
    JL1_ERR_TOO_LARGE = -2, /* message or payload exceeds JL1 limits */
    JL1_ERR_NO_SPACE = -3,  /* caller output buffer too small */
    JL1_ERR_NO_MEMORY = -4,
    JL1_ERR_STATE = -5      /* e.g. encode before jl1_configure() */
};

/* Speed profiles (wire values; do not renumber) */
typedef enum {
    JL1_SPEED_ROBUST = 0, /* BPSK,   35 coded bits/symbol */
    JL1_SPEED_NORMAL = 1, /* QPSK,   70 coded bits/symbol */
    JL1_SPEED_FAST = 2    /* 16-QAM, 140 coded bits/symbol */
} jl1_speed;

/* Frame types (low nibble of frame byte 2; wire values). A beacon is
 * a HELLO broadcast whose info text is "JungleLink beacon" — there is
 * no separate beacon type on the wire. */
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

/* Frame flags (frame byte 3; wire values) */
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
```

BBS frame types are not implemented in v0.1.0-alpha; frames with
unknown types are reported with their numeric `type` value.

### Configuration — `jl1_config`

```c
typedef struct {
    const char *callsign;  /* "CALL", "CALL-SSID" or "CALL[-SSID]@user";
                              NULL = receive-only context */
    const char *grid;      /* Maidenhead grid (4 or 6 chars), or NULL/"" */
    jl1_speed speed;       /* default TX speed */
    const char *passphrase;/* ENC passphrase (key derived), or NULL */
    const uint8_t *key;    /* raw JL1_KEY_LEN-byte ENC key, or NULL */
    int encryption_enabled;/* TX encryption switch; RX tries whenever
                              a key is configured */
    jl1_message_cb on_message; /* decode callback, or NULL for polling */
    void *user_data;       /* passed to the callback */
} jl1_config;
```

Identity rules follow the protocol specification exactly: the station
identity is `CALL[-SSID][@QUALIFIER]`, SSID 0 is written as the bare
call (never `-0`), SSIDs are 0–15 with no leading zeros, and `CALL-7`
and `CALL` are **different stations** everywhere a station is keyed.
Location is opt-in: with a grid set, CHAT/CQ text follows the JL1
convention `"CALL words GRID"` / `"CQ CALL GRID"`; with no grid, no
location is sent. `jl1_configure()` copies all strings and the key;
the passphrase is used to derive the key (PBKDF2-HMAC-SHA256, 8192
rounds, salt `"JL1 payload encryption v1"`) and is not retained.
Deriving a key takes a noticeable moment — call `jl1_configure()`
from a non-realtime thread, and on embedded targets measure the
derivation time at your lowest clock so watchdogs stay fed.

### Transmit options — `jl1_tx_options`

Zero-initialise, then set the fields you need. Defaults: type CHAT,
destination broadcast `"*"`, speed from the configuration, automatic
message ID, grid from the configuration.

```c
typedef struct {
    int type;              /* jl1_frame_type; 0 = CHAT */
    const char *src;       /* NULL = configured callsign */
    const char *dst;       /* NULL = "*"; directed identity otherwise */
    const char *text;      /* UTF-8 words (CHAT/CQ) or info (HELLO) */
    const char *grid;      /* NULL = configured grid; "" = no grid */
    int speed;             /* -1 = configured speed, else jl1_speed */
    uint16_t session_id;
    uint16_t msg_id;       /* 0 = automatic (CHAT/CQ) */
    int ack_requested;     /* directed CHAT: set ACK_REQUESTED */
    int encrypt;           /* -1 = configuration default, 0/1 = force */
    const uint8_t *nonce;  /* JL1_NONCE_LEN bytes; NULL = random.
                              Tests/reproducible vectors only — never
                              reuse a nonce with the same key */
    /* ACK frames (type == JL1_TYPE_ACK): */
    uint16_t ack_msg_id;
    uint32_t ack_bitmap;
    int ack_snr_db;            /* used when ack_has_snr */
    int ack_has_snr;
    int ack_suggested_speed;   /* 0..2 or 255 = no suggestion */
    const jl1_relay *relay;    /* relay trailer to append, or NULL */
} jl1_tx_options;
```

Text is UTF-8 and length limits count **bytes**. Emoji and accented
letters are ordinary text.

### Decoded message — `jl1_message`

One decoded (and, for fragmented CHAT, reassembled) message; this is
the event delivered to the callback and the poll queue. Fields:

- `type`, `flags` — wire type/flags (see enums above).
- `src`, `dst` — full identities, SSID included (`"*"` = broadcast,
  `"@GROUP"` = group).
- `grid` — Maidenhead locator, `""` if none.
- `text` — display text: for CHAT/CQ following the callsign/grid
  convention, the message words with the leading identity and
  trailing grid removed; for HELLO, the station-info text.
  `raw_text` always holds the exact payload text.
- `session_id`, `msg_id`, `frag_index`, `frag_count`, `broadcast`,
  `is_beacon` (HELLO with info `"JungleLink beacon"`).
- `encrypted`, `decrypted`, `enc_prefix` — ENC state and the readable
  callsign/grid prefix of an encrypted message.
- ACK payload (`type == JL1_TYPE_ACK`): `ack_msg_id`, `ack_bitmap`,
  `ack_snr_db`/`ack_has_snr`, `ack_suggested_speed`.
- Reception metadata: `speed`, `snr_db` (constellation SNR estimate),
  `freq_offset_hz`, `sync_quality` (normalised preamble correlation,
  0..1).
- `has_relay` and `relay` (`jl1_relay`): the repeater/relay extension
  trailer — hop count/limit, origin, last relay, path (up to 4),
  origin message ID, gateway, RX SNR, frequency, timestamp, role
  bits, session binding, and unknown TLVs preserved verbatim so a
  repeater can forward headers it does not understand. Empty
  strings / −1 mean "absent".

`sizeof(jl1_message)` is 8920 bytes (it carries full 4096-byte text
and raw-text buffers); allocate it statically or on the heap, not in
a tight stack frame.

### Callback — `jl1_message_cb`

```c
typedef void (*jl1_message_cb)(void *user_data, const jl1_message *msg);
```

The message is complete when the callback fires. The pointer is only
valid during the call; copy what you keep. Threading/reentrancy: the
callback runs synchronously in the caller's thread, inside
`jl1_process_audio()`/`jl1_decode()`/`jl1_flush()`, before that call
returns. From inside the callback you may call `jl1_encode()` on the
same context (e.g. to build an ACK) and any function on other
contexts. You must **not** call `jl1_process_audio()`, `jl1_decode()`,
`jl1_flush()`, `jl1_reset()`, `jl1_configure()` or `jl1_destroy()` on
the same context from inside its callback. Keep callbacks short.

## Continuous-streaming guarantee

`jl1_process_audio()` is the Jungle SDR / integrator path. The
library guarantees, and the streaming test suite
(`tests/test_streaming.c`, 59 checks) verifies:

- **Arbitrary block sizes:** `count` may be 1 sample, a sound-card
  period, or minutes of audio in one call. Block boundaries have no
  effect on what is decoded; the same audio fed in different block
  sizes yields the same messages, each exactly once, in stream
  order. (Verified for block sizes 1, 7, 128, 333, 1024, 4096,
  12000 and a pseudo-random sequence, with identical callbacks.)
- **No known frame start:** frames may begin at any sample offset,
  preceded/followed by silence or noise. Synchronisation and
  frequency-offset correction are internal. (Verified at offsets
  0, 1, 12345 and 100000 samples in silence and in AWGN.)
- **Callback on decode:** with `on_message` configured, it fires
  during the `jl1_process_audio()` call that delivers the audio
  completing the frame — at the latest after 320 further samples
  (26.7 ms of audio) beyond the frame's payload end have been
  delivered, plus the host's own block granularity. Worst measured
  callback latency: 207 samples (≈17.2 ms) after payload end. No
  `jl1_flush()` is needed while the stream continues; flush only at
  end-of-stream to scan a final frame whose trailing audio never
  arrives.
- **Bounded memory:** the internal RX buffer never exceeds
  `JL1_RX_BUFFER_MAX_SAMPLES` (96000 samples = 384 KB as float),
  however long the stream runs. Noise/silence is discarded as it is
  scanned; a frame in progress is held whole, including across
  internal buffer boundaries. `jl1_rx_buffered()` reports current
  occupancy. (Verified: 60 s of noise and 60 s of silence produced
  zero false callbacks; a 3-minute mixed stream decoded 9/9 frames.)
- **Back-to-back frames** need no extra gap beyond the waveform's own
  30 ms guards (minimum verified inter-frame gap: 0); concatenated
  `jl1_encode()` outputs decode in order.
- **Poll alternative:** the same messages are also queued for
  `jl1_poll()` (queue depth 8; when full, further messages are still
  delivered to the callback but no longer queued — callback users
  should not rely on the queue, poll users must drain it regularly).

`examples/streaming_example.c` is a runnable Jungle-SDR-style loop:
irregular blocks in, callback out.

## Functions

### Lifecycle

```c
jl1_ctx *jl1_create(void);
int jl1_configure(jl1_ctx *ctx, const jl1_config *config);
void jl1_reset(jl1_ctx *ctx);
void jl1_destroy(jl1_ctx *ctx);
const char *jl1_version(void);
```

`jl1_create()` makes a context with default configuration (Normal
speed, no callsign, no encryption); `NULL` on allocation failure.
`jl1_configure()` applies configuration (copies strings/key) and may
be called again to reconfigure; the RX buffer and reassembly state
are kept. `jl1_reset()` clears the RX streaming buffer, reassembly
state, queued messages and SNR estimate, keeping configuration; it
is safe mid-frame — a partial frame is discarded and the next frame
decodes cleanly. `jl1_version()` returns e.g. `"0.1.0-alpha"` (static
storage; do not free). Log it at start-up and include it in bug
reports and in your About/credits attribution.

### Transmit

```c
int jl1_encode(jl1_ctx *ctx, const jl1_tx_options *options,
               float *out, size_t out_cap, size_t *out_len,
               uint16_t *msg_id_out);
```

Encodes one message to 12 kHz float PCM, including the modem's
silence guards and raised-cosine edges. Long CHAT text is fragmented
per specification (180 bytes/fragment, max 24 fragments / 4096
bytes); fragment waveforms are concatenated with 100 ms of silence
between them. Encrypted CHAT/CQ is always a single fragment
(120-byte payload cap) and is **refused, never truncated**, when too
long — and never silently sent in plain form. On success `*out_len`
is the number of samples written (airtime = `*out_len / 12000`
seconds). If `out` is `NULL` or `out_cap` too small, returns
`JL1_ERR_NO_SPACE` and `*out_len` is the number of samples required.
If `msg_id_out` is non-NULL it receives the message ID used.

### Receive

```c
int jl1_process_audio(jl1_ctx *ctx, const float *samples, size_t count);
size_t jl1_rx_buffered(const jl1_ctx *ctx);
int jl1_decode(jl1_ctx *ctx, const float *samples, size_t count);
int jl1_flush(jl1_ctx *ctx);
int jl1_poll(jl1_ctx *ctx, jl1_message *msg);
double jl1_get_snr(const jl1_ctx *ctx);
double jl1_get_freq_offset(const jl1_ctx *ctx);
```

`jl1_process_audio()` feeds streaming PCM and returns the number of
messages decoded by this call, or a negative error — see the
[streaming guarantee](#continuous-streaming-guarantee) above.
Invalid frames (bad magic, bad CRC, malformed lengths/identities)
are discarded silently, as on-air noise requires; they never produce
callbacks and never crash the decoder. Received text is data, never
a command.

`jl1_rx_buffered()` reports samples currently held in the streaming
RX buffer (0 … `JL1_RX_BUFFER_MAX_SAMPLES`), for integrators
monitoring latency and memory; not needed for normal operation.

`jl1_decode()` is a convenience one-shot decode of a complete buffer
(same delivery rules as `jl1_process_audio()`, but it also scans a
final short packet below the streaming threshold). `jl1_flush()`
scans whatever audio is still buffered — the end-of-stream flush for
streaming users. Both return the number of messages decoded.

`jl1_poll()` takes the next queued decoded message: returns 1 when
`*msg` was filled, 0 when the queue is empty. Messages are queued
whether or not a callback is configured.

`jl1_get_snr()` / `jl1_get_freq_offset()` return the SNR estimate
(dB) and frequency-offset estimate (Hz) of the most recently decoded
packet, or `NAN` when nothing has been decoded yet. These are modem
estimates for display and speed adaptation, not calibrated RF
measurements.

### Low-level modem / framing

For integrators and tests:

```c
int jl1_modulate(const uint8_t *bytes, size_t len, jl1_speed speed,
                 float *out, size_t out_cap, size_t *out_len);
int jl1_demodulate(const float *samples, size_t count,
                   uint8_t *bytes, size_t *len, int *speed,
                   double *snr_db, double *freq_offset_hz,
                   size_t *end_sample);
int jl1_frame_encode(const jl1_tx_options *options, const char *src,
                     const uint8_t *payload, size_t payload_len,
                     uint8_t *out, size_t out_cap, size_t *out_len);
int jl1_frame_decode(const uint8_t *bytes, size_t len, jl1_message *msg,
                     uint8_t *payload_out, size_t payload_cap,
                     size_t *payload_len);
int jl1_normalize_identity(const char *in, char *out, size_t out_cap);
double jl1_net_bit_rate(jl1_speed speed);
double jl1_airtime_ms(size_t frame_bytes, jl1_speed speed);
int jl1_derive_key(const char *passphrase, uint8_t key_out[JL1_KEY_LEN]);
int jl1_suggest_speed(double snr_db);
```

`jl1_modulate()` modulates one opaque packet (1–512 bytes, normally
one JL1 frame) at the given speed, with the same output-buffer rules
as `jl1_encode()`. `jl1_demodulate()` demodulates the first complete
packet in a buffer, filling bytes/length (buffer must hold
`JL1_MAX_PACKET_BYTES`), speed, SNR, frequency offset and
`end_sample` (index just past the packet, for scanning concatenated
packets) when non-NULL; `JL1_ERR_INVALID` when no packet is found.

`jl1_frame_encode()` / `jl1_frame_decode()` serialise and parse one
JL1 frame without audio; decode validates magic, version, lengths
and CRC32. `jl1_normalize_identity()` canonicalises an identity
(`"pd1abc-07"` → `"PD1ABC-7"`, `"PD1ABC-0"` → `"PD1ABC"`, `"*"` stays
`"*"`). `jl1_net_bit_rate()` / `jl1_airtime_ms()` give the net
information bit rate and approximate airtime from the modem
parameters. `jl1_derive_key()` derives the 32-byte ENC key from a
passphrase. `jl1_suggest_speed()` maps a reported SNR to a suggested
speed (0, 1 or 2) for ACK payloads.

## Minimal example

```c
#include <libjl1/jl1.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void on_message(void *user_data, const jl1_message *msg)
{
    (void)user_data;
    printf("RX %s -> %s %s SNR %.1f dB: %s\n",
           msg->src, msg->dst, msg->grid, msg->snr_db, msg->text);
}

int main(void)
{
    /* Transmitter (fictitious example callsigns). */
    jl1_ctx *tx = jl1_create();
    jl1_config tx_cfg = { .callsign = "PD1ABC", .grid = "JO22NC",
                          .speed = JL1_SPEED_NORMAL };
    if (!tx || jl1_configure(tx, &tx_cfg) != JL1_OK) return 1;

    jl1_tx_options options = { .type = JL1_TYPE_CHAT,
                               .dst = "PD1XYZ",
                               .text = "Hello Jungle",
                               .speed = -1, .encrypt = -1,
                               .ack_requested = 1 };
    size_t count = 0;
    jl1_encode(tx, &options, NULL, 0, &count, NULL); /* query size */
    float *pcm = malloc(count * sizeof(float));
    if (!pcm || jl1_encode(tx, &options, pcm, count, &count, NULL) != JL1_OK)
        return 1;
    /* Host responsibility: key PTT, play pcm[0..count) at 12 kHz
       (interpolate x4 for a 48 kHz device), unkey. */

    /* Receiver: continuous streaming, arbitrary block sizes,
       no known frame start, callback on decode. */
    jl1_ctx *rx = jl1_create();
    jl1_config rx_cfg = { .callsign = "PD1XYZ",
                          .on_message = on_message };
    if (!rx || jl1_configure(rx, &rx_cfg) != JL1_OK) return 1;
    for (size_t off = 0; off < count; ) {
        size_t block = count - off > 333 ? 333 : count - off;
        jl1_process_audio(rx, pcm + off, block);
        off += block;
    }

    free(pcm);
    jl1_destroy(tx);
    jl1_destroy(rx);
    return 0;
}
```

The repository's examples are complete, runnable versions of this
pattern: `examples/streaming_example.c` (continuous streaming),
`examples/integration_example.c` (minimal embedding),
`examples/python/jl1_ctypes.py` (Python via ctypes), and the
`jl1-encode` / `jl1-decode` / `jl1-monitor` tools (WAV I/O lives in
the examples, not the library).

## Threading and instance rules

- **One context, one thread at a time.** Calls on the same `jl1_ctx`
  must be externally serialised. The typical pattern is a dedicated
  decoder thread per context feeding `jl1_process_audio()`, with the
  callback copying decoded messages onto the host's own queue for the
  UI thread.
- **Different contexts are independent** and may be used concurrently
  from different threads (e.g. one per receiver, or separate TX and
  RX contexts). There is no shared mutable global state.
- The callback runs synchronously on the caller's thread; keep it
  short. Reentrancy rules are listed under
  [Callback](#callback--jl1_message_cb) above.

## Error handling

- Fallible functions return `JL1_OK` (0) or a negative error code
  (`JL1_ERR_INVALID`, `JL1_ERR_TOO_LARGE`, `JL1_ERR_NO_SPACE`,
  `JL1_ERR_NO_MEMORY`, `JL1_ERR_STATE`). The receive functions return
  a message count (≥ 0) or a negative error. No exceptions, no
  `errno` dependence, no aborting on bad input — including hostile
  on-air input, which the decoder treats as noise.
- `JL1_ERR_NO_SPACE` is recoverable: `*out_len` tells you the size to
  allocate.
- `JL1_ERR_TOO_LARGE` means the message was refused whole. Shorten
  the text or split it into multiple messages in the host; the
  library never truncates silently and never falls back from
  encrypted to plain.

## Encryption (ENC)

Optional payload encryption follows the JL1 specification exactly:
ChaCha20-Poly1305 (RFC 8439) over the message *words* only, with the
identity/grid prefix, frame header and routing information left
readable so identification, ACKs, deduplication and heard-list
reporting keep working. The key is derived from the passphrase with
PBKDF2-HMAC-SHA256 (8192 rounds, salt `"JL1 payload encryption v1"`)
or supplied raw; the library stores only the derived key, never the
passphrase. Encrypted CHAT/CQ is a single fragment with a 120-byte
payload cap, refused whole when too long. Nonce handling follows the
specification; the `nonce` TX option exists for tests and
reproducible vectors only — never reuse a nonce with the same key.

Receiving needs no switch: with a key configured, decryption is
attempted; the event reports `encrypted`/`decrypted` and the readable
`enc_prefix`, so a host can display the prefix plus an "encrypted"
marker when it cannot open the payload.

> **Legal warning.** Encrypted traffic is **not permitted on amateur,
> PMR or CB bands in many countries**. ENC is off by default; hosts
> must show this warning where they offer the switch, and operators
> are responsible for using encryption only where the rules for that
> band and service allow it. Readable identification alone does not
> make encrypted traffic lawful everywhere.

## Relay, ACK and session policy

libjl1 encodes and decodes relayed frames (RELAYED flag, extension
trailer with origin/last-relay/path and hop count/limit) and exposes
the originator identity so hosts can follow the hard client rule:
**plot the originator, never the repeater** — the repeater appears
only as relay detail (↻ via …), and relaying alone never makes it a
heard station or chat peer. Unknown trailer TLVs are preserved
verbatim so repeaters can forward headers they do not understand.

*Policy* — whether to relay, when to ACK automatically, beacon
intervals, retry counts, listen-before-talk — belongs to the host
application and the operator, as in every JL1 implementation. There
is no ARQ/session state machine in the library: ACK frames
encode/decode, retry policy is yours. Automatic transmission is
always an explicit operator choice; the library only provides the
frames.

## Attribution

JungleLink (JL1)
Created and originally developed in 2026 by PD1TWO (Dev-Monkey), founder of DX Jungle, the Netherlands.
https://dxjungle.nl

libjl1 is developed by DX Jungle (Dev-Monkey) and licensed under
GPL-3.0-or-later with an additional attribution term under GPLv3
section 7(b); see the `NOTICE` file in the distribution for the full
wording. For the original DX Jungle material, preserve the official
attribution line together with the backlink in the README and
documentation of derived works and in the Appropriate Legal Notices
displayed by works containing libjl1:

```text
Powered by JungleLink JL1 — DX Jungle
https://dxjungle.nl
```

Where your application displays Appropriate Legal Notices (for
example an About or credits screen), the attribution must be
preserved there, and you are expressly asked to show the official
attribution line visibly in that About or credits screen. A
paste-ready credits snippet:

```text
Powered by JungleLink JL1 — DX Jungle
https://dxjungle.nl
JL1 modem: libjl1, GPL-3.0-or-later — see NOTICE for the full
attribution term.
```

If your application shows a version or about string (for example
built from `jl1_version()`), it should carry this attribution
alongside the version. The term covers the original DX Jungle
material only — not independent implementations of the JL1 protocol
or third-party material — and the GPL grants no right to present a
derived work as DX Jungle or to use the DX Jungle name, logo or ape
artwork as your own branding; use your own name and branding while
keeping the attribution.

## See also

- [INTEGRATION.md](INTEGRATION.md) — embedding in host applications
- [PROTOCOL-OVERVIEW.md](PROTOCOL-OVERVIEW.md) — wire format summary
- [TESTING.md](TESTING.md) — test vectors and validation
- [PERFORMANCE.md](PERFORMANCE.md) — rates, measurements, simulations
- Official specification:
  <https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1>
