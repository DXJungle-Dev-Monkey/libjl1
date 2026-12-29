# Integrating libjl1 into a host application

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

libjl1 is deliberately only the modem and protocol core. Everything
that touches the outside world — audio devices, PTT, CAT/rig control,
user interface, logging, networking, station policy — belongs to your
application. This document describes that boundary and sketches how the
library fits the hosts people ask about most: WSJT-X-style desktop
programs, FLDigi, SDR++, GNU Radio, Raspberry Pi nodes, embedded radio
hardware, and applications of your own.

For WSJT-X specifically there is a separate research document:
[WSJTX-INTEGRATION.md](WSJTX-INTEGRATION.md).

## The boundary

```text
┌──────────────────────────── your application ────────────────────────────┐
│  UI / logging / maps        station policy (beacon, relay, auto-ACK)     │
│  audio device I/O           PTT + CAT / rig control                      │
│  sample-rate conversion     TX/RX switching, listen-before-talk          │
└───────────────┬───────────────────────────────────▲──────────────────────┘
        float PCM, 12 kHz mono              decoded jl1_message events
┌───────────────▼───────────────────────────────────┴──────────────────────┐
│  libjl1:  jl1_encode()  ·  jl1_process_audio()  ·  jl1_get_snr()         │
│  OFDM modem · FEC/CRC · framing · fragmentation · ACK · relay · ENC      │
└──────────────────────────────────────────────────────────────────────────┘
```

Rules of thumb:

- **The host owns the radio.** libjl1 never keys PTT, never tunes,
  never opens a serial port. You key, play the encoded buffer, unkey —
  with whatever lead-in/tail delays your radio needs.
- **The host owns the audio device.** libjl1 consumes and produces
  float PCM buffers at 12 kHz mono. Capture, playback, device
  selection, levels and monitoring are yours.
- **The host owns policy.** Whether to beacon, relay, auto-ACK, retry,
  or report spots (e.g. to PSK Reporter) is an operator/application
  decision. libjl1 provides the frames and the decoded events; it
  transmits nothing on its own. Automatic transmission is always an
  explicit operator choice in JL1.
- **The library owns the wire.** Waveform, synchronisation, frequency
  correction, FEC, CRCs, frame format, identity validation,
  fragmentation/reassembly, relay trailer handling and ENC are
  implemented once, identically for every host, so stations stay
  mutually intelligible.

## Continuous streaming: arbitrary blocks in, callback out

This is the integration pattern libjl1 is designed around — the one
Jungle SDR uses, and the one external hosts should use:

1. Your audio/SDR path produces 12 kHz mono float PCM in whatever block
   sizes it happens to produce (sound-card periods, network packets,
   SDR frames — sizes may vary block to block).
2. You hand each block to `jl1_process_audio(ctx, samples, count)` as
   it arrives. You do **not** need to know where frames start, align
   to symbol boundaries, or run a clock: synchronisation and
   frequency-offset correction are internal, and frames may begin at
   any sample offset, preceded/followed by silence or noise.
3. With `on_message` set in `jl1_config`, your callback fires
   synchronously in the calling thread during the
   `jl1_process_audio()` call that delivers the audio completing a
   frame — at the latest after 320 further samples (26.7 ms of audio)
   beyond the frame's payload end, plus your own block granularity
   (worst measured callback latency: 207 samples ≈ 17.2 ms). The
   message is complete: identities with SSID, grid, reassembled text,
   speed, SNR and frequency offset. Copy what you keep; the pointer is
   valid only during the call. From inside the callback you may call
   `jl1_encode()` on the same context (e.g. to build an ACK) and any
   function on other contexts; you must not call
   `jl1_process_audio()`/`jl1_decode()`/`jl1_flush()`/`jl1_reset()`/
   `jl1_configure()`/`jl1_destroy()` on the same context.
4. No `jl1_flush()` is needed while the stream continues — flush only
   at end-of-stream, to scan a final frame whose trailing audio never
   arrives. If you prefer polling over a callback, the same messages
   are queued for `jl1_poll()` (queue depth 8; drain it regularly).

Guarantees verified by the streaming test suite
(`tests/test_streaming.c`, 59 checks): identical callbacks for block
sizes 1, 7, 128, 333, 1024, 4096, 12000 and pseudo-random sizes;
frames at stream offsets 0, 1, 12345 and 100000 in silence and AWGN;
mixed-speed back-to-back frames with zero extra inter-frame gap;
60 s of noise and 60 s of silence with zero false callbacks; a
3-minute stream decoding 9/9 frames. Internal memory is bounded:
the RX buffer never exceeds `JL1_RX_BUFFER_MAX_SAMPLES` (96000
samples = 384 KB as float) however long the stream runs, and
`jl1_rx_buffered()` reports current occupancy for latency/memory
monitoring. `examples/streaming_example.c` is a runnable version of
this loop.

## Sample-rate conversion: 48 kHz ↔ 12 kHz

