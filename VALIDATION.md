# Validation log — AKI Sound Studio 0.1

## Core build

- C++ standard: C++17
- GCC build: PASS
- Clang `-Wall -Wextra -Wpedantic` core compile: PASS
- CTest utility smoke test: PASS

## WrestleMania 2000 ROM smoke test

Input used locally during development:

- Game code: `NWXE`
- Parsed banks: 3
- Parsed waveform records: 238

Target verification:

- Bank: `0001`
- Sound: `005F`
- VADPCM frames decoded successfully
- PCM samples: 57,504
- Decoder PCM SHA-1: `bce117b9963df6616752d273fb2d830e3a2153f8`
- Existing extracted WAV PCM SHA-1: `bce117b9963df6616752d273fb2d830e3a2153f8`
- Sample-for-sample equality: PASS

The extracted WAV header rate was not used to infer the ROM rate. Only PCM equality was used
to validate the decoder.

## Pending validation

- Build and launch the Win32 GUI using Visual Studio/GitHub Actions.
- Run the complete parser against the clean NA2J VPW2 ROM.
- Compare representative VPW2 decoded PCM against known-good N64 Sound Tool exports.
