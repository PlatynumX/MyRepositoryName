# AKI Sound Studio 0.4.0

Windows-only sound-bank editor for the Nintendo 64 AKI wrestling games.

Current supported ROMs:

- **WWF WrestleMania 2000 (USA)** — `NWXE`
- **Virtual Pro-Wrestling 2: Oudou Keishou (Japan)** — `NA2J`

The project intentionally supports only AKI's sound-bank formats and workflows.

## Version 0.4 editing milestone

Version 0.4 replaces the old per-sound slot limit with the same bank-local model used by N64 Sound Tool:

- Imports uncompressed **16-bit PCM WAV** files.
- Accepts mono WAV directly and downmixes stereo WAV to mono.
- Encodes PCM to Nintendo order-2 VADPCM using the selected sound's original predictor book.
- Replaces the selected sound in memory.
- Rebuilds the whole AKI bank TBL locally.
- Recalculates every wave offset and encoded-length field in that bank.
- Allows larger replacements when the rebuilt TBL still fits the bank's original allocation.
- Saves a new big-endian `.z64`.
- Repairs N64 `CRC1` and `CRC2` using the CIC-6102 calculation used by VPW2 and WM2000.
- Warns before closing with unsaved replacements.
- Marks modified sounds in the list and displays imported WAV details.

This means the selected replacement no longer needs to fit the original sample's exact slot. The rebuilt bank only needs to fit the bank TBL allocation.

## Expert CTL/TBL override

The main window includes an **Expert override** section:

- `CTL end hex` — optional manual CTL end offset. Currently validated for safety, but normal replacements do not grow CTL.
- `TBL end hex` — optional manual TBL end offset. Use this when a rebuilt bank is larger than the normal allocation and you know a later ROM range is free.
- `Force` — allows nonblank override ranges. Leave this off unless you have manually verified the target range.

When a rebuilt bank is too large, the error dialog reports:

- oversize amount in hex
- normal TBL end
- allowed TBL end
- minimum required end
- suggested 16-byte-aligned TBL override end

No whole-ROM expansion is performed. Overrides only allow writing farther inside the existing ROM file.

## Still blocked on purpose

- Looped sounds are not replaceable yet because the ADPCM loop-history state must be regenerated.
- The importer does not resample. The WAV's PCM is encoded exactly as supplied.
- Force override can corrupt a ROM if the user points it at live game data. It is intentionally marked as expert-only.

## Existing browser and rate features

- Automatic NWXE / NA2J detection.
- `.z64`, `.v64`, and `.n64` input normalization.
- All 3 WM2000 banks and all 8 VPW2 banks.
- AKI `N64 PtrTablesV2` parsing.
- VPW2 and WM2000 SFX script pitch tracing.
- Per-wave coarse tuning where used.
- AJ World labels and confirmed reference rates.
- ROM-derived playback-equivalent rates for missing entries.
- Nintendo VADPCM decoding.
- Windows playback and WAV export.
- Search, bank filtering, and metadata CSV export.

## Build on Windows

Install Visual Studio 2022 with **Desktop development with C++**, the Windows SDK, and CMake tools. Run:

```bat
build-windows.bat
```

or:

```bat
cmake -S . -B build -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The application and `data` directory are placed under `build\Release`.

## GitHub Actions

The included workflow builds and uploads:

```text
AKISoundStudio-v0.4-win64
```

## Project layout

```text
src/AkiCore.*       ROM, bank, rate, decoder, encoder, WAV, bank repack and CRC core
src/App.cpp         Native Win32 desktop interface
data/               VPW2 and WM2000 labels/reference rates
tests/              Parser, decoder, encoder, repack and CRC smoke tests
.github/workflows/  Windows build and package workflow
```

No ROM data or copyrighted game audio is included.


## v0.4.1 hotfix

- Fixed bank-local TBL sizing. v0.4.0 incorrectly treated the gap to the next CTL as writable TBL space. In AKI ROMs, sequence objects and other packed data can live in that gap. Repacking now sizes each TBL from that bank's own wave records.
- Removed final TBL alignment padding after the last waveform, because several AKI banks have non-TBL data immediately after the exact final ADPCM byte.
- Oversized replacements still work through bank-local repack when the rebuilt TBL fits the original waveform extent, or through Expert override when the user explicitly approves a larger end offset.


### Important v0.4.1 hotfix note

Do not use v0.4.0 for ROM saving. It could clear data between a bank's exact TBL end and the next CTL block. In WM2000 and VPW2 that gap may contain the entrance-music sequence object or other packed data. v0.4.1 fixes the normal allocation to the exact waveform extent and keeps Expert override explicit.
