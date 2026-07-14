# Validation log - AKI Sound Studio v0.5.0

Validated in the Linux build environment with the platform-independent core smoke test.

## WM2000

- ROM detected as `NWXE`.
- Parsed 238 sounds.
- Bank 01 / `005F` decoded successfully.
- VADPCM round-trip encode/decode passed.
- CRC repair returned non-zero CRC1/CRC2.
- Protected entrance sequence region regression still passes.

## VPW2

- ROM detected as `NA2J`.
- Parsed 516 sounds.
- Bank 01 / `0037` decoded successfully.
- VADPCM round-trip encode/decode passed.
- CRC repair returned non-zero CRC1/CRC2.
- Protected entrance sequence region regression still passes.

## v0.5 additions

- Added editable visible list name/rate fields.
- Added hack profile CSV export/import for list entries and bank locations.
- Added conservative auto-detection for relocated AKI `N64 PtrTablesV2` bank locations.
- The core still builds with GCC and Clang-compatible C++17 settings.
