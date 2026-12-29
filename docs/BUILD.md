# Building libjl1

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

libjl1 is a C11 library built with CMake. The core has **no required
third-party dependencies** — no FFT library, no audio library, no
networking stack — which keeps it buildable everywhere from a Windows
desktop to a Raspberry Pi to an embedded toolchain, and keeps the
15-minute quickstart honest.

## Requirements

- CMake 3.16 or newer
- A C11 compiler: GCC, Clang, or MSVC (Visual Studio 2019 or newer)
- Optional, for the examples only: nothing beyond the C standard
  library (WAV I/O is implemented in the examples themselves)
- Optional, for `jl1-monitor` live audio: a host audio backend of your
  choice — the library itself never opens an audio device; see
  [INTEGRATION.md](INTEGRATION.md)

## Quick build (Linux / macOS)

```sh
git clone https://github.com/DXJungle-Dev-Monkey/libjl1.git
cd libjl1
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

This produces both libraries (static `libjl1.a` and shared
`libjl1.so` by default), the example programs `jl1-encode`,
`jl1-decode`, `jl1-monitor`, `jl1-integration-example` and
`jl1-streaming-example` in `build/`, and the test suite. Verify the build end-to-end:

```sh
./build/jl1-encode --from PD1ABC --to PD1XYZ \
  --mode robust --text "Hello Jungle" --output test.wav
./build/jl1-decode test.wav
```

(`PD1ABC`/`PD1XYZ` are fictitious example callsigns.)

## Build options

| Option | Default | Meaning |
| --- | --- | --- |
| `JL1_BUILD_STATIC` | `ON` | Build the static library |
| `JL1_BUILD_SHARED` | `ON` | Build the shared library (`.so`/`.dll`/`.dylib`) |
| `JL1_BUILD_EXAMPLES` | `ON` | Build `jl1-encode`, `jl1-decode`, `jl1-monitor`, `jl1-integration-example`, `jl1-streaming-example` |
| `JL1_BUILD_TESTS` | `ON` | Build the test suite for `ctest` (plus the `jl1-measure` measurement tool) |
| `CMAKE_BUILD_TYPE` | — | Use `Release` for deployment, `Debug` for development |

Static and shared libraries are built side by side by default; turn
either off if you only want one:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DJL1_BUILD_SHARED=OFF
```

For embedding in another CMake project, vendor it with
`add_subdirectory` / `FetchContent` and link the `jl1` target, or
install libjl1 (below) and use the installed `libjl1.pc` pkg-config
file. (There is no CMake package-config file yet.) Vendoring is convenient for
embedded and single-binary hosts; remember the GPL-3.0-or-later licence
obligations either way (see [../NOTICE](../NOTICE)).

## Installing

```sh
cmake --install build --prefix /usr/local
```

This installs the header under `include/libjl1/jl1.h`, the libraries
under `lib/`, the `jl1-encode`/`jl1-decode`/`jl1-monitor` tools under
`bin/` (when examples are built), and `libjl1.pc` under
`lib/pkgconfig/`.
Use `--prefix "$HOME/.local"` for a per-user install without root.

## Windows x64

With Visual Studio installed, from a developer prompt or any shell with
CMake on the path:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Notes:

- The shared build produces `jl1.dll` plus its import library; ship the
  DLL next to your executable or install it on the `PATH`.
- The C API uses no POSIX-only facilities, so MSVC, MinGW-w64 and
  Clang-on-Windows all build the same sources. MinGW example:

  ```sh
  cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
  cmake --build build -j
  ```

- For v0.1.0-alpha the release provides a Linux x86_64 binary archive,
  a source archive and a test-vectors archive. Windows x64 and ARM64
  binaries are produced by CI (GitHub Actions artifacts) after the
  repository is pushed; building from source is always supported and
  is the reference path.

## ARM64 / Raspberry Pi

Native build on the Pi (64-bit Raspberry Pi OS or any ARM64 Linux) is
the same three commands as the quick build. Honest status for
v0.1.0-alpha: ARM64 is built and tested in CI on an ARM64 Linux runner,
but a native build on actual Raspberry Pi hardware has **not yet been
measured** — no Pi build time or CPU figure is claimed.

Cross-compiling from an x86_64 host with a toolchain file:

```cmake
# aarch64-linux-gnu.cmake
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
```

```sh
cmake -S . -B build-arm64 \
  -DCMAKE_TOOLCHAIN_FILE=aarch64-linux-gnu.cmake \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-arm64 -j
```

Because the core has no third-party dependencies, cross-compilation
needs no sysroot libraries beyond libc/libm. The same approach targets
other embedded Linux and bare-metal toolchains: point
`CMAKE_C_COMPILER` at your toolchain, disable examples/tests if the
target cannot run them, and link the static library.

For constrained embedded targets, note the protocol-level caution from
the handheld implementation: PBKDF2 key derivation for ENC must be run
sliced/backgrounded so a watchdog is fed — measure derivation time at
your lowest clock, not just full speed. See
[API.md](API.md#encryption-enc).

## WebAssembly (preparation)

The core is kept WASM-friendly: pure C11, no filesystem, no threads, no
audio devices, caller-owned buffers. Building with Emscripten follows
the usual pattern:

```sh
emcmake cmake -S . -B build-wasm -DCMAKE_BUILD_TYPE=Release \
  -DJL1_BUILD_EXAMPLES=OFF -DJL1_BUILD_TESTS=OFF
cmake --build build-wasm -j
```

and exporting the `jl1_*` functions for JavaScript (`EMSCRIPTEN_KEEPALIVE`
or `-sEXPORTED_FUNCTIONS`). A browser station would feed 12 kHz PCM from
an `AudioWorklet` (decimating the usual 48 kHz context rate by 4) into
`jl1_process_audio()` exactly as a native host does.

Status honesty: WASM is a *preparation* target for v0.1.0-alpha. The
CMake build recognises the Emscripten toolchain and builds the static
library (examples/tests off), but an Emscripten build has **not yet
been run or tested**, and no packaged WASM build is part of the alpha
deliverable.

## Continuous integration

GitHub Actions builds and tests libjl1 on Linux x86_64, Windows x64 and
ARM64 (static and shared libraries in the same build), on every push
to `main` and every pull request, plus an encode→decode smoke test. The CI badge in the README reflects the current state of
`main`. A green CI run means the library built and its test suite —
loopback at all three speeds, noise/frequency-offset cases, frame/CRC
validation, fragmentation/ACK — passed on that platform. It does not by
itself prove on-air performance; see [TESTING.md](TESTING.md) for what
each kind of test does and does not establish.

## Troubleshooting

- **CMake cannot find a compiler:** install your platform toolchain
  (`build-essential` on Debian/Ubuntu, Xcode command-line tools on
  macOS, Visual Studio with the C++ workload on Windows).
- **`jl1-decode` prints nothing for a WAV you encoded:** check the WAV
  is 12 kHz mono (the examples write and expect that format), and that
  you are decoding the file you just wrote. `ctest` passing plus a
  silent decode usually means a sample-rate mismatch introduced
  outside the examples — see the conversion notes in
  [INTEGRATION.md](INTEGRATION.md#sample-rate-conversion-48-khz--12-khz).
- **Link errors mentioning `jl1_*`:** link the `jl1` target/library
  *after* your object files, and on Linux add `-lm` if your toolchain
  does not pull in libm automatically.
- **Shared library not found at runtime:** install it, set
  `LD_LIBRARY_PATH`/`PATH`, or link statically for deployment.
