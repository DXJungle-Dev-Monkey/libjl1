# libjl1 and WSJT-X: integration research

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

This document researches how libjl1 — the standalone C modem library
for JungleLink JL1 — *could* be integrated into WSJT-X. It is a design
study only:

- **No contact has been made with the WSJT-X developers about JL1.**
- **No external pull request has been submitted, and none is implied.**
- Nothing here commits the WSJT-X project to anything. If this work is
  ever taken further, it starts with a conversation with that team,
  on their terms.

The short version: the audio rates line up beautifully (both worlds
are 12 kHz internally), the licences are compatible (GPLv3 /
GPL-3.0-or-later), and the hard part is not DSP — it is that WSJT-X is
built around UTC-timed T/R periods while JL1 is an asynchronous,
conversational messaging mode. A credible integration is therefore a
continuous streaming decoder living *alongside* the period-based
decoder, not a new entry in the period machinery.

## What WSJT-X is, structurally

Facts in this section are from the WSJT-X project's own developer page,
user guide and public source repository; sources are listed at the
end. Where a detail could not be verified from those sources, it is
marked *unverified* rather than asserted.

- **Languages:** the user interfaces (WSJT-X, MAP65, QMAP) are Qt/C++;
  most signal processing, encoding and decoding is Fortran; a few
  utilities are C. A single top-level CMake script builds the three
  applications for Windows, Linux and macOS. [1]
- **Repository:** source for released versions is public at
  `github.com/WSJTX/wsjtx`, with history back to the project's 2005
  open-source origins; the older SourceForge repository is referenced
  in the user guide. [1][2][3]
- **Licence:** GPLv3. [1][2]
- **Modes:** FST4, FT4, FT8, JT4, JT9, JT65, Q65, MSK144, WSPR, FST4W
  and Echo (eleven protocols in the 2.7/3.0-era guides). The QSO modes
  use **timed transmit/receive sequences of specific lengths,
  synchronised with UTC**. [2][3]
- **Rig control** is via Hamlib; audio devices are configured for
  **48,000 Hz, 16-bit** at the sound-card boundary. [2]

### Where the decoders live

The Fortran signal-processing code lives under `lib/` in the source
tree. The decoder subprocess entry point is `lib/jt9.f90`, which calls
the large `multimode_decoder` dispatcher in `lib/decoder.f90`; that
dispatcher routes to per-mode decoder modules (e.g. `lib/ft8_decode.f90`,
`lib/q65_decode.f90`, and their JT65/JT9/FT4/FST4/MSK144 counterparts).
Encoders are likewise Fortran subroutines (e.g. `genft8` plus a
waveform generator), declared to the C++ GUI as `extern "C"` symbols
with the Fortran trailing-underscore convention and called directly
for transmit. [4]

Decoding, by contrast, does **not** happen by direct calls from the
GUI: WSJT-X launches the `jt9` program as a subprocess and exchanges
data with it through shared memory (a large `dec_data` block whose
layout is shared between `commons.h` on the C side and `lib/jt9com.f90`
on the Fortran side, including an `RX_SAMPLE_RATE` of 12000).
[4][5] This multi-process split keeps intensive decoding off the GUI
thread and isolates it from the interface.

*Unverified in detail:* the exact current field layout of `dec_data`,
the precise handshake, and how much of this changed in the 3.x series.
Any real integration must read the current source, not this summary.
(Third-party forks found during research add their own decoder-engine
APIs; those are **not** upstream WSJT-X and are not relied on here.)

### Audio path and sample rates — the good news

- Sound card: **48 kHz, 16-bit** in and out. [2]
- Internal receive processing: **12 kHz**. The guide describes
  acquiring 48 kHz samples and immediately downsampling to 12 kHz for
  spectra/waterfall and decoding; FT8 reception is 12,000 samples/s
  over the 15 s period (180,000 samples, 12.64 s of actual
  transmission). [2][6]
- Transmit waveforms are generated at 48 kHz (e.g. FT8 tone sequences
  rendered with `fsample = 48000`). [4]

