# Testing libjl1

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

A modem library lives or dies by interoperability: a frame libjl1
encodes must decode in JungleLink Studio, in JL1 Chat on Android, and
in the Monkey Talkie 950 Pro firmware — and vice versa. This document
describes how that is tested, what each kind of test proves, and —
just as important — what it does not prove.

## Principles

1. **The specification is the contract.** JL1 wire version 1 as
   published in
   [JungleLink-JL1 PROTOCOL.md](https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1/blob/main/PROTOCOL.md)
   defines correct behaviour. libjl1 introduces no protocol changes.
2. **Simulation is not hardware.** Loopback, noise and offset results
   from generated audio are simulations. They are labelled as such
   everywhere, and never presented as on-air range or weak-signal
   guarantees. Hardware and on-air results state the equipment and
   conditions, or they are not claimed.
3. **No invented numbers.** Every figure in this repository is either
   arithmetic from specification parameters (shown as such in
   [PERFORMANCE.md](PERFORMANCE.md)) or a recorded measurement with its
   method. Anything not yet measured is stated as such, in words.
4. **Fictitious callsigns in tests and examples** (`PD1ABC`, `PD1XYZ`,
   …). Real station identities never appear in test data.

## Running the test suite

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The suite covers, at minimum:

- **Modem loopback** at all three speeds (Robust/Normal/Fast):
  encode → decode in memory, exact text recovery.
- **Frame round-trip and CRC:** valid frames accepted; corrupted
  header CRC-16 and frame CRC-32 rejected; malformed lengths,
  identities and fragment ranges rejected without crashing.
- **Identity validation:** canonical `CALL[-SSID]` accepted; `-0`,
  leading zeros, SSID > 15, lowercase wire identities and other
  non-canonical forms rejected as station identities.
- **Fragmentation and ACK:** multi-fragment reassembly (999-byte
  message, 6 fragments), ACK frame encode/decode with bitmap and
  SNR/speed advice. (Retry/ARQ policy and auto-ACK decisions are host
  policy, not library behaviour, and are not tested here.)
- **Text convention:** identity/grid composition and parsing,
  including missing-grid messages staying valid.
- **ENC:** the shared specification key-derivation vector
  (`jungle-test-key`, test-only) reproduced exactly; encryption
  on/off, wrong-key and no-key behaviour, over-long encrypted text
  refused whole.
- **Relay:** extension-trailer encode/decode of all fields, unknown
  TLVs preserved verbatim for forwarding, originator identity exposed
  to the host.
- **Robustness:** silence and noise produce no false decodes;
  corrupted frames are rejected by CRC.
- **Continuous streaming** (`tests/test_streaming.c`): arbitrary block
  sizes (1…12000 and pseudo-random) with identical callbacks, unknown
  frame start at several offsets in silence and AWGN, back-to-back
  mixed-speed frames with zero extra gap, 60 s noise + 60 s silence
  with zero false callbacks, a 3-minute stream (9/9 frames), bounded
  RX buffer, reset mid-frame, two interleaved contexts.

For v0.1.0-alpha `ctest` runs two test programs: `libjl1_unit`
(49 checks) and `libjl1_streaming` (59 checks), both green on Linux
x86_64 at release time; CI runs the same suite on Windows x64 and
ARM64.

## Test vectors and reproducible audio files

The repository ships reproducible test files so any implementation —
including yours — can check itself against libjl1 without a radio:

- Studio-JS-generated WAVs (`js-*.wav`) and libjl1-generated WAVs
  (`c-*.wav`) covering all three speed profiles, directed and
  broadcast CHAT, HELLO/beacon, ACK and PING, each with its expected
  decode in the manifest.
- The ENC shared key-derivation test vector from the specification,
  as a unit test.

