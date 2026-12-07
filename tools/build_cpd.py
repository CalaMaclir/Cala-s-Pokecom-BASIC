#!/usr/bin/env python3
"""Deterministic literal SKK entries -> CPBDICT v1 indexed candidates.

The dictionary output and bundled SKK source remain GPL-2.0-or-later.
This conversion tool is covered by the repository's firmware license.
"""
from pathlib import Path
import argparse
from collections import Counter
import hashlib
import json
import re
import struct
import zlib

ROOT = Path(__file__).resolve().parents[1]
PIN = "0a164e6b990c5eb5b59eb7d8789f08865dc2f644"
MAX_READING = 384
MAX_CANDIDATE = 192
MAX_FILE = 32 * 1024 * 1024
MAX_ENTRIES = 262144
HEADER = 64
ENTRY = 20
SOURCES = {
    "M": {"sha256": "b7758c1d8f89ee3dd98a059542ac5c4db076a818c64cc0bec13ad92a71ba925f",
          "blob": "cb99d3ddb9eaac006685dea6ffc18d6a99d64380", "directory": "dictionaries"},
    "L": {"sha256": "c791f578d1b4040fce282db29bc22b2cc7ea46f83e269fab2e0fa779e2967e40",
          "blob": "87f846bd57174ed0968475c7015c520abf32558f", "directory": "optional-dictionaries"},
}


def kana_reading(reading):
    return bool(reading) and all(0x3041 <= ord(c) <= 0x3096 or c == "ー" for c in reading)


def okuri_reading(reading):
    return len(reading) > 1 and "a" <= reading[-1] <= "z" and kana_reading(reading[:-1])


def unsupported_syntax(candidates):
    # An annotation is removed before examining its punctuation. A backslash
    # anywhere rejects the entry, so escaped separators cannot become new
    # candidates. Expression/block tokens reject the whole entry: splitting
    # an expression containing a slash must never insert its fragments.
    if "\\" in candidates:
        return "unsupported_escape_entries_excluded"
    for raw in candidates[1:-1].split("/"):
        literal = raw.partition(";")[0]
        if "(" in literal or ")" in literal:
            return "unsupported_expression_entries_excluded"
        if "[" in literal or "]" in literal:
            return "unsupported_okuri_block_entries_excluded"
    return None


