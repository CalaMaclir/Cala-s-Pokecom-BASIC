# SKK-JISYO.M / SKK-JISYO.L provenance

Original dictionaries from [skk-dev/dict](https://github.com/skk-dev/dict), both fixed at commit `0a164e6b990c5eb5b59eb7d8789f08865dc2f644`. The original files are preserved verbatim in EUC-JP. Upstream Git tree metadata and locally calculated Git blob identities agree.

| Original | Bytes | Git blob |
|---|---:|---|
| SKK-JISYO.M | 144468 | cb99d3ddb9eaac006685dea6ffc18d6a99d64380 |
| SKK-JISYO.L | 4489815 | 87f846bd57174ed0968475c7015c520abf32558f |

Original SHA256 values:

```text
b7758c1d8f89ee3dd98a059542ac5c4db076a818c64cc0bec13ad92a71ba925f  SKK-JISYO.M
c791f578d1b4040fce282db29bc22b2cc7ea46f83e269fab2e0fa779e2967e40  SKK-JISYO.L
```

Fixed original URLs:

- https://github.com/skk-dev/dict/blob/0a164e6b990c5eb5b59eb7d8789f08865dc2f644/SKK-JISYO.M
- https://github.com/skk-dev/dict/blob/0a164e6b990c5eb5b59eb7d8789f08865dc2f644/SKK-JISYO.L
- Official distribution information: https://skk-dev.github.io/dict/.
- SKK format reference: https://github.com/skk-dev/ddskk/blob/master/docs/06_apps.rst, sections on dictionary entries, romaji prefixes and okuri blocks.

The dictionaries state GNU GPL version 2 or later in their original copyright headers. `COPYING` supplies the full GPL v2 terms; original `README.md` and `committers.md` accompany the original data for upstream editing/licensing context. Original and converted dictionary data retain GPL-2.0-or-later. CPB firmware's existing BSD license and Shinonome's Public Domain notice remain unchanged. Separation into an SD file alone is not a claim that distribution obligations disappear. The converter remains under the repository's existing license.

Reproduction from the complete source tree uses Python 3 only and does not fetch a current upstream revision:

```sh
python3 tools/build_cpd.py --build-standard
python3 tools/build_cpd.py --check-standard
python3 tools/build_cpd.py --build-large
python3 tools/build_cpd.py --check-large
```

M is generated at `dictionaries/CPB/DICT/SKK_M.CPD`, with `dictionaries/manifest.json`. L is generated separately at `optional-dictionaries/CPB/DICT/SKK_L.CPD`, with `optional-dictionaries/manifest.json`. Standard firmware distributions contain M and its original source; the optional L dictionary kit supplies L, its source, license, provenance, manifest and converter without duplicating firmware or fonts.

The converter decodes EUC-JP on the PC and writes a sorted UTF-8 key index in the unchanged CPBDICT v1 structure. Literal okuri-nasi readings and hiragana/long-mark stems followed by one lowercase ASCII okuri prefix are supported. Each key's candidates preserve first-occurrence source order. Annotations after `;` are removed before considering annotation punctuation. Duplicate candidate text is removed. Numeric/special readings are excluded; numeric, empty, control-character or overlong candidates are excluded. Escape, Lisp expression and bracket/okuri-block entries are rejected as a whole so their internal separators cannot introduce literal fragments. No expressions are executed and no okuri-block restrictions are inferred.

Each manifest records the source commit, Git blob, original checksum/byte size, source encoding, converter checksum/settings, output checksum/byte size, fixed format limits and separate okuri-ari/okuri-nasi counts. Statistics distinguish malformed input, unsupported syntax and byte-limit exclusions, including zero counts. `expression_or_group_entries_excluded` is the aggregate of the three unsupported syntax categories; do not add that aggregate to its component counts.

No format version bump is required. Existing Stage 8 CPBDICT v1 dictionaries remain usable for exact okuri-nasi conversion, while okuri conversion requires regenerating the dictionary. All 6474 M okuri-nasi keys and their 10332 candidate strings/order match the previous M output. Dictionary limits remain 384 key bytes, 192 raw candidate bytes, 262144 keys, 65535 candidates per key and 32 MiB per file. Firmware applies additional bounds to completed candidates and per-conversion queries.
