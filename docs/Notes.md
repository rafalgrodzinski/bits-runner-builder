## Bits Runner Builder, version 1.0.0 (under development)

Initial release for the BRC language. Prima sort 👌

Available for:
- macOS (x86_64 and arm64)
- Linux (x86_64)
- Windows (x86_64)

Changelist for [VERSION](https://github.com/rafalgrodzinski/bits-runner-builder/pull/240):
- Fixed cast from `SINT` to `S16`
- Added carriage return '\r' parsing
- Fixed unknown escape sequence parsing
- Fixed `&?` so it requires all the bits to be set
- Handle constant elements count expressions in data
- Fixed checks for implicit dependencies