def convert(source: bytes, encoding="euc_jp"):
    stats = Counter({name: 0 for name in (
        "source_okuri_ari_entries", "source_okuri_nasi_entries", "source_candidates",
        "malformed_entries", "unsectioned_entries_excluded", "numeric_readings_excluded",
        "special_readings_excluded", "invalid_okuri_ari_readings_excluded",
        "long_readings_excluded", "unsupported_escape_entries_excluded",
        "unsupported_expression_entries_excluded", "unsupported_okuri_block_entries_excluded",
        "expression_or_group_entries_excluded", "numeric_candidates_excluded",
        "special_candidates_excluded", "long_candidates_excluded", "empty_entries_excluded",
        "annotations_removed", "duplicate_candidates_removed", "duplicate_reading_entries_merged")})
    words = {}
    section = None
    for line in source.decode(encoding, errors="strict").splitlines():
        if line.startswith(";;"):
            stats["comments"] += 1
            if "okuri-nasi entries." in line:
                section = "okuri_nasi"
            elif "okuri-ari entries." in line:
                section = "okuri_ari"
            continue
        if not line:
            stats["blank"] += 1
            continue
        stats["source_entries"] += 1
        if section is None:
            stats["unsectioned_entries_excluded"] += 1
            continue
        stats[f"source_{section}_entries"] += 1
        try:
            reading, candidates = line.split(" ", 1)
        except ValueError:
            stats["malformed_entries"] += 1
            continue
        if re.search(r"[0-9#]", reading):
            stats["numeric_readings_excluded"] += 1
            continue
        supported = okuri_reading(reading) if section == "okuri_ari" else kana_reading(reading)
        if not supported:
            stats["invalid_okuri_ari_readings_excluded" if section == "okuri_ari" else "special_readings_excluded"] += 1
            continue
        key = reading.encode("utf-8")
        if len(key) > MAX_READING:
            stats["long_readings_excluded"] += 1
            continue
        if not candidates.startswith("/") or not candidates.endswith("/"):
            stats["malformed_entries"] += 1
            continue
        unsupported = unsupported_syntax(candidates)
        if unsupported:
            stats[unsupported] += 1
            stats["expression_or_group_entries_excluded"] += 1
            continue
        if key in words:
            stats["duplicate_reading_entries_merged"] += 1
        result = words.setdefault(key, [])
        old_count = len(result)
        for raw in candidates[1:-1].split("/"):
            stats["source_candidates"] += 1
            text, separator, _ = raw.partition(";")
            if separator:
                stats["annotations_removed"] += 1
            if "#" in text:
                stats["numeric_candidates_excluded"] += 1
                continue
            if not text or any(ord(c) < 32 or ord(c) == 127 for c in text):
                stats["special_candidates_excluded"] += 1
                continue
            value = text.encode("utf-8")
            if len(value) > MAX_CANDIDATE:
                stats["long_candidates_excluded"] += 1
                continue
            if value in result:
                stats["duplicate_candidates_removed"] += 1
            else:
                result.append(value)
        if not result and not old_count:
            stats["empty_entries_excluded"] += 1
    words = {key: values for key, values in words.items() if values}
    if not words or len(words) > MAX_ENTRIES:
        raise ValueError("unsupported entry count")
    index, keys, values = bytearray(), bytearray(), bytearray()
    for key, candidates in sorted(words.items()):
        if len(candidates) > 65535:
            raise ValueError("candidate count overflow")
        block = bytearray()
        offsets = [4 * (len(candidates) + 1)]
        for candidate in candidates:
            block.extend(candidate)
            offsets.append(offsets[-1] + len(candidate))
        table = struct.pack("<" + "I" * len(offsets), *offsets) + block
        index.extend(struct.pack("<IHHIII", len(keys), len(key), len(candidates), len(values), len(table), 0))
        keys.extend(key)
        values.extend(table)
    candidate_at = HEADER + len(index) + len(keys)
    size = candidate_at + len(values)
    if size > MAX_FILE:
        raise ValueError("dictionary exceeds 32 MiB")
    header = bytearray(HEADER)
    struct.pack_into("<8sHH10IHH", header, 0, b"CPBDICT\0", 1, HEADER, 0x12345678,
                     len(words), HEADER, len(index), HEADER + len(index), len(keys),
                     candidate_at, len(values), size, 0, MAX_READING, MAX_CANDIDATE)
    data = header + index + keys + values
    struct.pack_into("<I", data, 48, zlib.crc32(data))
    stats["output_readings"] = len(words)
    stats["output_candidates"] = sum(map(len, words.values()))
    for kind in ("okuri_ari", "okuri_nasi"):
        selected = [values for key, values in words.items() if okuri_reading(key.decode("utf-8")) == (kind == "okuri_ari")]
        stats[f"output_{kind}_readings"] = len(selected)
        stats[f"output_{kind}_candidates"] = sum(map(len, selected))
    stats["maximum_candidates_per_key"] = max(map(len, words.values()))
    stats["maximum_reading_bytes"] = max(map(len, words))
    stats["maximum_candidate_bytes"] = max(len(value) for values in words.values() for value in values)
    return bytes(data), dict(sorted(stats.items()))


def inspect(data):
    if len(data) < HEADER or len(data) > MAX_FILE:
        raise ValueError("bad dictionary size")
    h = struct.unpack_from("<8sHH10IHH", data)
    magic, version, header, endian, count, index, index_len, keys, key_len, values, value_len, size, crc, max_key, max_value = h
    if (magic, version, header, endian, index, max_key, max_value) != (b"CPBDICT\0", 1, HEADER, 0x12345678, HEADER, MAX_READING, MAX_CANDIDATE):
        raise ValueError("bad dictionary header")
    if not 0 < count <= MAX_ENTRIES or index_len != count * ENTRY or keys != index + index_len or values != keys + key_len or size != len(data) or size != values + value_len or any(data[56:64]):
        raise ValueError("bad dictionary regions")
    zeroed = bytearray(data)
    zeroed[48:52] = b"\0" * 4
    if zlib.crc32(zeroed) != crc:
        raise ValueError("dictionary checksum mismatch")
    previous = b""
    expected_key = expected_values = 0
    result = {}
    for i in range(count):
        key_at, key_size, n, candidate_at, block_size, reserved = struct.unpack_from("<IHHIII", data, index + i * ENTRY)
        if key_at != expected_key or candidate_at != expected_values or not 0 < key_size <= MAX_READING or not n or reserved or key_at + key_size > key_len or candidate_at + block_size > value_len:
            raise ValueError("bad dictionary record")
        key = data[keys + key_at: keys + key_at + key_size]
        reading = key.decode("utf-8")
        if key <= previous or not (kana_reading(reading) or okuri_reading(reading)):
            raise ValueError("bad dictionary key")
        block = data[values + candidate_at: values + candidate_at + block_size]
        table_bytes = 4 * (n + 1)
        if table_bytes > block_size:
            raise ValueError("bad candidate table")
        offsets = struct.unpack_from("<" + "I" * (n + 1), block)
        if offsets[0] != table_bytes or offsets[-1] != block_size:
            raise ValueError("bad candidate bounds")
        candidates = []
        for a, b in zip(offsets, offsets[1:]):
            if not a < b <= block_size or b - a > MAX_CANDIDATE:
                raise ValueError("bad candidate size")
            text = block[a:b].decode("utf-8")
            if any(ord(c) < 32 or ord(c) == 127 for c in text):
                raise ValueError("bad candidate text")
            candidates.append(text)
        result[key.decode("utf-8")] = candidates
        previous = key
        expected_key += key_size
        expected_values += block_size
    if expected_key != key_len or expected_values != value_len:
        raise ValueError("unreferenced dictionary data")
    return result


