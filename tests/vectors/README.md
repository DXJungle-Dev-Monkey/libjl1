# libjl1 test vectors

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

> **Powered by JungleLink JL1 — DX Jungle**
> **https://dxjungle.nl**

Reproducible WAV test vectors (12 kHz, mono, PCM16) for checking any
JL1 implementation against libjl1 and JungleLink Studio, at all three
speed profiles. All callsigns are fictitious (`PD1ABC`, `PD1XYZ`).

## Where the WAV files are

The WAV files ship with the release, not in the git tree:

- **`jl1-test-vectors-v0.1.0-alpha.zip`** in the GitHub release assets
  (WAVs + `manifest.json`), and
- the **source archive** (`libjl1-v0.1.0-alpha-source.tar.gz`), which
  contains this directory complete.

`manifest.json` in this directory lists every vector with its expected
decode (type, from, to, grid, text, speed). SHA-256 hashes of the
v0.1.0-alpha WAVs are tabulated in
[docs/TESTING.md](../../docs/TESTING.md#test-vectors-and-reproducible-audio-files).
The `ctest` suite does not depend on these files.

## The vectors

| File | Generator | Expected decode |
| --- | --- | --- |
| `js-robust-directed.wav` | Studio JS | CHAT PD1ABC → PD1XYZ, JO22NC, "Hello Jungle", robust |
| `js-normal-broadcast.wav` | Studio JS | CHAT PD1ABC → *, JO22NC, "CQ all stations", normal |
| `js-fast-directed.wav` | Studio JS | CHAT PD1ABC → PD1XYZ, JO22NC, "Fast hello", fast |
| `js-normal-beacon.wav` | Studio JS | HELLO/beacon PD1ABC → *, JO22NC, normal |
| `js-normal-ack.wav` | Studio JS | ACK PD1XYZ → PD1ABC, normal |
| `js-normal-ping.wav` | Studio JS | PING PD1ABC → PD1XYZ, normal |
| `c-robust-directed.wav` | libjl1 `jl1-encode` | CHAT PD1ABC → PD1XYZ, JO22NC, "Hello Jungle", robust |
| `c-normal-broadcast.wav` | libjl1 `jl1-encode` | CHAT PD1ABC → *, JO22NC, "CQ all stations", normal |
| `c-fast-directed.wav` | libjl1 `jl1-encode` | CHAT PD1ABC → PD1XYZ, JO22NC, "Fast hello", fast |
| `c-normal-beacon.wav` | libjl1 `jl1-encode` | HELLO/beacon PD1ABC → *, JO22NC, normal |
| `c-normal-ping.wav` | libjl1 `jl1-encode` | PING PD1ABC → PD1XYZ, normal |

Decode any of them with:

```sh
./build/jl1-decode tests/vectors/js-robust-directed.wav
```

## Regenerating

The `c-*.wav` files are produced by `jl1-encode` command lines in
`tests/cross_validation/run.sh`. The `js-*.wav` files are produced by
the JungleLink Studio JavaScript modem/protocol under Node. Running

```sh
tests/cross_validation/run.sh <studio-js-dir> build
```

regenerates both sets and cross-checks them in both directions
(Studio audio decoded by libjl1, libjl1 audio decoded by Studio).
That script needs Node and the Studio JavaScript sources; the vectors
in the release archive exist so you do not need either to check your
own decoder.

Published vectors are not silently regenerated: if a vector ever
turns out to be wrong, the changelog says so.
