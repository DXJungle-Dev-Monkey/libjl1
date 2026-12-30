# libjl1 performance

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

This document separates three kinds of numbers, and never mixes them:

1. **Arithmetic** — derived below from the JL1 specification
   parameters. Exact, reproducible, no measurement involved.
2. **Simulation** — measured on generated audio (AWGN, frequency
   offset). Reproducible, but not RF performance.
3. **Hardware / on-air** — measured with real radios, with equipment
   and conditions stated.

Anything not yet measured is stated as not yet measured, in words —
never an estimate dressed up as a result.

## Waveform parameters (specification)

| Parameter | Value |
| --- | --- |
| Sample rate | 12,000 samples/s, mono |
| FFT size / cyclic prefix | 256 / 64 samples |
| Symbol duration | 320 samples = 26.667 ms (37.5 symbols/s) |
| Carrier spacing | 12000 / 256 = 46.875 Hz |
| Active bins | 11–53 → 515.625–2484.375 Hz (carrier centres) |
| Carriers | 43 total: 8 pilots, 35 data |
| FEC | Rate 1/2, constraint length 7 (133/171 octal), 6 zero tail bits, soft Viterbi |
| Packet | 1–512 bytes including the complete JL1 frame |
| Preamble + header | 2 preamble symbols + 3 robust BPSK header symbols |

### Occupied bandwidth (arithmetic)

Carrier centres span 2484.375 − 515.625 = **1968.75 Hz**. Adding half a
carrier spacing (23.4375 Hz) on each side for the outer carriers'
nominal extent gives ≈ **2016 Hz** — the "~2 kHz audio bandwidth" JL1
is designed for, fitting an SSB passband or an FM channel's audio path.
This is the nominal design bandwidth; the measured occupied bandwidth
(e.g. 99% power) of the shaped transmitted signal is a measurement:

**Not yet measured:** no 99%-power occupied-bandwidth measurement of
the shaped signal has been made for v0.1.0-alpha; the ≈2016 Hz figure
above is arithmetic from the carrier plan.

## Data rates (arithmetic)

Coded bits per symbol are set by the 35 data carriers and the
modulation. With rate-1/2 FEC, information bits per symbol are half the
coded bits. At 37.5 symbols/s:

| Mode | Modulation | Coded bits/sym | Info bits/sym | Gross info rate |
| --- | --- | ---: | ---: | ---: |
| Robust | BPSK (1 bit/carrier) | 35 | 17.5 | 17.5 × 37.5 = **656.25 bit/s** |
| Normal | QPSK (2 bits/carrier) | 70 | 35 | 35 × 37.5 = **1312.5 bit/s** |
| Fast | 16-QAM (4 bits/carrier) | 140 | 70 | 70 × 37.5 = **2625 bit/s** |

"Gross" means before the fixed per-packet overhead: 5 preamble/header
symbols (133.3 ms), 6 FEC tail bits, interleaver padding to whole
symbols, quiet guards/shaped edges, and the JL1 frame overhead inside
the packet (18 + source + destination bytes around the payload). Net
throughput therefore depends on packet size — longer packets amortise
the overhead better.

### Airtime per packet (arithmetic, lower bound)

Payload symbols for a packet of *N* bytes:

```text
coded_bits      = (8·N + 6) × 2              (rate-1/2 FEC + tail)
payload_symbols = ceil(coded_bits / coded_bits_per_symbol)
total_symbols   = payload_symbols + 5        (preamble + header)
airtime         = total_symbols × 320 / 12000  seconds
```

| Packet size | Robust | Normal | Fast |
| ---: | ---: | ---: | ---: |
| 32 bytes | 20 sym · 0.533 s | 13 sym · 0.347 s | 9 sym · 0.240 s |
| 64 bytes | 35 sym · 0.933 s | 20 sym · 0.533 s | 13 sym · 0.347 s |
| 128 bytes | 64 sym · 1.707 s | 35 sym · 0.933 s | 20 sym · 0.533 s |
| 180 bytes | 88 sym · 2.347 s | 47 sym · 1.253 s | 26 sym · 0.693 s |
| 512 bytes (max) | 240 sym · 6.400 s | 123 sym · 3.280 s | 64 sym · 1.707 s |

These are lower bounds: they exclude quiet guards, shaped edges,
interleaver padding beyond whole-symbol rounding, host PTT delays and
any ACK/turnaround time. A short chat message (a few dozen bytes of
frame) is on air for roughly half a second in Robust and a quarter
second in Fast — conversational, not period-based. Effective
packet-byte throughput at 512 bytes approaches the gross rate
(≈640 / 1249 / 2400 bit/s for Robust/Normal/Fast by the same
arithmetic); at 32 bytes it is ≈480 / 738 / 1067 bit/s.

Worked example: `PD1ABC > PD1XYZ "Hello Jungle"` (fictitious calls)
with the identity/grid text convention produces a frame of roughly
45 bytes: ≈0.69 s Robust, ≈0.43 s Normal, ≈0.29 s Fast, by the formula
above, before guards.

### Spectral efficiency (arithmetic)

