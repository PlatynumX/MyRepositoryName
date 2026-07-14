# AKI Sound Studio 0.4.0 validation

Validation performed in the build workspace before packaging.

## Compiler smoke test

The platform-independent core configured and built successfully with GCC 14.2.0 on Linux:

```text
cmake -S AKISoundStudio-v0.4.0-source -B aki04-build -DCMAKE_BUILD_TYPE=Release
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
