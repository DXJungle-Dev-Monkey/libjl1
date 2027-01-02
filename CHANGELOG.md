# Changelog

All notable changes to libjl1 are documented here.
The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and libjl1 uses [Semantic Versioning](https://semver.org/) — with the
alpha caveat that the C API may still change before 1.0, while the JL1
wire protocol (version 1) does not change incompatibly.

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

## [0.1.0] — 2027-01-02

First regular release: the tested v0.1.0-alpha code promoted to
v0.1.0 with no functional or wire-protocol changes (JL1 wire
version 1). Version string, README status and citation/archive
metadata (CITATION.cff, .zenodo.json) updated for this release.
The C API may still be refined before 1.0.0.

### Added

- Citation and archive metadata (CITATION.cff, .zenodo.json,
  version 0.1.0) so the release can be cited with a DOI.

### Documentation

- First on-air decode recorded (30 December 2026): receive-only
  libjl1 WASM decoder in the Jungle RTL-SDR WebSDR decoded a live
  JL1 FM transmission on 434.750 MHz (Normal, 14.0 dB SNR). README,
  HISTORY, TESTING and PERFORMANCE updated; the v0.1.0-alpha notes
  below describe the state at release time and are unchanged.
- Authorship and origin documentation: official origin statement for
  JungleLink (JL1) in README, NOTICE and API/integration docs, plus
  new `AUTHORS.md`, `HISTORY.md`, `AGENTS.md` and `llms.txt`. No code,
  API, licence or protocol changes.

## [0.1.0-alpha] — 2026-12-29

First public alpha of libjl1, the official standalone C modem library
for JungleLink JL1 by [DX Jungle](https://dxjungle.nl) (Dev-Monkey).
Goal of this release: an independent developer, without access to any
private repository, can encode and decode a first JL1 message within
15 minutes.

### Added

- Platform-independent C11 library with a stable C interface
  (`include/libjl1/jl1.h`): `jl1_create`, `jl1_configure`,
  `jl1_encode`, `jl1_decode`, `jl1_process_audio`, `jl1_get_snr`,
  `jl1_reset`, `jl1_destroy`, `jl1_version`.
- JL1 wire-version-1 modem: OFDM-like waveform, 43 carriers
  (≈516–2484 Hz, 8 pilots), 12 kHz mono float PCM, Schmidl–Cox
  synchronisation, carrier-frequency-offset correction, pilot channel
  tracking.
- Three speed profiles on one waveform: Robust (BPSK), Normal (QPSK),
  Fast (Gray-coded 16-QAM); rate-1/2 K=7 convolutional FEC with soft
  Viterbi decoding, interleaving and scrambling; CRC-16 modem header
  and CRC-32 frame check.
- Protocol core: callsign+SSID identity (APRS convention), locator,
  broadcast/group/directed addressing, CHAT/CQ, HELLO/beacon,
  CONNECT/CONNECT_ACK/BYE, ACK with fragment bitmap and SNR/speed
  advice, PING/PONG, fragmentation/reassembly.
- Repeater/relay frames (RELAYED + extension-trailer header relay,
  hop count/limit, originator identity for correct plotting).
- Optional payload encryption (ENC) per the JL1 specification —
  ChaCha20-Poly1305 over the message words, readable identity/grid
  prefix, off by default, with the legal warning documented.
- Continuous streaming decoder: 12 kHz PCM in arbitrary block sizes
  with no known frame start, callback on each decoded message
  (latency bound 320 samples + block granularity; worst measured
  207 samples), bounded RX buffer (96000 samples), poll queue as an
  alternative; multiple independent instances per process.
- Examples: `jl1-encode` (text → WAV), `jl1-decode` (WAV → text),
  `jl1-monitor` (continuous PCM stream on stdin), a C integration
  example, a continuous-streaming example, and a
  Python `ctypes` example.
- CMake build for Linux x86_64, Windows x64 and ARM64/Raspberry Pi,
  static and shared libraries, WebAssembly preparation, and GitHub
  Actions CI.
- Documentation: README, API, BUILD, INTEGRATION, TESTING,
  PERFORMANCE, PROTOCOL-OVERVIEW and WSJTX-INTEGRATION research,
  CONTRIBUTING, NOTICE. Protocol specification remains in
  [JungleLink-JL1](https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1).
- Test suite (49 unit checks + 59 streaming checks) and reproducible
  test vectors for all three speed profiles. Cross-validation
  performed: Studio JavaScript ↔ libjl1 WAV exchange in both
  directions at all three speeds, and Monkey Talkie firmware PCM
  fixtures decoded by libjl1 at all three speeds (see
  docs/TESTING.md). Simulated robustness/performance measurements
  with raw CSV data in `tests/results/`.

### Known limitations

- Alpha API: signatures may be refined before 1.0. Pin this release
  if you ship against it.
- No hardware or on-air test of libjl1 itself yet; performance
  figures are arithmetic or simulation (Linux x86_64 only) unless
  explicitly marked otherwise. No direct acoustic/WAV exchange with
  JL1 Chat (Android) yet, and no Raspberry Pi hardware measurement.
- WebAssembly is prepared for (CMake recognises Emscripten and builds
  the static library) but an Emscripten build has not yet been run or
  tested, and no packaged WASM build is part of this alpha.
- `jl1-monitor` decodes from a WAV file or raw PCM on stdin; it does
  not capture from a live audio device.
- No ARQ/session state machine: ACK frames encode/decode, but retry
  and auto-ACK policy belong to the host. BBS frame types are
  reported as unknown types, not implemented.
- The library contains no audio-device, PTT, CAT, networking or UI
  code by design; hosts provide those (docs/INTEGRATION.md).

### Licence

GPL-3.0-or-later, with the GPLv3 section 7(b) attribution term in
NOTICE: preserve the official attribution line
"Powered by JungleLink JL1 — DX Jungle" with the backlink to
https://dxjungle.nl, and show it visibly in your About/credits
screen.
