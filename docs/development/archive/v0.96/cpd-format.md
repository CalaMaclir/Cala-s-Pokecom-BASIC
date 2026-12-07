# CPBDICT v1 format and regeneration

> Historical Record: version-specific development evidence; current rules remain authoritative.

Version-specific technical record. See the [current manuals](../../../manual-ja.md) for user-facing instructions.

All integers are little-endian. The maximum accepted file is 32 MiB and entry count is 262144. UTF-8 readings have at most384 bytes; candidates have at most192 bytes, excluding terminators. Header bytes56–63 are zero.

| Byte offset | Type | Meaning |
|---|---|---|
| 0 | 8 bytes | CPBDICT followed by NUL |
| 8 / 10 | uint16 | Version1 / header size64 |
| 12 | uint32 | Endian sentinel 0x12345678 |
| 16 | uint32 | Reading count |
| 20 / 24 | uint32 | Index offset64 / index bytes=count×20 |
| 28 / 32 | uint32 | Reading region offset / bytes |
| 36 / 40 | uint32 | Candidate region offset / bytes |
| 44 / 48 | uint32 | Complete file size / CRC32 |
| 52 / 54 | uint16 | Reading bound384 / candidate bound192 |

CRC32 covers the complete file with bytes48–51 replaced by zero. Records are sorted lexicographically by UTF-8 byte sequence. Each20-byte index record contains reading-relative offset(u32), reading length(u16), candidate count(u16), candidate-region-relative block offset(u32), block length(u32), reserved zero(u32). Regions and record blocks are contiguous. Each candidate block begins with count+1 uint32 offsets relative to that block; the first offset equals table size, the last equals block size. Literal candidate bytes follow without terminators. No offset additions are used before subtractive range validation.

`tools/build_cpd.py --build-standard` and `--check-standard` use the preserved pinned EUC-JP source, never fetch latest on build. `dictionaries/manifest.json` records source commit/blob/SHA256, conversion tool SHA256, output checksum/size, settings and exclusion counts. SKK-JISYO.L can use the same converter, with a binary index rather than linear searches. Source candidate order is retained; duplicates are removed deterministically. Annotations are removed. Okuri-ari, numeric/special readings, expressions/bracket groups/escaped slash, unsupported candidate syntax and oversized text are excluded and counted. Expressions are never executed.

Dictionary service uses the shared SD lease and canonical path, opens read-only for one operation and closes on all exits. Three512-byte operation-local read windows cover index, reading and candidate regions. Validated dictionary identity survives warm operations; media generation, remount/USB return, selected dictionary or header identity changes invalidate it. No remount/scan is initiated by conversion. All result reads stage into a separate bounded Page and only publish on success. A failed page load preserves the selected candidate. English startup allocates nothing and reads no dictionary. Lazy heap allocations are bounded and return NoMemory on failure. The service never copies the whole dictionary to SRAM/PSRAM. No additional PSRAM client is needed.

Standard font CPF16 already includes proper JIS X0201 halfwidth8×16 glyphs; existing font bytes are unchanged. `utf8::columns` treats U+FF61–U+FF9F as one column. Other non-ASCII code points keep their existing two-column behavior; LEGACY width is unchanged. Candidate raster operations bypass text shadows and restore from existing row shadows without a full-screen pixel backup.

License and regeneration notices: [SKK provenance](../../../../third_party/skk/PROVENANCE.md). No license of firmware/font is changed.

## Verification of standard assets

The CPBDICT v1 byte format is unchanged. `tools/build_dictionary_trust.py`
generates `include/kana_dictionary_trusted.hpp` only with a certificate executable
built from the current production reader. The executable forces `ValidationMode::Full`
for both standard M/L files, including CRC, UTF-8, ordering, contiguous regions
and all candidate bounds. Python independently computes SHA-256 and checks the
generated fixed identity and verified okuri metadata. The mandatory host gate
runs in FAST and FULL; a changed parser or limit must prove the same assets again.

The device checks header limits first, then hashes the entire file if its size
and CRC field identify a possible standard asset. Only an exact fixed SHA-256
match permits the standard metadata; a mismatch falls back to the full CRC and
semantic validator. Unknown and old dictionaries follow that validator directly.
The SHA backend is portable software. Each validation step limits bytes, reader
calls and candidates; no dictionary is accepted before completion. Cooperative
service jobs hold their read-only FILE and SD lease until close/cancel/failure,
then discard temporary state before releasing ownership. This is a bounded
work budget, not a hard deadline on synchronous SD reads.
