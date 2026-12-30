# History

> **JungleLink (JL1)**
> **Created and originally developed in 2026 by PD1TWO (Dev-Monkey), founder of DX Jungle, the Netherlands.**
> **https://dxjungle.nl**

## Origin

JungleLink (JL1) was created and originally developed in 2026 by
**PD1TWO (Dev-Monkey)**, founder of [DX Jungle](https://dxjungle.nl)
in the Netherlands, as an original digital radio messaging protocol:
short text messages, station announcements and link checks as audio
packets of roughly 2 kHz bandwidth over ordinary FM or SSB radio,
without using the internet as the message transport.

JL1 first lived inside DX Jungle's own implementations:

- **JungleLink Studio** — the full browser station on dxjungle.nl,
  where the original modem and protocol were developed.
- **Monkey Talkie 950 Pro — JL1 Chat Edition** — handheld firmware
  with JL1 as a background decoder.
- **JL1 Chat (Android)** — chat client, acoustic via phone
  speaker/microphone or Bluetooth companion to the handheld.

The public protocol specification lives in the
[JungleLink-JL1](https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1)
repository.

## libjl1

On **29 December 2026**, the modem and protocol core were extracted
into **libjl1**, the official standalone open-source C library, and
released as **v0.1.0-alpha**:
https://github.com/DXJungle-Dev-Monkey/libjl1/releases/tag/v0.1.0-alpha

libjl1 is a faithful C11 port of the proven Studio (JavaScript) and
JL1 Chat (Java) implementations — no protocol changes, JL1 wire
version 1 exactly as specified — cross-validated with JungleLink
Studio in both directions at all three speed profiles, with CI green
on Linux x86_64, Windows x64 and ARM64. Its headline integration
path is the continuous streaming decoder: 12 kHz PCM in arbitrary
block sizes, no known frame start, callback on decode.

The goal of libjl1 is that JL1 can grow worldwide and be developed
further by anyone — in WSJT-X-style programs, FLDigi, SDR++, GNU
Radio, on a Raspberry Pi, in embedded radio hardware, or in a
homebrew client — while the historical origin of the protocol and
its relationship with PD1TWO, Dev-Monkey and DX Jungle remain
durably, publicly and verifiably recorded. That record is
[AUTHORS.md](AUTHORS.md) and the attribution term in
[NOTICE](NOTICE).

## First on-air decode

**First on-air decode — 30 December 2026.** One day after the
v0.1.0-alpha release, a receive-only libjl1 decoder compiled to
WebAssembly (WASM) and embedded in the Jungle RTL-SDR WebSDR at
[dxjungle.nl](https://dxjungle.nl) decoded a live JL1 transmission
on air: 434.750 MHz FM, Normal profile, reported SNR 14.0 dB,
broadcast chat from a handheld. The decoder was built from the
public libjl1 library alone — continuous PCM from the SDR in,
decode callback out, exactly the streaming integration path this
library is designed for. This is a single-station reception log
entry, not a range or weak-signal measurement; simulated figures
elsewhere in this repository remain simulations.

*Keep things Monkey Proof.* 🍌