def dictionary(kind, check):
    settings = SOURCES[kind]
    source = ROOT / f"third_party/skk/SKK-JISYO.{kind}"
    output = ROOT / settings["directory"] / f"CPB/DICT/SKK_{kind}.CPD"
    manifest_path = ROOT / settings["directory"] / "manifest.json"
    raw = source.read_bytes()
    blob = hashlib.sha1(b"blob " + str(len(raw)).encode() + b"\0" + raw).hexdigest()
    if hashlib.sha256(raw).hexdigest() != settings["sha256"] or blob != settings["blob"]:
        raise ValueError(f"pinned SKK {kind} source identity mismatch")
    data, stats = convert(raw)
    words = inspect(data)
    assert "日本語" in words["にほんご"] and words["かんじ"][:2] == ["漢字", "幹事"]
    assert "食" in words["たb"] and "書" in words["かk"] and "読" in words["よm"]
    manifest = {"format": "CPBDICT", "version": 1, "license": "GPL-2.0-or-later",
                "source_commit": PIN, "source_url": f"https://github.com/skk-dev/dict/blob/{PIN}/SKK-JISYO.{kind}",
                "source_path": str(source.relative_to(ROOT)), "source_bytes": len(raw),
                "source_encoding": "euc_jp", "source_sha256": hashlib.sha256(raw).hexdigest(),
                "source_git_blob": blob, "dictionary": kind,
                "license_path": "third_party/skk/COPYING",
                "license_sha256": hashlib.sha256((ROOT / "third_party/skk/COPYING").read_bytes()).hexdigest(),
                "converter_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                "converter_settings": {"okuri_nasi": True, "okuri_ari": True,
                    "okuri_key": "hiragana-or-long-mark stem + one lowercase ASCII prefix",
                    "candidate_order": "first occurrence in source",
                    "index_order": "UTF-8 byte ascending", "annotations": "strip after semicolon",
                    "unsupported_syntax": "reject entire expression/escape/okuri-block entry",
                    "unicode_normalization": "none", "output_encoding": "utf-8"},
                "reproduction_command": f"python3 tools/build_cpd.py --build-{'standard' if kind == 'M' else 'large'}",
                "output_sha256": hashlib.sha256(data).hexdigest(), "output_bytes": len(data),
                "output_path": str(output.relative_to(ROOT)), "limits": {"reading_bytes": MAX_READING,
                    "candidate_bytes": MAX_CANDIDATE, "file_bytes": MAX_FILE, "entries": MAX_ENTRIES,
                    "candidates_per_key": 65535},
                "statistics": stats}
    text = json.dumps(manifest, ensure_ascii=False, indent=2, sort_keys=True) + "\n"
    if check:
        assert output.read_bytes() == data, f"{kind} dictionary bytes are stale"
        assert manifest_path.read_text(encoding="utf-8") == text, f"{kind} dictionary manifest is stale"
    else:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(data)
        manifest_path.write_text(text, encoding="utf-8")
    print(json.dumps(manifest, ensure_ascii=False, indent=2))
    return manifest


def standard(check):
    return dictionary("M", check)


def large(check):
    return dictionary("L", check)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", nargs="?", type=Path)
    parser.add_argument("output", nargs="?", type=Path)
    parser.add_argument("--encoding", default="euc_jp", choices=("euc_jp", "utf-8"))
    parser.add_argument("--check-standard", action="store_true")
    parser.add_argument("--build-standard", action="store_true")
    parser.add_argument("--check-large", action="store_true")
    parser.add_argument("--build-large", action="store_true")
    args = parser.parse_args()
    if args.check_standard or args.build_standard:
        standard(args.check_standard)
    elif args.check_large or args.build_large:
        large(args.check_large)
    elif args.source and args.output:
        data, stats = convert(args.source.read_bytes(), args.encoding)
        inspect(data)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(data)
        print(json.dumps(stats, indent=2, sort_keys=True))
    else:
        parser.error("use --build-standard / --check-standard / --build-large / --check-large or SOURCE OUTPUT")


if __name__ == "__main__":
    main()
