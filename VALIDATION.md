# AKI Sound Studio 0.4.0 validation

Validation performed in the build workspace before packaging.

## Compiler smoke test

The platform-independent core configured and built successfully with GCC 14.2.0 on Linux:

```text
cmake -S AKISoundStudio-v0.4.1-source -B aki04-build -DCMAKE_BUILD_TYPE=Release
cmake --build aki04-build -j2
```

## ROM parser / decoder / encoder tests

The smoke test passed against both uploaded ROMs:

```text
PASS: WWF WrestleMania 2000 (USA)
Sounds parsed: 238
Decoded target: bank 0001 / 005F -> 57504 PCM samples
Round-trip encoder SNR: 999 dB
Repaired CRC: 90599003 / 086EADC5

PASS: Virtual Pro-Wrestling 2: Oudou Keishou (Japan)
Sounds parsed: 516
Decoded target: bank 0001 / 0037 -> 44432 PCM samples
Round-trip encoder SNR: 999 dB
Repaired CRC: CD094235 / 88074B62
```

## Oversized replacement / bank-local repack test

The v0.4 smoke test now builds an intentionally oversized replacement by adding extra PCM samples to the decoded target, then imports it. The replacement is larger than the original sound slot, but succeeds because the full bank TBL is rebuilt and still fits its bank allocation.

A direct Vince test against WM2000 Bank 01 / 005F also passed:

```text
encoded=32481 oldslot=32346 rebuilt=1596208 cap=1601856 override=0
```

That proves v0.4 no longer requires the replacement to fit the original sample slot. It uses the bank-local TBL allocation instead.

## Safety behavior

- Looped sounds remain blocked.
- Normal mode rejects rebuilt TBLs that exceed the known allocation.
- Expert override validates hex end offsets and checks that newly claimed area is blank unless Force is enabled.
- Save still repairs CIC-6102 CRC1/CRC2.


## v0.4.1 hotfix

- Fixed bank-local TBL sizing. v0.4.0 incorrectly treated the gap to the next CTL as writable TBL space. In AKI ROMs, sequence objects and other packed data can live in that gap. Repacking now sizes each TBL from that bank's own wave records.
- Removed final TBL alignment padding after the last waveform, because several AKI banks have non-TBL data immediately after the exact final ADPCM byte.
- Oversized replacements still work through bank-local repack when the rebuilt TBL fits the original waveform extent, or through Expert override when the user explicitly approves a larger end offset.


### v0.4.1 protected-data regression test

Full parser/decoder smoke tests passed against the uploaded WM2000 and VPW2 ROMs after the TBL sizing fix. The test now verifies that repacking a Bank 01 sound does **not** alter the following entrance-music sequence objects:

- WM2000 protected offset: `0x0143FD70`
- VPW2 protected offset: `0x0156E7D0`

This specifically covers the v0.4.0 bug where replacing a Bank 01 sound could zero the entrance-music sequence data and leave that bank silent.
