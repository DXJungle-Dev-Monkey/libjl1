# Contributing to libjl1

**libjl1 — One protocol. Any radio. Any platform.**
Open-source digital radio messaging by [DX Jungle](https://dxjungle.nl).

Thank you for helping make JL1 usable from any radio and any platform.
libjl1 is developed by [DX Jungle](https://dxjungle.nl) (Dev-Monkey);
dxjungle.nl is the project's home.

## The one rule that overrides everything

**Wire compatibility is the contract.** libjl1 implements JL1 wire
version 1 as specified in
[JungleLink-JL1 PROTOCOL.md](https://github.com/DXJungle-Dev-Monkey/JungleLink-JL1/blob/main/PROTOCOL.md).
Changes that alter the waveform, frame format, identity rules, text
convention, ENC parameters or relay semantics — in any way that could
make libjl1 disagree with JungleLink Studio, JL1 Chat or the Monkey
Talkie firmware — are protocol changes, not library changes. They are
discussed as protocol proposals in the JungleLink-JL1 repository first,
and only implemented here once specified there. No incompatible
extensions, no silent deviations, no "improved" variants.

## Ways to contribute

- **Bug reports:** include libjl1 version (`jl1_version()`), platform,
  mode (Robust/Normal/Fast), and ideally a WAV file that reproduces
  the problem. A failing WAV is worth a thousand descriptions.
- **Interoperability reports:** "my implementation decodes your test
  vectors / your decoder reads mine" — with versions and modes — is
  exactly the evidence this project runs on. See
  [docs/TESTING.md](docs/TESTING.md).
- **Code:** fixes, portability (new platforms/toolchains), examples,
  bindings, performance work with measurements.
- **Documentation:** corrections and clarifications are first-class
  contributions. If the docs and the header disagree, that is a bug.
- **Hardware results:** measured results with equipment and conditions
  stated, clearly separated from simulation. Never present simulated
  figures as on-air results, and never invent measurements.

## Development setup

```sh
git clone https://github.com/DXJungle-Dev-Monkey/libjl1.git
cd libjl1
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
ctest --test-dir build --output-on-failure
```

See [docs/BUILD.md](docs/BUILD.md) for platform notes, including
Windows, ARM64/Raspberry Pi and cross-compilation.

## Ground rules for code

- **C11, dependency-free core.** The library must keep building with
  nothing beyond a C compiler and libm. New third-party dependencies
  need a very good reason and prior discussion; examples may use more,
  the core may not.
- **No global mutable state.** Multiple `jl1_ctx` instances must stay
  independent and concurrently usable. One context, one thread at a
  time (see [docs/API.md](docs/API.md)).
- **Never crash on input.** On-air audio is hostile by default:
  garbage, truncation and corruption must result in clean rejection,
  not crashes, hangs or garbled text presented as valid.
- **No silent truncation, no silent fallback.** Refuse whole messages
  with a clear error; never cut operator text to fit, never send
  plain when ENC is on.
- **Tests with fixes.** A modem/protocol fix adds a test that fails
  before and passes after. Published test vectors are not silently
  regenerated.
- **Fictitious callsigns** in code, tests, examples and docs
  (`PD1ABC`, `PD1XYZ`, …). Never commit real station identities,
  credentials, keys or private infrastructure details.
- **Honest performance claims.** Numbers come with method and
  conditions, labelled arithmetic / simulation / hardware as in
  [docs/PERFORMANCE.md](docs/PERFORMANCE.md).

## Pull requests

1. Branch from `main`, keep the change focused, and describe *what*
   and *why* — including which specification section governs the
   behaviour if the wire is touched.
2. Make sure `ctest` passes locally; CI builds Linux x86_64, Windows
   x64 and ARM64 (static and shared libraries).
3. Update documentation and `CHANGELOG.md` in the same pull request
   when behaviour or API changes.
4. Expect review to ask about interoperability evidence for anything
   near the modem or protocol. That is the project working as
   intended, not gatekeeping.

## Licence of contributions

libjl1 is licensed under **GPL-3.0-or-later** (see
[LICENSE](LICENSE) and [NOTICE](NOTICE)). By contributing, you agree
your contribution is licensed under the same terms. Preserve DX Jungle
attribution: credit **DX Jungle (dxjungle.nl)** prominently wherever
JL1/libjl1 are presented.

*Keep things Monkey Proof.* 🍌