| File | Generator | Expected decode | SHA-256 |
| --- | --- | --- | --- |
| `js-robust-directed.wav` | Studio JS | CHAT PD1ABC → PD1XYZ, JO22NC, "Hello Jungle", robust | `4377ac4c74ef258a2823c69eaf3e648978aafce8564a08d93e0978a048c98fac` |
| `js-normal-broadcast.wav` | Studio JS | CHAT PD1ABC → *, JO22NC, "CQ all stations", normal | `8d7ce660e3f448a66049a1dd797b5aa387d5b5afc3ab29c703d2d0e25befcfb0` |
| `js-fast-directed.wav` | Studio JS | CHAT PD1ABC → PD1XYZ, JO22NC, "Fast hello", fast | `d7926e0e90bc1191eb429bd2b26400293c58a5245069970485e6feaf5c29eaa2` |
| `js-normal-beacon.wav` | Studio JS | HELLO/beacon PD1ABC → *, JO22NC, normal | `a2b94fe94ca7033ed08318f6281ebd372ee7a701b0146bf04122fd839f104987` |
| `js-normal-ack.wav` | Studio JS | ACK PD1XYZ → PD1ABC, normal | `7ba19679ae4dfbfc1fe267adc4f7b5ca78e9e741d3497265437671d5a2083e7d` |
| `js-normal-ping.wav` | Studio JS | PING PD1ABC → PD1XYZ, normal | `6f7d89f510acd1bdb347ae0d0324c063c8a73a1ca617eea2df4d2699dda389c4` |
| `c-robust-directed.wav` | libjl1 `jl1-encode` | CHAT PD1ABC → PD1XYZ, JO22NC, "Hello Jungle", robust | `2b95b802b389fc01c60d536baf0e86abfb9d132c26263f9c0f9fd2cd221a6855` |
| `c-normal-broadcast.wav` | libjl1 `jl1-encode` | CHAT PD1ABC → *, JO22NC, "CQ all stations", normal | `3fc07e5c482c5a4a207ac61a5eab011f0fa4b80f32ea29c9b16630d14315716c` |
| `c-fast-directed.wav` | libjl1 `jl1-encode` | CHAT PD1ABC → PD1XYZ, JO22NC, "Fast hello", fast | `bb9ff79ff815d00110299b377ac5bd970d6f2c65cc6a68de41e4d41c46138781` |
| `c-normal-beacon.wav` | libjl1 `jl1-encode` | HELLO/beacon PD1ABC → *, JO22NC, normal | `86782a29b2ca93eaee96087ee139750fc1e9c4523070d2af26a3eb2a9c943d30` |
| `c-normal-ping.wav` | libjl1 `jl1-encode` | PING PD1ABC → PD1XYZ, normal | `7961097b86cc91d49d8898c20ac4c05b691091636ff925cdd4a2c1ca4e64b1d9` |

All callsigns are fictitious. `tests/vectors/manifest.json` carries the
same expectations in machine-readable form. The WAV files themselves
ship in the release test-vectors archive (and in the source archive);
see `tests/vectors/README.md` for where to get them and how to
regenerate them with `tests/cross_validation/run.sh`. The `ctest`
suite does not depend on the WAV files.

To regenerate the vectors, run
`tests/cross_validation/run.sh <studio-js-dir> build` (needs Node and
the Studio JavaScript sources), or encode the `c-*.wav` files yourself
with the `jl1-encode` command lines in that script. If your decoder
reads our WAVs and our decoder reads yours, at all three speeds, you
are interoperable at the modem level. Frame-level agreement
additionally requires the identity, text-convention, ACK, relay and
ENC rules in the specification.

## Cross-validation against existing implementations

libjl1 is cross-checked against the three existing JL1
implementations. Each check states its scope honestly:

| Counterpart | Method | What it proves |
| --- | --- | --- |
| JungleLink Studio (web) | WAV exchange: libjl1-encoded audio decoded by Studio and vice versa; live audio where available | Modem + frame compatibility with the reference station implementation |
| JL1 Chat (Android) | WAV exchange and acoustic coupling (speaker/microphone) | Compatibility with the mobile client, including its audio path |
| Monkey Talkie 950 Pro firmware | WAV exchange and on-air / cabled RF tests with the handheld | Compatibility with the embedded implementation on real radio hardware |

**v0.1.0-alpha results (29 December 2026, WAV/PCM exchange — no
radio involved):**

| Counterpart | Direction | Scope | Result |
| --- | --- | --- | --- |
| JungleLink Studio JS modem/protocol (Node) | Studio → libjl1 | 6 vectors: robust/normal/fast directed+broadcast CHAT, beacon, ACK, PING | All decoded by `jl1-decode` with correct from/to/grid/text |
| JungleLink Studio JS modem/protocol (Node) | libjl1 → Studio | 5 vectors: CHAT (3 speeds), HELLO/beacon, PING | All decoded by Studio `jlDemodulate` + `decodeFrame` with correct fields; sample counts and SNR estimates matched the Studio-generated equivalents |
| Monkey Talkie firmware PCM fixtures | Firmware fixtures → libjl1 | 3 profiles (robust/normal/fast) | All decoded (broadcast, SNR 23.4 / 20.1 / 19.3 dB). The fixtures themselves are not redistributed here |
| JL1 Chat (Android) | — | No direct WAV/acoustic exchange yet | **Not yet done** — compatibility rests on the shared Studio waveform/protocol and the ENC key vector, which matches the app/firmware test vector exactly |

