# AKI Sound Studio 0.1

A Windows-only sound-bank browser focused on the Nintendo 64 AKI wrestling games.
The first milestone supports:

- **WWF WrestleMania 2000 (USA)** — game code `NWXE`
- **Virtual Pro-Wrestling 2: Oudou Keishou (Japan)** — game code `NA2J`

This is deliberately not a generic N64 sound utility. The codebase is organized around
AKI's `N64 PtrTablesV2` banks, AKI game profiles, AKI sound labels, and game-specific
sample-rate evidence.

## What version 0.1 does

- Opens `.z64`, `.v64`, `.n64`, `.rom`, and ROM backup files.
- Normalizes byte order internally to big-endian `.z64` format.
- Automatically detects `NWXE` and `NA2J` from the ROM header.
- Loads the correct built-in bank map for the detected game.
- Parses all AKI `N64 PtrTablesV2` waveform records.
- Displays bank, sound ID, label, rate, confidence, encoded size, and decoded sample count.
- Searches and filters the sound list.
- Shows the ROM offsets, loop metadata, predictor-book metadata, and rate-detection evidence.
- Decodes standard Nintendo order-2 VADPCM.
- Plays a selected sound through Windows.
- Exports a selected sound as mono 16-bit PCM WAV.
- Allows manual sample-rate override before playback or export.
- Exports a complete CSV sound report.

## Sample-rate confidence

AKI waveform records do not contain a simple WAV-style Hz field. The application keeps
rate evidence explicit instead of presenting every value as equally certain:

- **Confirmed reference** — an exact value documented in the supplied AKI sound references.
- **ROM-derived** — reconstructed from an AKI SFX selector/pitch trace or bank tuning rule.
- **Reference estimate** — the source list itself marks the value as uncertain.
- **Unknown** — the original rate cannot be uniquely established yet.

For WM2000 Bank 01, version 0.1 parses the game's SFX scripts and maps waveform selectors
to pitch keys. The known 11,025 Hz and 22,050 Hz entries provide the rate anchors. Sounds
that are played at multiple pitches display alternate playback-equivalent rates.

For VPW2, exact list values are used where available. The current game-profile defaults are:

- Bank 02 entrance themes: 22,050 Hz
- Banks 03–05 announcers: 7,000 Hz **estimate**
- Banks 06–07 wrestler voices: 11,025 Hz

Unknown musical instrument rates remain unknown unless the source list confirms them.

## Build on Windows

### Visual Studio 2022

Install Visual Studio 2022 with:

- **Desktop development with C++**
- Windows 10 or 11 SDK
- CMake tools for Windows

Then double-click `build-windows.bat`, or run:

```bat
cmake -S . -B build -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

The application and its data files will be placed under:

```text
build\Release\
```

Keep the `data` directory beside `AKISoundStudio.exe`.

### GitHub Actions

Push the project to GitHub. The included workflow builds a 64-bit Windows package and
uploads `AKISoundStudio-v0.1-win64.zip` as a workflow artifact.

## Validation completed

The platform-independent core was compiled with GCC and Clang using C++17 warnings enabled.
It was tested directly against the uploaded US WrestleMania 2000 ROM:

- Detected `NWXE` correctly.
- Parsed all 238 waveform records across its three banks.
- Located Bank 01 / `005F`.
- Resolved its current ROM-derived rate entry to 33,038 Hz.
- Decoded its VADPCM waveform to 57,504 PCM samples.
- The decoded PCM bytes matched the existing extracted `005F` WAV sample-for-sample.

The VPW2 offsets and bank layout are included, but the NA2J parser still needs a full runtime
smoke test against a VPW2 ROM before calling version 0.1 release-ready.

## Not in version 0.1

- WAV import
- Nintendo VADPCM encoding
- Replacing sounds in the ROM
- Relocating or rebuilding banks
- N64 CRC repair after ROM edits
- Other AKI games

Those are the version 0.2 milestone. The import path must distinguish resampling from merely
changing a WAV header and must preserve the user's requested audible duration.

## Project layout

```text
src/AkiCore.*       ROM, bank, rate, decoder, WAV and CSV core
src/App.cpp         Native Win32 desktop interface
data/               VPW2 and WM2000 labels/rate references
tests/              Core smoke test
.github/workflows/  Windows build and package workflow
```

## Reference material

- N64 Sound Tool source: https://github.com/jombo23/N64-Tools
- VPW2 sound list: https://vpw.ajworld.net/vpw2/sounds.txt
- WrestleMania 2000 sound list: https://vpw.ajworld.net/wm2k/sounds.txt

No ROM data or copyrighted game audio is included.
