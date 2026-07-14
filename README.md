# AKI Sound Studio v0.5.0

Windows-only AKI N64 sound-bank tool for **WWF WrestleMania 2000** and **Virtual Pro Wrestling 2**.

## What works

- Auto-detects WM2000 `NWXE` and VPW2 `NA2J` ROMs.
- Parses AKI `N64 PtrTablesV2` sound banks.
- Decodes Nintendo VADPCM to 16-bit mono WAV.
- Imports 16-bit PCM WAV replacements.
- Encodes replacements back to Nintendo VADPCM using the original predictor book.
- Rebuilds the whole bank-local TBL instead of requiring a replacement to fit the original sample slot.
- Saves patched `.z64` ROMs and repairs N64 CRC1/CRC2.
- Protects sequence/control data after a bank's exact last waveform in normal repack mode.
- Supports Expert CTL/TBL end-offset overrides.
- Shows WM2000 and VPW2 sample-rate evidence.
- Lets you edit the visible list name/rate for a selected sound.
- Exports/imports hack profile CSV files containing bank locations and editable list entries.
- Auto-detects relocated AKI sound bank locations when the known stock offsets no longer contain control banks.

## Editable list entries

Select a sound, edit the name and/or rate fields on the right, then click **Apply list edit**. These list edits are sidecar metadata, not ROM text. Use **File -> Export hack profile / list...** to save them and **File -> Import hack profile / list...** to reload them later.

## Hack profile CSV

The hack profile CSV contains two row types:

```csv
kind,game_code,bank,id,name,rate_hz,confidence,method,control_offset,wave_offset,sequence_offset,description,note
bank,NA2J,01,,,,,,0x0144FD30,0x01454C20,0x0144E0A0,Game sounds,
sound,NA2J,01,0037,Thunder,11429,Manual override,User-edited list entry,,,,,
```

`bank` rows are for hacked ROMs where a CTL/TBL pair was relocated. `sound` rows are for labels and sample-rate overrides.

## Auto-detecting hacked sound locations

Use **Tools -> Auto-detect sound locations** when a ROM hack still uses AKI `N64 PtrTablesV2` banks but moved them away from stock offsets. The first implementation matches the expected bank sound counts and assumes each bank's CTL-to-TBL and CTL-to-sequence spacing stayed the same as stock. If a hack moved CTL and TBL independently, use a hack profile CSV with explicit offsets.

## Current limits

- Looped replacement sounds are still blocked until loop-state rebuilding is added.
- The auto-detector is conservative and intended for relocated AKI sound blocks, not arbitrary rebuilt audio engines.
- Label/list edits do not change in-game text; they are project metadata for AKI Sound Studio.