JL1 audio is **12,000 Hz mono float PCM**. Most sound cards, USB radio
interfaces and SDR frameworks run at 48 kHz, which is exactly 4× — the
friendliest possible ratio:

- **RX:** capture at 48 kHz, low-pass filter, decimate by 4, feed
  `jl1_process_audio()`. The JL1 signal occupies roughly 516–2484 Hz,
  so the anti-alias filter must pass that band cleanly and suppress
  content above 6 kHz before decimation. A modest FIR or polyphase
  decimator is plenty; what matters is not folding strong out-of-band
  audio (voice, tones, switching noise) into the JL1 band.
- **TX:** encode at 12 kHz, interpolate by 4 with a low-pass filter,
  play at 48 kHz. Do not simply repeat each sample four times without
  filtering — the resulting images waste transmitter power and can
  splatter outside the intended ~2 kHz.
- **44.1 kHz devices** are not an integer ratio. Prefer configuring the
  device to 48 kHz (almost all USB radio interfaces support it); if you
  truly must run at 44.1 kHz, use a proper resampler (e.g. a polyphase
  or windowed-sinc resampler) rather than linear interpolation, which
  audibly degrades a multi-carrier signal.
- **Levels:** keep peaks comfortably below clipping on both paths.
  OFDM has a higher peak-to-average ratio than a single tone; a level
  that looks fine on a voice peak meter can clip JL1. Clipping destroys
  subcarriers across the whole band. The Android JL1 Chat app ships a
  clipping alert for exactly this reason — consider the same in your
  host.
- **Disable audio "enhancements"** on the capture path: echo
  cancellation, noise suppression and AGC all damage a data waveform.
  The host must request raw audio from the OS where that is an option.

## Threading pattern

One `jl1_ctx` is used from one thread at a time; different contexts are
independent (see [API.md](API.md#threading-and-instance-rules)). The
pattern that fits almost every host:

1. Audio callback / capture thread: push 48 kHz blocks into a ring
   buffer. Never decode in the audio callback.
2. Decoder thread: decimate to 12 kHz, call `jl1_process_audio()`,
   push decoded events onto a queue.
3. UI/main thread: consume events, update heard list, chat, map, log.
4. TX path: `jl1_encode()` on demand (it is fast and allocation-light),
   hand the buffer to the playback path, manage PTT around it.

Multiple receivers (e.g. an FM channel and an HF SSB channel) simply
get one context each, possibly on separate decoder threads.

## Host sketches

### WSJT-X-style desktop programs

A Qt/C++ (or similar) weak-signal application already has the right
shape: audio capture at 48 kHz decimated to a 12 kHz internal rate,
a decoder running off the UI thread, a waterfall, rig control via
Hamlib, and a decoded-message list. JL1 differs from the classic
WSJT-X modes in one important way: it is **asynchronous**. There are
no UTC-aligned T/R periods; a frame can start at any moment and a
chat exchange is conversational. The integration is therefore a
continuous streaming decoder (ring buffer + decoder thread) living
alongside, not inside, any period-based decode cycle. The full
research, including the WSJT-X codebase structure, buffer sizes and a
concrete proposed architecture, is in
[WSJTX-INTEGRATION.md](WSJTX-INTEGRATION.md).

### FLDigi

FLDigi is built around modem classes fed with audio and producing text,
with rig control and logging around them. A JL1 modem for FLDigi would
wrap one `jl1_ctx`: FLDigi's audio path supplies samples (convert to
12 kHz float), decoded events become received text with the sender
identity, and transmit text goes through `jl1_encode()` with FLDigi
handling PTT. JL1's message structure (directed/broadcast, ACK,
identity+grid text convention) is richer than a plain text stream, so
a good integration surfaces sender/destination/SNR in the receive pane
rather than flattening everything to characters. Licence note: FLDigi
is GPLv3, libjl1 is GPL-3.0-or-later — compatible.

### SDR++

SDR++ modules are C++ plugins operating on IQ or demodulated audio
streams. The natural JL1 module takes the demodulated audio output of
an FM or SSB demodulator, decimates to 12 kHz, and feeds a decoder
thread; decoded messages appear in the module's panel, and a transmit
path (where the SDR setup supports it) plays encoded PCM back through
the modulator. Because SDR++ can run several demodulators at once,
one `jl1_ctx` per demodulator instance matches its model directly.

### GNU Radio

Two practical routes:

- **Out-of-tree block:** a C++ block wrapping `jl1_ctx`, with a float
  stream input at 12 kHz (decimate in the flowgraph) and message-port
  output carrying decoded events; a companion source/sink pair handles
  TX buffers. This is the clean long-term integration.
- **Python prototype:** use the `ctypes` example from this repository
  inside a Python block to prove the flowgraph first, then graduate to
  the C++ block. The streaming API (arbitrary block sizes, callback/poll events)
  maps directly onto GNU Radio's `work()` calls.

GNU Radio is GPLv3; libjl1's GPL-3.0-or-later is compatible.

### Raspberry Pi