Gross information rate over nominal occupied bandwidth (≈2016 Hz):
Robust ≈0.33, Normal ≈0.65, Fast ≈1.30 bit/s/Hz. JL1 trades spectral
efficiency for a waveform that survives FM audio paths, SSB filters,
acoustic coupling and cheap sound cards, with three speeds to match
conditions. It is a messaging mode, not a weak-signal mode in the
FT8 sense (50 Hz, ~15 s periods, structured 77-bit messages); the
comparison that matters is against other ~2 kHz messaging modes and
against JL1's own three speeds.

## Decode performance vs. SNR (simulation)

Method (see [TESTING.md](TESTING.md#impairment-methodology-simulation)):
generated frames in additive white Gaussian noise, SNR swept per mode,
decode probability over a stated number of trials per point. The SNR
reference bandwidth must be stated with every table — JL1 SNR figures
in ACK/PONG payloads are modem estimates, and simulation SNR is only
comparable when the reference bandwidth matches.

**v0.1.0-alpha simulation results** (29 December 2026; method and raw
data in `tests/results/measurements.md` and `tests/results/*.csv`,
reproducible via `jl1-measure`): 93-byte directed CHAT frame
(63-byte payload), AWGN over the whole packet buffer, SNR =
10·log10(mean square of the modulated packet including silence
guards / noise variance), 20 trials per point, exact text recovery
required.

| SNR (dB) | Robust | Normal | Fast |
| ---: | ---: | ---: | ---: |
| −6 | 0/20 | 0/20 | 0/20 |
| −4 | 0/20 | 0/20 | 0/20 |
| −2 | 1/20 | 0/20 | 0/20 |
| 0 | 4/20 | 7/20 | 0/20 |
| 2 | 19/20 | 20/20 | 0/20 |
| 4 | 20/20 | 19/20 | 2/20 |
| 6 | 20/20 | 20/20 | 15/20 |
| 8 | 20/20 | 20/20 | 20/20 |
| ≥10 | 20/20 | 20/20 | 20/20 |

Robust and Normal sit close together here because synchronisation /
header acquisition, not payload modulation, dominates near threshold
for this frame size; do not read this as "Normal is as robust as
Robust" in general — fading, selective interference and longer frames
behave differently, and none of that was simulated.

**Frequency offset (simulation):** clean packet shifted with an FFT
Hilbert transform, −120…+120 Hz in 10 Hz steps. All three speeds
decode from **−90 Hz to +90 Hz** and fail at ±100 Hz and beyond,
matching the Schmidl–Cox/CFO estimator's ±93.75 Hz unambiguous range
(12000 / (2·64)).

**Damaged frames (Normal, simulation):** truncation to 90/75/50/25%
of the packet is rejected cleanly (no partial or garbled message);
a zeroed burst in the middle decodes at 10–80 ms and is rejected at
160 ms; hard clipping at 50%, 30% and 10% of peak amplitude decodes
in all three cases. Pure silence and 2 s of white noise produce no
false decode (unit test), and the streaming suite adds 60 s of noise
plus 60 s of silence with zero false callbacks.

Simulated thresholds rank Robust/Normal/Fast and catch regressions.
They do not promise on-air range: HF multipath, FM deviation/limiting,
SSB filter shape, AGC behaviour and sound-card quality all move real
results, in both directions.

## CPU and memory (measurement)

**v0.1.0-alpha measurements** (Linux x86_64, AMD EPYC 9D25, Release
build, 29 December 2026; mean of 50 iterations of the 93-byte frame
above, decode including context creation/configuration):

| Speed | Samples | Airtime | Encode | Decode |
| --- | ---: | ---: | ---: | ---: |
| Robust | 16080 | 1.340 s | 0.215 ms | 1.187 ms |
| Normal | 9360 | 0.780 s | 0.135 ms | 1.091 ms |
| Fast | 5840 | 0.487 s | 0.079 ms | 0.961 ms |

Decode time is dominated by the synchronisation scan and template
correlation over the buffer, so it grows with buffer length, not just
packet length. Memory: about **70 KB per context** (RSS delta over
200 contexts; message queue + fragment reassembly state), plus the
streaming RX buffer, hard-capped at
`JL1_RX_BUFFER_MAX_SAMPLES` = 96000 samples = 384 KB as float.
`sizeof(jl1_message)` is 8920 bytes.

**Not yet measured:** Windows x64, Raspberry Pi / ARM64 hardware and
embedded targets. CI builds and tests those platforms, but no CPU or
memory figure for them is claimed. Embedded targets should measure
on their own hardware at their lowest clock, including PBKDF2
derivation time if ENC is used.

## Hardware / on-air results

**First on-air reception: 30 December 2026.** A receive-only
libjl1 WASM decoder in the Jungle RTL-SDR WebSDR (dxjungle.nl)
decoded a live JL1 FM transmission on 434.750 MHz, Normal profile,
at a reported 14.0 dB SNR. That is a reception log entry, not a
performance measurement: no range, threshold or CPU figure is
claimed from it. At v0.1.0-alpha release time (29 December 2026)
no hardware or on-air measurement of this library existed; JL1 the
protocol was already hardware-tested through Studio, JL1 Chat and
the Monkey Talkie firmware. libjl1's own measured hardware numbers
will appear here when they have actually been measured, with their
conditions.
