#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Cross-validation between libjl1 (C) and the existing JungleLink
# Studio JavaScript implementation, both directions.
# Usage: run.sh <studio-js-dir> [build-dir]
# Example: tests/cross_validation/run.sh /path/to/site/js build
set -eu
STUDIO_JS="${1:?usage: run.sh <studio-js-dir> [build-dir]}"
BUILD="${2:-build}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

echo "== JS -> C: generate reference vectors with Studio JS =="
node tests/cross_validation/generate_js_vectors.mjs "$STUDIO_JS" tests/vectors
for wav in tests/vectors/js-*.wav; do
  echo "-- jl1-decode $wav"
  "$BUILD/jl1-decode" "$wav"
done

echo "== C -> JS: encode with jl1-encode, decode with Studio JS =="
mkdir -p tests/vectors
"$BUILD/jl1-encode" --from PD1ABC --to PD1XYZ --grid JO22NC \
  --mode robust --msg-id 4660 --text "Hello Jungle" \
  --output tests/vectors/c-robust-directed.wav
"$BUILD/jl1-encode" --from PD1ABC --broadcast --grid JO22NC \
  --mode normal --msg-id 4661 --text "CQ all stations" \
  --output tests/vectors/c-normal-broadcast.wav
"$BUILD/jl1-encode" --from PD1ABC --to PD1XYZ --grid JO22NC \
  --mode fast --msg-id 4662 --text "Fast hello" \
  --output tests/vectors/c-fast-directed.wav
"$BUILD/jl1-encode" --from PD1ABC --grid JO22NC --type beacon \
  --mode normal --output tests/vectors/c-normal-beacon.wav
"$BUILD/jl1-encode" --from PD1ABC --to PD1XYZ --type ping \
  --mode normal --output tests/vectors/c-normal-ping.wav
node tests/cross_validation/decode_with_js.mjs "$STUDIO_JS" \
  tests/vectors/c-robust-directed.wav \
  tests/vectors/c-normal-broadcast.wav \
  tests/vectors/c-fast-directed.wav \
  tests/vectors/c-normal-beacon.wav \
  tests/vectors/c-normal-ping.wav
echo "cross-validation OK"