**libjl1 is 12 kHz mono float PCM natively.** On receive, JL1 audio is
already exactly what WSJT-X's internal path produces after decimation
— no resampling beyond what WSJT-X already does. On transmit, libjl1's
12 kHz output needs the same ×4 interpolation to 48 kHz that any
12 kHz-native waveform would (see
[INTEGRATION.md](INTEGRATION.md#sample-rate-conversion-48-khz--12-khz)).
Sample rate is a non-issue; this is the single luckiest fact in the
whole integration.

### Buffers and decode triggering — the design tension

WSJT-X decoding is **period-driven**:

- Audio accumulates into period-sized buffers (FT8: 15 s periods,
  180,000 samples at 12 kHz; FT4: 7.5 s; JT65/Q65/FST4: longer).
- Decoding is triggered by the period clock, including staged/early
  decodes within a period (FT8 stages reported at roughly 11.8, 13.5
  and 14.4 s into the period in current versions) so results are ready
  before the next period. [7]
- Transmissions start at period boundaries; sequencing, auto-sequencing
  and message parsing all assume structured messages (77-bit or 72-bit
  payloads) in known slots. [2][3]

JL1 is the opposite shape:

- **Asynchronous:** a frame (roughly 0.25–6.4 s depending on mode and
  size; see [PERFORMANCE.md](PERFORMANCE.md)) can start at any moment.
  There is no UTC slot, no even/odd period, no structured 77-bit
  message — payloads are UTF-8 text with callsign/SSID/grid
  conventions, directed/broadcast addressing, ACKs, fragmentation,
  beacons, PING/PONG and relaying.
- **Conversational:** a chat exchange is turn-taking at human speed,
  with ACK/turnaround between fragments, not an auto-sequenced QSO
  script.
- **Continuous receive:** the decoder must run all the time, acquiring
  preambles whenever they appear — exactly libjl1's streaming
  `jl1_process_audio()` model.

Forcing JL1 into the period decoder would be wrong in both directions:
it would add up to a period of latency to a chat mode, and it would
contort WSJT-X's dispatcher, shared-memory layout and message model
around a mode that shares none of their assumptions. The integration
below therefore keeps JL1 beside the period machinery.

### Threading

WSJT-X already separates GUI (Qt main thread), audio capture,
waterfall/spectrum computation, and decoding (the `jt9` subprocess,
with multithreaded FT8 decoding in recent versions). A JL1 streaming
decoder fits as one more worker: a dedicated thread (or a thread in
the decoder subprocess — see options) consuming the 12 kHz stream from
a ring buffer and emitting decoded-message events to the GUI via Qt
signals/queued connections. libjl1 contexts are single-threaded by
contract and independent of each other, which matches this model
directly (see [API.md](API.md#threading-and-instance-rules)).

### How a new mode is added today (observed shape)

There is no documented plugin API for third-party modes; adding a mode
to WSJT-X means changing WSJT-X. From the source layout and guides,
the touch points are approximately:

1. A Fortran (or C) encoder/decoder under `lib/`, plus a dispatch case
   in `multimode_decoder` (`lib/decoder.f90`).
2. Mode enumeration and per-mode parameters (period, submodes) in the
   C++ configuration/GUI layer, mode menu entries, and settings
   persistence.
3. Message packing/parsing for the mode's payload format, decoded-text
   display, highlighting, logging (ADIF) and UDP reporting.
4. Frequencies table entries, waterfall behaviour, TX sequencing.
5. Documentation in the user guide and protocol specifications.

*Unverified:* the exact current file-by-file list; this is the shape,
not a checklist to code against. The key point for JL1 is that steps
2–4 assume a period-based structured-message QSO mode — which JL1 is
not — so a JL1 addition would be a new *kind* of mode in WSJT-X, not
just a new row in the mode table. That is a design conversation for
the WSJT-X team, not a patch to surprise them with.

## Licence compatibility

- WSJT-X: **GPLv3**. [1][2]
- libjl1: **GPL-3.0-or-later**, the same licence family as the other
  public JL1 implementations, with DX Jungle attribution in NOTICE.

GPL-3.0-or-later code can be combined into a GPLv3 work (the "or
later" option permits distribution under GPLv3 terms for the combined
work). There is no licence obstacle to libjl1 code living in a WSJT-X
build, statically or dynamically linked, provided notices are
preserved and the combined work is distributed under GPLv3. The
reverse direction (WSJT-X code into libjl1) would need the same care
in the other direction and is not proposed here. This paragraph is a
compatibility summary, not legal advice.

## Proposed integration architecture

### Option A — streaming decoder thread in the GUI process (recommended PoC)

```text
sound card 48 kHz ─► WSJT-X audio capture ─► decimate ×4 ─► 12 kHz stream
                                                              │
                                    ┌─────────────────────────▼─────────┐
                                    │ ring buffer (12 kHz float)        │
                                    │ JL1 decoder thread: jl1_ctx       │
                                    │ jl1_process_audio() → events      │
                                    └─────────────────────────┬─────────┘
                                          Qt queued signal  ▼
                                    JL1 panel: heard list / chat / log

TX: compose → jl1_encode() (12 kHz) → interpolate ×4 → 48 kHz playback,
    PTT/CAT via existing Hamlib path, listen-before-talk in GUI policy
```

- Link libjl1 (static) into the WSJT-X build via its top-level CMake;
  call the C API directly from a small C++ shim class
  (`Jl1Decoder : QObject` with a worker thread). No Fortran involved:
  the C++ GUI already calls C/Fortran symbols, and a plain C library is
  the easiest foreign code it could meet.
- Tap the existing 12 kHz receive stream (post-decimation) so JL1 and
  the period modes share one audio path; JL1 decoding runs only when
  the JL1 panel/mode is enabled, so period-mode operation is
  unaffected.
- Present JL1 as its own panel/mode view (chat + heard stations),
  not as lines in the period decode list, because its messages are
  conversational text, not slot decodes. Reuse waterfall, rig control,
  logging and UDP reporting where they fit.
- TX policy (PTT timing, listen-before-talk, ACK/beacon/relay
  automation as explicit operator opt-ins) lives in the GUI layer,
  exactly as libjl1's host boundary intends.

Pros: smallest change, no shared-memory surgery, no Fortran, JL1
latency is streaming-native. Cons: decoding shares the GUI process
(a libjl1 crash would take the GUI with it — mitigated by libjl1's
no-crash-on-garbage design goal and tests), and it diverges from
WSJT-X's subprocess-decoder pattern.

### Option B — JL1 inside the `jt9` decoder subprocess

Add a JL1 case to the decoder subprocess: the GUI streams 12 kHz audio
to `jt9` continuously (not per period), a thread there runs
`jl1_process_audio()`, and decoded events return over the existing
shared-memory/pipe channel extended with a JL1 event queue.

Pros: matches WSJT-X's process isolation. Cons: the shared-memory
protocol is period-shaped; continuous streaming plus an asynchronous
event queue is a substantial extension of it, in Fortran-adjacent code,
for isolation that Option A mostly gets from threading. Only worth it
if upstream strongly prefers all decoding in `jt9`.

### Option C — Fortran shim via `iso_c_binding`

If JL1 ever needed to be callable *from* the Fortran dispatcher (e.g.
as a `multimode_decoder` case), a thin Fortran module using
`iso_c_binding` can declare the libjl1 C functions with C-compatible
types — the same technique third parties have used in reverse to call
WSJT-X Fortran decoders from C. [4] This is technically straightforward
but architecturally the period-dispatcher mismatch above makes it the
least natural home for a streaming mode. Documented here for
completeness; not recommended as the primary route.

### What stays out of scope

- No change to JL1's wire protocol for WSJT-X's convenience. JL1 is
  asynchronous and stays that way; interoperability with Studio,
  Android and the handheld is the contract.
- No structured-message packing of JL1 text into 77 bits, no UTC
  slotting, no auto-sequenced QSO script. A JL1 panel is a chat/heard
  view.
- No contact with external developers and no external pull requests
  as part of this research. A local proof-of-concept (Option A against
  a locally built WSJT-X) is the furthest this document proposes
  going without that conversation.

## Local proof-of-concept plan (if pursued)

1. Build WSJT-X from the public repository with its CMake system;
   confirm the 12 kHz internal stream tap point in current source.
   *Unverified until read in-tree.*
2. Add libjl1 as a CMake subdirectory/static library; write the C++
   shim + decoder thread; feed it recorded JL1 WAV audio first
   (no radio), verify decoded events in a minimal panel.
3. Wire live audio tap and TX path (encode → ×4 → playback → PTT via
   Hamlib) against a dummy load / second receiver.
4. Cross-check on air or cabled against JL1 Chat / Monkey Talkie /
   Studio at all three speeds; log results per
   [TESTING.md](TESTING.md) honesty rules.
5. Only then consider approaching the WSJT-X team — with a working
   demo, this document, and respect for their roadmap.

**Proof-of-concept status (v0.1.0-alpha): research only.** No WSJT-X
proof-of-concept has been built yet, and no contact has been made with
the WSJT-X team or any other external developers, and no external
pull requests have been submitted. The plan above is the proposed
next step, to be done locally first.

## Sources

1. WSJT-X development page — Qt/C++ UI, Fortran DSP, CMake, GPLv3,
   public repository: <https://wsjtx.github.io/wsjtx/devel.html>
2. WSJT-X User Guide (3.0.0) — modes, timed sequences, 48 kHz audio,
   Hamlib, GPLv3: <https://wsjt.sourceforge.io/wsjtx-doc/wsjtx-main-3.0.0.html>
3. WSJTX/wsjtx public source repository (layout incl. `lib/`,
   `Audio/`, `Decoder/`, `Transceiver/`):
   <https://github.com/WSJTX/wsjtx>
4. "Calling WSJT-X encoding and decoding functions from C" — Fortran
   symbol conventions, `genft8` TX path at 48 kHz, `jt9` subprocess +
   shared memory, `lib/jt9.f90`, `multimode_decoder` in
   `lib/decoder.f90`, `iso_c_binding` shims:
   <https://www.hydrogen18.com/blog/calling-wsjtx-encoding-decoding-from-c.html>
5. `commons.h` in a WSJT-X source mirror — `RX_SAMPLE_RATE 12000`,
   `decoder_params`/`dec_data` shared with `lib/jt9com.f90`:
   <https://git.hibbian.org/hibbian/wsjtx/tree/commons.h>
   (mirror; verify against upstream before coding)
6. FT8 signal description — 12,000 samples/s, 15 s period, 79 symbols,
   12.64 s transmission, 50 Hz bandwidth:
   <https://en.wikipedia.org/wiki/WSJT_(amateur_radio_software)>
7. Staged FT8 decoding within the period (11.8/13.5/14.4 s) as
   described by a third-party integration driving WSJT-X's `jt9`:
   <https://github.com/aethersdr/AetherSDR/issues/8044>
   (third-party description; verify against upstream)

Research date: December 2026. WSJT-X is actively developed; re-verify
structural claims against the then-current source before acting on
this document.
