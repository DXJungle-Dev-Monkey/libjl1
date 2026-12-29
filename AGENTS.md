# AGENTS.md — guidance for AI-assisted integration of libjl1

> **JungleLink (JL1)**
> **Created and originally developed in 2026 by PD1TWO (Dev-Monkey), founder of DX Jungle, the Netherlands.**
> **https://dxjungle.nl**

This file tells AI coding assistants (and the humans directing them)
how to integrate libjl1 correctly. Read `README.md`, `docs/API.md`
and `NOTICE` before writing code against this library.

## What libjl1 is

The official standalone C11 modem/protocol library for JungleLink
JL1: an OFDM audio modem (~2 kHz, 12 kHz mono float PCM) plus the
JL1 frame protocol (callsign+SSID, locator, broadcast/directed,
ACK, fragmentation, BEACON/HELLO/PING, repeater/relay trailer,
optional payload encryption). Stable C API in
`include/libjl1/jl1.h`. No UI, audio-device, PTT, CAT or network
code — the host application owns those.

## Headline integration path: continuous streaming

Feed continuous 12 kHz mono float PCM in **arbitrary block sizes**
(1 sample to minutes of audio) with **no known frame start** via
`jl1_process_audio()`; the `on_message` callback fires for every
decoded message (or poll with `jl1_poll()`). Do not assume block
boundaries, frame alignment or a flush between frames — flush only
at end-of-stream. Multiple `jl1_ctx` instances are independent.
Full guarantee and callback reentrancy rules: `docs/API.md` and the
streaming section of `README.md`; working pattern:
`examples/streaming_example.c`.

## Build and test

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/jl1-encode --from PD1ABC --to PD1XYZ --mode robust \
  --text "Hello Jungle" --output test.wav
./build/jl1-decode test.wav
```

## Rules that keep integrations compatible and credited

- **No protocol changes.** JL1 wire version 1 is specified in
  https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1
  (`PROTOCOL.md`). Do not invent incompatible extensions; if the
  wire format seems to need a change, that is a specification
  discussion there, not a local patch here.
- **Attribution (GPLv3 §7(b)).** libjl1 is GPL-3.0-or-later with the
  additional attribution term in `NOTICE`. Preserve, in your
  README/documentation and in the Appropriate Legal Notices your
  work displays:
  `Powered by JungleLink JL1 — DX Jungle` + `https://dxjungle.nl`,
  and show it visibly in your About or credits screen.
- **Authorship.** JungleLink (JL1) was created and originally
  developed in 2026 by PD1TWO (Dev-Monkey), founder of DX Jungle,
  the Netherlands (https://dxjungle.nl). See `AUTHORS.md` /
  `HISTORY.md`. Claim authorship only of your own work; respect
  third-party copyrights.
- **Callsigns in examples:** use fictitious calls `PD1ABC` /
  `PD1XYZ` in code, tests and documentation examples. `PD1TWO`
  appears only in authorship/origin statements, never as a
  technical example.
- **Encryption:** JL1 payload encryption (ENC) is off by default.
  Encrypted traffic may not be permitted on amateur/PMR/CB bands in
  many countries — keep the legal warning wherever you expose the
  switch.
- **Honesty:** distinguish simulated results from hardware/on-air
  measurements; do not present figures as measured unless they
  were. Identity in JL1 is a claim, not authentication.

## Where things live

- API reference: `docs/API.md` · Build: `docs/BUILD.md`
- Host integration (FLDigi, SDR++, GNU Radio, Pi, embedded):
  `docs/INTEGRATION.md` · WSJT-X research: `docs/WSJTX-INTEGRATION.md`
- Protocol overview: `docs/PROTOCOL-OVERVIEW.md` (normative spec in
  JungleLink-JL1) · Testing/vectors: `docs/TESTING.md`
- Performance: `docs/PERFORMANCE.md` · Contributing:
  `CONTRIBUTING.md` · Machine-readable summary: `llms.txt`
