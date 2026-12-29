# libjl1 measurements (simulation)

All numbers below were produced by actually running
`build/jl1-measure tests/results` (source: `tests/measure.c`) on
2026-12-29, Linux x86_64 (AMD EPYC 9D25), Release build. These are
**simulations** (synthetic AWGN, synthetic frequency shift, synthetic
damage applied to a clean modulated packet in memory). They are not
on-air or hardware measurements; no radio was involved.

Raw data: `snr.csv`, `freq_offset.csv`, `damage.csv`,
`performance.csv`, `memory.txt` in this directory. Re-running the
measurement program reproduces the robustness tables exactly
(deterministic seeds); timings vary with machine load.

## Methodology

- Test message: directed CHAT `PD1ABC -> PD1XYZ`, grid `JO22NC`,
  text "Hello Jungle, this is a libjl1 measurement frame."
  (63-byte payload, 93-byte frame), encoded once per speed.
- SNR: additive white Gaussian noise over the whole packet buffer.
  SNR dB = 10*log10(mean square of the modulated packet, silence
  guards included / noise variance). 20 trials per point, fixed seeds
  per (speed, SNR, trial). A trial counts as decoded only when the
  exact text is recovered.
- Frequency offset: clean packet shifted with an FFT Hilbert
  transform, -120..+120 Hz in 10 Hz steps, one trial per point.
- Damage: Normal speed; truncation, zeroed burst in the middle of the
  packet, hard clipping at a fraction of the 0.85 peak.
- Performance: mean wall time over 50 encode / 50 decode iterations of
  the same frame (decode includes context creation/configuration).

## Decode success vs SNR (AWGN simulation)

| SNR (dB) | Robust | Normal | Fast |
|---:|---:|---:|---:|
| -6 | 0/20 | 0/20 | 0/20 |
| -4 | 0/20 | 0/20 | 0/20 |
| -2 | 1/20 | 0/20 | 0/20 |
| 0 | 4/20 | 7/20 | 0/20 |
| 2 | 19/20 | 20/20 | 0/20 |
| 4 | 20/20 | 19/20 | 2/20 |
| 6 | 20/20 | 20/20 | 15/20 |
| 8 | 20/20 | 20/20 | 20/20 |
| >=10 | 20/20 | 20/20 | 20/20 |

Reading: under this SNR definition the waterfall sits around
0..2 dB for Robust/Normal and 4..8 dB for Fast. Robust and Normal are
close because synchronization/header acquisition, not the payload
modulation, dominates near threshold for this frame size; do not read
this as "Normal is as robust as Robust" in general (fading, selective
interference and longer frames behave differently, and none of that
was simulated here).

## Frequency offset tolerance (clean simulation)

All three speeds decode from **-90 Hz to +90 Hz** in 10 Hz steps and
fail at +/-100 Hz and beyond. This matches the design: the
Schmidl-Cox/CFO estimator is unambiguous within +/-93.75 Hz
(12000 / (2*64)).

## Damaged frames (Normal, simulation)

- Truncated to 90/75/50/25% of the packet: **rejected** (no partial
  or corrupted message is delivered; header CRC16 and frame CRC32
  guard the payload).
- Zeroed burst in the middle: decoded at 10, 20, 40 and 80 ms;
  rejected at 160 ms.
- Hard clipping at 50%, 30% and 10% of peak amplitude: decoded in
  all three cases.
- Pure silence and 2 s of white noise: no false decode (unit test).

## Performance (this machine, Release)

| Speed | Samples | Airtime | Encode | Decode |
|---|---:|---:|---:|---:|
| Robust | 16080 | 1.340 s | 0.215 ms | 1.187 ms |
| Normal | 9360 | 0.780 s | 0.135 ms | 1.091 ms |
| Fast | 5840 | 0.487 s | 0.079 ms | 0.961 ms |

Decode time is dominated by the synchronization scan and template
correlation over the buffer; it grows with buffer length, not just
packet length. Memory: about **70 KB per context** measured by RSS
delta over 200 contexts (message queue + fragment reassembly state;
the streaming RX buffer is additionally hard-capped at
JL1_RX_BUFFER_MAX_SAMPLES = 96000 samples = 384 KB as float, however
long the stream runs). `sizeof(jl1_message)` is
8920 bytes (it carries full 4096-byte text + raw text buffers).

## Bandwidth and net data rate (from modem parameters)

- Sample rate 12000 Hz, FFT 256 -> carrier spacing 12000/256 =
  46.875 Hz. Carriers are bins 11..53 (515.6..2484.4 Hz), so the
  occupied bandwidth is about 43 * 46.875 = **2016 Hz**
  (roughly 492..2508 Hz including half-spacing edges), inside a
  standard ~2.4 kHz SSB filter and usable on FM as audio.
- Symbol duration (256+64)/12000 = 26.67 ms -> 37.5 symbols/s.
- 35 data carriers; rate-1/2 FEC. Net information rate for a large
  packet, ignoring preamble/header:
  - Robust (BPSK): 35*1*37.5/2 = **656 bit/s**
  - Normal (QPSK): 35*2*37.5/2 = **1312 bit/s**
  - Fast (16-QAM): 35*4*37.5/2 = **2625 bit/s**
- Short frames carry proportionally more overhead (2 preamble symbols
  + 3 header symbols + 60 ms guards); e.g. the 93-byte frame above
  takes 1.34/0.78/0.49 s on air.