Acoustic and RF cross-checks are planned; until they are logged here
they are not claimed.

WAV exchange proves waveform and framing agreement; it does not prove
RF performance. Acoustic tests add real speakers, microphones and room
acoustics. Cabled RF tests (attenuators, dummy loads) add real radios
without propagation variables. On-air tests add propagation and are
the least reproducible — they are reported as field observations with
conditions, not as specifications.

## Impairment methodology (simulation)

Decoder robustness is characterised in simulation with generated
audio, so results are reproducible:

- **Noise:** additive white Gaussian noise at calibrated SNR. SNR is
  defined in a stated reference bandwidth (see
  [PERFORMANCE.md](PERFORMANCE.md) for the convention) and swept until
  decode probability falls from ~100% to ~0%, per mode, over enough
  trials per point for the stated confidence.
- **Frequency offset:** constant carrier offset swept across and beyond
  the expected SSB tuning error, verifying synchronisation/CFO
  correction range and measuring where it breaks.
- **Weak signals:** the low-SNR end of the noise sweep, reported as
  decode probability vs. SNR — not as a single "threshold" number
  without a probability attached.
- **Damaged frames:** truncated audio, burst interference, dropped
  symbols and bit corruption; the required behaviour is clean
  rejection (CRC) or correct FEC recovery, never garbled text
  presented as valid, never a crash.
- **Timing offset:** frames starting at arbitrary sample offsets in
  the stream, including back-to-back frames and frames preceded by
  voice-like audio, verifying asynchronous acquisition.

**v0.1.0-alpha impairment results (simulation, deterministic seeds;
full method and raw CSVs in `tests/results/measurements.md`):**
93-byte directed CHAT frame, AWGN added over the whole packet buffer,
SNR = 10·log10(mean square of the modulated packet including silence
guards / noise variance), 20 trials per point, exact text recovery
required. Waterfall: Robust 19/20 at 2 dB and 20/20 from 4 dB;
Normal 20/20 at 2 dB (19/20 at 4 dB); Fast 15/20 at 6 dB and 20/20
from 8 dB; all speeds 20/20 at ≥10 dB. Frequency offset (clean
packet, FFT-Hilbert shift): all three speeds decode from −90 Hz to
+90 Hz and fail at ±100 Hz, matching the ±93.75 Hz estimator design
bound. Damage (Normal): truncation to 90/75/50/25% rejected cleanly;
a zeroed burst up to 80 ms still decodes, 160 ms is rejected; hard
clipping to 10% of peak still decodes.

Simulation limits, stated plainly: AWGN is not HF multipath, FM
limiting/deviation behaviour, SSB filter shape, AGC pumping, or a
cheap sound card. Simulated thresholds rank the three modes and catch
regressions; they do not promise on-air range.

## Hardware and on-air testing

Hardware results are reported separately from simulation, with:

- equipment (radio, interface, antenna or cable/attenuator setup),
- band, mode (FM/SSB), JL1 speed profile,
- software versions on both ends (libjl1 and counterpart),
- conditions and outcome, including failures.

At v0.1.0-alpha release time (29 December 2026) no hardware or
on-air test of libjl1 itself had been performed yet. That changed
the next day:

- **30 December 2026 — first on-air decode.** Equipment: Jungle
  RTL-SDR WebSDR at dxjungle.nl running a receive-only libjl1
  decoder compiled to WebAssembly, built from the public library.
  Band/mode: 434.750 MHz FM, JL1 Normal profile. Counterpart: a
  handheld broadcasting JL1 chat. Outcome: live decode, reported
  SNR 14.0 dB. Single-station reception; no range claim.

The existing implementations' hardware history (Studio, JL1 Chat,
Monkey Talkie firmware on real radios) remains theirs and is not
relabelled as libjl1's. Further libjl1 hardware log entries will
appear here with equipment and conditions.

## Regression discipline

- Every bug fix that touches the modem or protocol adds a test that
  fails before the fix and passes after.
- Test vectors, once published in a release, are not silently
  regenerated; if a vector was wrong, the changelog says so.
- CI runs the suite on Linux x86_64, Windows x64 and ARM64, static and
  shared. A platform-specific failure is a bug, not a footnote.
- Before a release, the cross-validation table above is refreshed or
  explicitly carried forward with its original dates.
