![JungleLink JL1 — DX Jungle](assets/jl1.svg)

# libjl1

### libjl1 — One protocol. Any radio. Any platform.

**Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).**

[![CI](https://github.com/DXJungle-Dev-Monkey/libjl1/actions/workflows/ci.yml/badge.svg)](https://github.com/DXJungle-Dev-Monkey/libjl1/actions/workflows/ci.yml)
[![License: GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-green.svg)](LICENSE)
[![Release](https://img.shields.io/github/v/release/DXJungle-Dev-Monkey/libjl1?include_prereleases)](https://github.com/DXJungle-Dev-Monkey/libjl1/releases)

`libjl1` is the official standalone modem library for **JungleLink JL1**,
the digital radio messaging protocol developed by
**[DX Jungle](https://dxjungle.nl)** (Dev-Monkey). It is a platform-independent
C11 library with a stable C interface, so any application — a desktop
program, an SDR tool, a Raspberry Pi node, embedded radio firmware, or your
own experiment — can encode and decode JL1 without depending on
JungleLink Studio, the JL1 Chat Android app, or Monkey Talkie firmware.

JL1 carries short text messages, station announcements and link checks as
audio packets of roughly 2 kHz bandwidth over ordinary FM or SSB radio.
The same waveform is already spoken by JungleLink Studio on
[dxjungle.nl](https://dxjungle.nl), by the JL1 Chat Android app, and by the
Monkey Talkie 950 Pro JL1 Chat Edition handheld firmware. `libjl1` packages
that proven modem and protocol core as a reusable library.

> **Status: v0.1.0.** First regular release, promoting the tested
> v0.1.0-alpha code without functional or wire changes. The wire protocol
> (JL1 wire version 1) is unchanged and compatible with the existing
> implementations; the C API may still change before 1.0. See
> [Status and limitations](#status-and-limitations) for an honest account of
> what is proven, what is simulated, and what is not done yet.

## Quickstart — your first JL1 message in 15 minutes

You need a C compiler and CMake 3.16 or newer. No radio is required for
this first test: encoding produces a WAV file, decoding reads it back.

```sh
git clone https://github.com/DXJungle-Dev-Monkey/libjl1.git
cd libjl1
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

Encode a message to audio (use your own callsign in real use; `PD1ABC` and
`PD1XYZ` here are fictitious examples):

```sh
./build/jl1-encode --from PD1ABC --to PD1XYZ \
  --mode robust --text "Hello Jungle" --output test.wav
```

Decode it back:

```sh
./build/jl1-decode test.wav
```

```text
CHAT PD1ABC -> PD1XYZ msg_id 1 [robust, SNR 26.6 dB, freq offset +0.0 Hz]
  Hello Jungle
```

That is a complete JL1 frame — header, FEC, CRCs and all — produced and
recovered by the library alone. From here:

- **Live audio:** `./build/jl1-monitor` decodes a continuous
  12 kHz PCM stream from a WAV file or raw PCM on stdin (pipe your
  capture tool into it; the library itself never touches a sound card).
- **Streaming example:** `./build/jl1-streaming-example` shows the
  continuous-streaming loop described below.
- **Embed it:** read the [API reference](docs/API.md) and the C example in
  `examples/`. A Python example using `ctypes` is included as well.
- **Understand the wire format:** the official specification lives in the
  [JungleLink-JL1 protocol repository](https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1);
  [docs/PROTOCOL-OVERVIEW.md](docs/PROTOCOL-OVERVIEW.md) is a short summary
  that points there.
- **Integrate into a host application** (WSJT-X-style programs, FLDigi,
  SDR++, GNU Radio, embedded): [docs/INTEGRATION.md](docs/INTEGRATION.md),
  and specifically [docs/WSJTX-INTEGRATION.md](docs/WSJTX-INTEGRATION.md).

## Continuous streaming — the headline integration path

libjl1 is built to sit behind a live receiver: **feed it continuous
12 kHz mono float PCM in arbitrary block sizes, with no knowledge of
where frames start, and get a callback for every decoded message.**
This is the path Jungle SDR and external integrations (SDR tools,
digimode programs, gateways) are expected to use:

- **Arbitrary block sizes** — 1 sample, a sound-card period, or
  minutes of audio per `jl1_process_audio()` call; block boundaries
  have no effect on what is decoded. Verified identical callbacks for
  block sizes 1, 7, 128, 333, 1024, 4096, 12000 and a pseudo-random
  sequence.
- **Unknown frame start** — frames may begin at any sample offset,
  preceded and followed by silence or noise; synchronisation and
  frequency-offset correction are internal. Verified at offsets
  0, 1, 12345 and 100000 samples in silence and in AWGN.
- **Callback on decode** — `on_message` fires synchronously in the
  caller's thread during the `jl1_process_audio()` call that completes
  the frame, at the latest after 320 further samples (26.7 ms of
  audio) beyond the frame's payload end plus your own block
  granularity (worst measured latency 207 samples ≈ 17.2 ms). No
  `jl1_flush()` is needed while the stream continues; flush only at
  end-of-stream. A poll queue (`jl1_poll()`) is available if you
  prefer not to use a callback.
- **Bounded memory** — the internal RX buffer never exceeds
  `JL1_RX_BUFFER_MAX_SAMPLES` (96000 samples = 384 KB as float),
  however long the stream runs; `jl1_rx_buffered()` reports occupancy.
  60 s of noise and 60 s of silence produced zero false callbacks, and
  a 3-minute mixed stream decoded 9/9 frames.
- **Back-to-back frames** need no extra gap beyond the waveform's own
  guards (minimum verified inter-frame gap: 0).

See `examples/streaming_example.c` for the Jungle-SDR-style loop and
[docs/API.md](docs/API.md#continuous-streaming-guarantee) for the exact
guarantee and callback reentrancy rules.

## What libjl1 does

| Area | Included |
| --- | --- |
| Modem | OFDM-like waveform, 43 carriers (≈516–2484 Hz), 8 pilots, Schmidl–Cox synchronisation, carrier-frequency-offset estimation/correction, per-symbol pilot channel tracking |
| Speeds | Robust (BPSK), Normal (QPSK), Fast (Gray-coded 16-QAM) on the same waveform |
| Error control | Rate-1/2, constraint-length-7 convolutional FEC (133/171 octal), soft-decision Viterbi, block interleaving, deterministic scrambling |
| Integrity | CRC-16/CCITT modem header, CRC-32/ISO-HDLC frame check |
| Audio interface | Streaming mono PCM, float samples at 12,000 Hz; encode to a PCM buffer, decode from arbitrarily sized chunks |
| Addressing | Callsign + SSID (`CALL[-SSID]`, APRS convention, SSID 0 = bare call, `-7` handheld default), Maidenhead locator, broadcast (`*`), group (`@GROUP`) and directed messages |
| Message types | CHAT, CQ, HELLO/beacon, CONNECT/CONNECT_ACK/BYE sessions, ACK with fragment bitmap + SNR/speed advice, PING/PONG |
| Reliability | Fragmentation and reassembly; ACK frames with fragment bitmap (retry/ARQ policy stays with the host) |
| Relay | Repeater/relay frames: RELAYED + extension-trailer (TLV) header relay, hop count/limit, originator plotting rules |
| Encryption | Optional JL1 payload encryption (ENC): ChaCha20-Poly1305 over the message words only, callsign/grid prefix stays readable. **Off by default** — see the legal warning below |
| Reporting | Per-message SNR estimate and frequency offset |
| Instances | Multiple independent decoder instances in one process; no global state in the API |

Deliberately **not** in the library: user interface, audio devices, PTT,
CAT/rig control, networking, logging, and station policy (when to beacon,
when to repeat, whom to ACK automatically). Those belong to the host
application — see [docs/INTEGRATION.md](docs/INTEGRATION.md). This split is
what makes the same core usable from a Qt desktop program, a GNU Radio
block, or bare-metal firmware.

## Modes at a glance

All three speeds share one waveform: 12 kHz mono PCM, FFT 256 with a
64-sample cyclic prefix, 320-sample (26.667 ms) symbols, 35 data carriers
plus 8 pilots in bins 11–53 (515.625–2484.375 Hz).

| Mode | Modulation | Coded bits/symbol | Gross information rate* | Intended use |
| --- | --- | ---: | ---: | --- |
| Robust | BPSK | 35 | ≈656 bit/s | Weak signals, HF SSB, marginal paths |
| Normal | QPSK | 70 | ≈1313 bit/s | Default for FM and good SSB paths |
| Fast | 16-QAM | 140 | ≈2625 bit/s | Strong local FM signals, short airtime |

\* Before preamble/header overhead and frame overhead; net rates and the
arithmetic behind them are in [docs/PERFORMANCE.md](docs/PERFORMANCE.md).
Measured decode performance versus SNR is reported there too, with
simulations and hardware tests clearly separated — no figure in this
repository is presented as measured unless it was.

## The JL1 family

One protocol, one home at [DX Jungle](https://dxjungle.nl):

| Project | What it is |
| --- | --- |
| **[JungleLink-JL1](https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1)** | Public protocol home: wire specification, text conventions, reference codec |
| **libjl1** (this repository) | Standalone C modem/protocol library for third-party integration |
| **[JungleLink Studio](https://dxjungle.nl/tech/junglelink-studio.html)** | Full browser station on dxjungle.nl (CAT/PTT, chat, beacon, repeater, BBS gateway) |
| **[JL1 Chat (Android)](https://dxjungle-dev-monkey.github.io/JL1-Android/)** | Chat client, acoustic via phone speaker/microphone or Bluetooth companion to the handheld |
| **[Monkey Talkie 950 Pro — JL1 Chat Edition](https://github.com/DXJungle-Dev-Monkey/Monkey-Talkie-950-Pro)** | Handheld firmware with JL1 as a background decoder |

A message encoded by libjl1 is meant to be decoded by all of them, and
vice versa. Cross-validation against Studio, Android and the handheld
firmware is described in [docs/TESTING.md](docs/TESTING.md).

## Building

CMake, C11, no required third-party dependencies for the core library.
Linux x86_64, Windows x64 and ARM64 / Raspberry Pi are supported targets;
both static and shared libraries can be built, and the core is kept
WebAssembly-friendly (Emscripten preparation in
[docs/BUILD.md](docs/BUILD.md)).

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release   # static + shared by default
cmake --build build -j
cmake --install build --prefix /usr/local   # optional
```

Full instructions, cross-compilation and per-platform notes:
[docs/BUILD.md](docs/BUILD.md).

## Examples

| Program | Purpose |
| --- | --- |
| `jl1-encode` | Text message → WAV file |
| `jl1-decode` | WAV file → decoded messages |
| `jl1-monitor` | Decode a continuous PCM stream (WAV file or raw PCM on stdin) |
| `jl1-streaming-example` | Continuous streaming: arbitrary blocks in, callback out |
| `jl1-integration-example` | Minimal embedding of the API in your own program |
| Python example | `examples/python/jl1_ctypes.py` — encode/decode from Python via `ctypes` |

## Status and limitations

Honest alpha framing, because a modem library is only useful if you know
exactly what has been proven:

- **Wire compatibility is the contract.** libjl1 implements JL1 wire
  version 1 as specified in
  [JungleLink-JL1 PROTOCOL.md](https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1/blob/main/PROTOCOL.md).
  It introduces no protocol changes and no incompatible extensions.
- **API stability:** the C API in `include/libjl1/jl1.h` is versioned
  (`jl1_version()`), but as an alpha it may still change before 1.0.
  Pin a release if you ship against it.
- **Simulated vs. hardware-tested:** loopback, noise and frequency-offset
  results in this repository are simulations unless a result explicitly
  says it was measured on hardware or on air. The existing JL1
  implementations (Studio, Android, Monkey Talkie firmware) are
  hardware-tested; libjl1's own cross-checks against them are listed in
  [docs/TESTING.md](docs/TESTING.md) with their exact scope. For
  v0.1.0-alpha that scope is: Studio JavaScript ↔ libjl1 WAV exchange
  in both directions at all three speeds (6 Studio-generated vectors
  decoded by libjl1; 5 libjl1-generated vectors decoded by Studio),
  plus the Monkey Talkie firmware's PCM compatibility fixtures decoded
  by libjl1 at all three speeds. **First on-air decode:
  30 December 2026** — a receive-only libjl1 WASM decoder in the
  Jungle RTL-SDR WebSDR at dxjungle.nl decoded a live JL1 FM
  transmission on 434.750 MHz (Normal, 14.0 dB SNR); see
  [HISTORY.md](HISTORY.md) and [docs/TESTING.md](docs/TESTING.md).
  No acoustic test against JL1 Chat yet; that remains planned, not
  claimed.
- **Weak-signal performance** is not claimed beyond measured/simulated
  figures in [docs/PERFORMANCE.md](docs/PERFORMANCE.md). JL1 is a
  messaging mode in ~2 kHz, not a weak-signal mode in the FT8 sense.
- **Encryption legality:** optional payload encryption (ENC) is off by
  default. Encrypted traffic is **not permitted on amateur, PMR or CB
  bands in many countries**; the operator is responsible for using it
  only where the rules allow. Station identification stays readable, but
  that alone does not make encrypted traffic lawful everywhere.
- **Identity is a claim, not authentication.** CRCs detect corruption,
  not spoofing. Never execute received text as a command.
- Transmit only where your licence and local rules allow, listen first,
  and supervise automatic transmissions appropriately.

## Documentation

- [docs/API.md](docs/API.md) — C API reference, streaming model, threading rules
- [docs/BUILD.md](docs/BUILD.md) — building on Linux, Windows, ARM64/Raspberry Pi, WASM
- [docs/INTEGRATION.md](docs/INTEGRATION.md) — embedding in host applications
- [docs/WSJTX-INTEGRATION.md](docs/WSJTX-INTEGRATION.md) — research: how libjl1 could fit WSJT-X
- [docs/PROTOCOL-OVERVIEW.md](docs/PROTOCOL-OVERVIEW.md) — short protocol summary (spec lives in JungleLink-JL1)
- [docs/TESTING.md](docs/TESTING.md) — test vectors and cross-validation methodology
- [docs/PERFORMANCE.md](docs/PERFORMANCE.md) — bandwidth/rate arithmetic and measured results
- [CONTRIBUTING.md](CONTRIBUTING.md) — how to contribute
- [CHANGELOG.md](CHANGELOG.md) — release history
- [AUTHORS.md](AUTHORS.md) — authorship and origin of JungleLink (JL1)
- [HISTORY.md](HISTORY.md) — how JL1 and libjl1 came to be

## Licence and credits

> **JungleLink (JL1)**
> **Created and originally developed in 2026 by PD1TWO (Dev-Monkey), founder of DX Jungle, the Netherlands.**
> **https://dxjungle.nl**

> **Powered by JungleLink JL1 — DX Jungle**
> **https://dxjungle.nl**

See [AUTHORS.md](AUTHORS.md) for the authorship record and
[HISTORY.md](HISTORY.md) for the origin and history of JL1 and libjl1.

**JungleLink JL1 and libjl1 are developed by [DX Jungle](https://dxjungle.nl)
(Dev-Monkey).** dxjungle.nl is the home of the project: that is where
JungleLink Studio runs, where the operator community lives, and where the
protocol is built and tested on real radios.

libjl1 is free software under the
[GNU General Public License, version 3 or later](LICENSE)
(GPL-3.0-or-later), consistent with the other public JL1 implementations
and compatible with integration into GPLv3 hosts such as WSJT-X
(see [docs/WSJTX-INTEGRATION.md](docs/WSJTX-INTEGRATION.md) for the
licence analysis), with the attribution term in [NOTICE](NOTICE) under
GPLv3 section 7(b): you may use, study, share and modify the code under
the GPL, but the official attribution line above and the backlink to
**https://dxjungle.nl** must stay in place — in the README and
documentation of derived works, and in the Appropriate Legal Notices
displayed by works containing this code. Developers are expressly asked
to also show the attribution line visibly in their About or credits
screen. This term covers the original DX Jungle material only, not
independent implementations of the JL1 protocol or third-party
material. The DX Jungle name, logo and ape artwork are project
branding, not yours to rebrand as your own: derived works use their own
name and branding while keeping the attribution. Original documentation
is licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/):
credit **DX Jungle (dxjungle.nl)** and Dev-Monkey, link to the licence,
and indicate changes. The banner in `assets/jl1.svg` is DX Jungle
artwork under the same CC BY 4.0 documentation licence.

*Keep things Monkey Proof.* 🍌