A Pi makes an excellent always-on JL1 node: USB sound interface to the
radio, libjl1 decoding continuously, events logged or forwarded by
your service. Build natively or cross-compile for ARM64
(see [BUILD.md](BUILD.md#arm64--raspberry-pi)). Design notes:

- Run the decoder as a service with the threading pattern above.
  CPU/memory of `jl1-monitor` on actual Raspberry Pi hardware has
  **not yet been measured** (v0.1.0-alpha); on Linux x86_64 a frame
  decodes in ~1 ms (see [PERFORMANCE.md](PERFORMANCE.md)), so a Pi
  node is expected to be comfortable, but that is an expectation, not
  a measurement.
- PTT via GPIO or CAT; add listen-before-talk and rate limiting in
  your policy layer if the node relays or beacons.
- A relay/gateway node must follow the originator-plotting and
  hop/dedupe rules in the protocol specification; libjl1 exposes the
  trailer fields you need, the policy is yours.

### Embedded radio hardware

The core is dependency-free C11 with caller-owned buffers, designed to
port to microcontroller toolchains:

- Link the static library (or compile the sources directly) with your
  BSP; provide PCM from your ADC/DAC path at 12 kHz.
- Budget RAM for one context plus your audio ring buffers. Measured
  on Linux x86_64: ~70 KB per context (RSS delta over 200 contexts;
  includes the message queue and reassembly state), plus the
  streaming RX buffer, hard-capped at 96000 samples = 384 KB as
  float. `sizeof(jl1_message)` is 8920 bytes. Embedded RAM use has
  not yet been measured on a microcontroller target.
- Run PBKDF2 key derivation for ENC sliced or in a background task so
  watchdogs are fed; measure at your lowest clock. (The Monkey Talkie
  firmware learned this the hard way — a blocking derivation reset the
  radio — and the specification now calls it out explicitly.)
- The handheld profile in the protocol specification (short frames,
  directed auto-ACK, no sessions) is the interoperable subset to aim
  for on constrained hardware.

### Your own application

Start from the C example and `jl1-monitor`: they are the smallest
complete hosts. Add audio I/O with your platform library (PortAudio,
miniaudio, ALSA, WASAPI, CoreAudio, a browser `AudioWorklet` with the
WASM build), PTT/CAT with Hamlib or your radio's protocol, and your
own UI/policy. The Python `ctypes` example is the fastest way to
prototype message handling before committing to a native UI.

## Identity, text convention and reporting

Hosts should follow the JL1 text convention so every station looks the
same everywhere: full identity (`CALL[-SSID]`) first in CHAT/CQ text,
Maidenhead grid last, GPS coordinates only as an opt-in extra, location
off by default. libjl1 composes and parses this convention; your UI may
display messages without the system tokens, but must keep them in the
stored data — heard lists, distance/bearing and PSK Reporter reporting
(mode **JL1**) all depend on identity+grid surviving storage and
export. Relayed messages are reported/plotted as their **originator**,
never the repeater. Details: the official specification in
[JungleLink-JL1](https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1)
and the summary in [PROTOCOL-OVERVIEW.md](PROTOCOL-OVERVIEW.md).

## Attribution in your host application

JungleLink (JL1)
Created and originally developed in 2026 by PD1TWO (Dev-Monkey), founder of DX Jungle, the Netherlands.
https://dxjungle.nl

libjl1 is GPL-3.0-or-later with an additional attribution term under
GPLv3 section 7(b) (full wording in the distribution `NOTICE` file).
For the original DX Jungle material, preserve the official
attribution line and backlink in your project's README and
documentation and in the Appropriate Legal Notices your application
displays:

```text
Powered by JungleLink JL1 — DX Jungle
https://dxjungle.nl
```

You are expressly asked to show that line visibly in your About or
credits screen — that is where operators discover where JL1 comes
from. Paste-ready snippet for a credits screen, `--help`/`--about`
output or documentation:

```text
Powered by JungleLink JL1 — DX Jungle
https://dxjungle.nl
JL1 modem: libjl1, GPL-3.0-or-later — see NOTICE for the full
attribution term.
```

If your host shows a version/about string (for example built from
`jl1_version()`), include the attribution with it. The term applies
to the original DX Jungle material only, not to independent JL1
implementations or third-party material, and it does not make your
application a DX Jungle product: keep your own name and branding —
the DX Jungle name, logo and ape artwork are project branding, not
yours to rebrand as your own.

## Safety and good practice for hosts

- Show the ENC legal warning where encryption can be switched on;
  default it off. Encrypted traffic is not permitted on amateur/PMR/CB
  bands in many countries.
- Treat received text as untrusted data: never execute it, never use
  it unsanitised as a path, command or markup.
- Identity is a claim, not authentication; do not build access control
  on callsign alone.
- Automatic TX (beacon, relay, auto-ACK, PING reply) must be an
  explicit operator opt-in, rate-limited, and stoppable. Listen before
  transmitting where your design allows it.
- Transmit only where the operator's licence and local rules allow;
  JL1 frequencies/presets in existing clients are starting points, not
  allocations.
