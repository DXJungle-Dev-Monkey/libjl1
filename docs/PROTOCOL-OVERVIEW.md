# JungleLink JL1 protocol — overview

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

This is a **short summary** to orient libjl1 users. It is not the
specification and must not be implemented from. The official, normative
specification is **PROTOCOL.md** in the public protocol repository:

> **<https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1>**

If this overview and PROTOCOL.md ever disagree, PROTOCOL.md wins.
libjl1 implements JL1 **wire version 1** exactly as specified there and
introduces no protocol changes or incompatible extensions.

## What JL1 is

JungleLink JL1, developed by [DX Jungle](https://dxjungle.nl)
(Dev-Monkey), carries short text messages, station announcements and
link checks as audio packets of roughly 2 kHz bandwidth over ordinary
FM or SSB radio — from a handheld to a PC, from 11 metres to
70 centimetres, without using the internet as the message transport.
Existing implementations: JungleLink Studio (web, dxjungle.nl),
JL1 Chat (Android), and the Monkey Talkie 950 Pro JL1 Chat Edition
firmware. libjl1 is the standalone C library for third parties.

## Physical layer in one paragraph

OFDM-like waveform at 12 kHz mono PCM: FFT 256, cyclic prefix 64,
320-sample (26.667 ms) symbols, 43 carriers in bins 11–53
(515.625–2484.375 Hz) of which 8 are pilots and 35 carry data.
Schmidl–Cox preamble synchronisation with carrier-frequency-offset
correction, known second preamble symbol for channel estimation,
per-symbol pilot tracking. Three speeds on the same waveform —
**Robust** BPSK, **Normal** QPSK, **Fast** Gray-coded 16-QAM — all
with rate-1/2, constraint-length-7 convolutional FEC, soft Viterbi
decoding, block interleaving and deterministic scrambling. A robust
BPSK modem header (magic, speed, packet length, CRC-16/CCITT) precedes
the payload; packets are 1–512 bytes including the complete frame.

## Frame format in one paragraph

Each packet carries one JL1 frame: magic `JL`, version/type byte,
flags, session ID, message ID, fragment index/count, source and
destination identities, payload, and a CRC-32/ISO-HDLC over all
preceding bytes. Message types include HELLO (also used for beacons),
CONNECT/CONNECT_ACK/BYE sessions, CHAT, CQ, ACK (fragment bitmap +
SNR/speed advice), PING/PONG, and BBS kinds for the JungleBBS gateway.
Broadcast and group traffic never requests ACK; directed traffic can,
with selective-repeat retransmission of missing fragments.

## Identity, addressing, text convention

- Station identity is `CALL[-SSID][@QUALIFIER]`, adopting the APRS
  SSID convention: SSID 0–15, SSID 0 written as the bare call (home
  station), `-7` the handheld default. `CALL` and `CALL-7` are
  **different stations** everywhere — header, text prefix, ACK source,
  relay trailer — and are never merged. Directed traffic to the bare
  call is answered by the SSID station from its full identity
  (bare-call alias rule), so older bare-call clients keep working.
- Destinations: a full identity (directed), `*` (broadcast), or
  `@GROUP`.
- CHAT/CQ text carries the sender in the text itself: full identity
  first, Maidenhead grid last, GPS coordinates only as an opt-in
  extra; location sending is **off by default**. This keeps identity
  and grid alive in heard lists, logs and exports, and enables PSK
  Reporter reporting (mode JL1) and distance/bearing between heard
  stations. Header addressing remains authoritative for routing.
- Text is UTF-8 (emoji welcome), length limits count bytes, control
  code points are never sent.

## Relay, encryption, BBS — the three extensions to know

- **Header relay:** a repeater re-sends the original frame unchanged
  (same source, destination, core payload), setting RELAYED +
  EXT_TRAILER flags and appending a TLV extension trailer (ORIGIN,
  LAST_RELAY, PATH, hop count/limit, …). Clients plot the
  **originator**, never the repeater; the repeater shows only as
  ↻ via detail unless it also transmits as a station in its own
  right. Directed CHAT keeps its destination through a repeater, and
  the endpoint's ACK may be relayed back; a repeater never originates
  an ACK. Repeating is default-off and an explicit operator choice.
- **Payload encryption (ENC, optional, default off):** only the
  message words are encrypted (ChaCha20-Poly1305, PBKDF2-HMAC-SHA256
  key derivation with specified parameters); callsign/grid prefix and
  header stay readable so identification, ACKs and reporting keep
  working. Wrong/no key shows `[encrypted]`, never gibberish.
  ⚠ Encrypted traffic is not permitted on amateur/PMR/CB bands in
  many countries — see the specification's legal warning.
- **BBS (JL5):** a home station can offer a public BBS room over JL1
  radio frames — connect over the ether, read the room, leave a
  message, no internet, grant, login or pairing required for the
  public room. libjl1 carries the frames; BBS server behaviour is the
  gateway application's business.

## Honesty rules that apply to every implementation

- Identity is a claim, not authentication. CRCs detect corruption,
  not spoofing. Received text is never executed as a command.
- Simulated loopback figures are not RF range or weak-signal
  guarantees; say which kind of result you are reporting.
- Automatic transmission (beacon, relay, auto-ACK) is always an
  explicit operator choice, rate-limited and stoppable.
- Transmit only where your licence and local rules allow; preset
  frequencies in clients are starting points, not allocations.

## Where to read next

- Normative specification, identity/SSID table, ENC test vector,
  relay rules, BBS protocol:
  <https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1>
- libjl1 API: [API.md](API.md) · Integration: [INTEGRATION.md](INTEGRATION.md)
- Try it live: [JungleLink Studio](https://dxjungle.nl/tech/junglelink-studio.html)
  on [dxjungle.nl](https://dxjungle.nl), home of DX Jungle.
