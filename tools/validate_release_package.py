#!/usr/bin/env python3
"""Verify a staged Actions package or its original downloaded ZIP, without flashing."""
from __future__ import annotations

import argparse
import hashlib
import json
import re
from pathlib import Path, PurePosixPath
import zipfile


STABLE_PUBLIC_FILES = frozenset({
    "LICENSE", "README.md", "README.en.md", "flash-cpb.cmd",
    "build/CPokecombasic.uf2", "build/firmware-manifest.json", "build/package-audit.json",
    "build/build-input-identity.json", "build/double-codegen.json", "build/local-numeric-codegen.json",
    "build/memory-report.txt", "build/performance-status.json", "build/stability-evidence.json",
    "build/v098-updater-ram.json", "build/v099-web-memory.json",
    "build-host/test-results.xml", "build-host/dictionary-trust-proof.json",
    "docs/manual-ja.md", "docs/manuals-manifest.json", "docs/dictionary-validation-ja.md",
    "docs/install-manual-ja.md", "docs/system-manual-ja.md", "docs/programming-reference-ja.md",
    "docs/IPA-Font-License.txt", "docs/THIRD_PARTY_NOTICES.md",
    "docs/development/archive/v0.96/cpd-format.md", "docs/development/archive/v0.96/cpf16-format.md",
    "fonts/README.md", "fonts/CPB/FONTS/manifest.json",
    "fonts/CPB/FONTS/SHINOGO16.CPF", "fonts/CPB/FONTS/SHINOMIN16.CPF",
    "dictionaries/README.md", "dictionaries/manifest.json",
    "dictionaries/SHA256SUMS", "dictionaries/CPB/DICT/SKK_M.CPD",
    "tools/build_cpd.py", "tools/build_cpf16.py", "tools/generate_manual_pdfs.py",
    "tools/requirements-manuals.txt", "tools/validate_manual_reference.py",
    "tools/validate_release_package.py", "config/firmware-signing-public.pem",
    "third_party/minimp3/LICENSE", "third_party/monocypher/LICENCE.md", "third_party/tls-roots/README.md",
    "third_party/shinonome/AUTHORS.EUC-JP", "third_party/shinonome/AUTHORS.utf8.txt",
    "third_party/shinonome/LICENSE.EUC-JP", "third_party/shinonome/LICENSE.utf8.txt",
    "third_party/shinonome/README.md", "third_party/shinonome/shnm8x16r.bdf",
    "third_party/shinonome/shnmk16.bdf", "third_party/shinonome/shnmk16min.bdf",
    "third_party/skk/COPYING", "third_party/skk/PROVENANCE.md", "third_party/skk/README.md",
    "third_party/skk/SHA256SUMS", "third_party/skk/SKK-JISYO.M",
})
STABLE_REQUIRED_FILES = frozenset({
    "LICENSE", "build/build-input-identity.json", "build/memory-report.txt",
    "build/performance-status.json", "build-host/test-results.xml", "docs/manual-ja.md",
    "docs/IPA-Font-License.txt", "docs/THIRD_PARTY_NOTICES.md",
    "third_party/minimp3/LICENSE", "third_party/monocypher/LICENCE.md",
})
STABLE_PRIVATE_MANIFEST_FIELDS = frozenset({
    "host_metrics", "stage7_hardware_acceptance", "stage8_owner_report", "stage9_hardware_acceptance",
    "stage9_candidate_revision", "stage9_owner_feedback", "stage9_owner_feedback_history",
    "stage10_owner_acceptance", "stage10_owner_feedback",
})


def stable_public_path(name: str, version: str) -> bool:
    if name in STABLE_PUBLIC_FILES:
        return True
    if name in {
        f"docs/v{version}-web-update-user-guide-ja.md",
        *(f"docs/release/v{version}-{suffix}" for suffix in (
            "release-notes.md", "known-limitations.md", "release-checklist.md", "hardware-acceptance.json",
        )),
        *(f"docs/Cala-Pokecom-BASIC-v{version}-{manual}-ja.pdf" for manual in (
            "Install-Manual", "System-Manual", "Programming-Reference",
        )),
    }:
        return True
    path = PurePosixPath(name)
    if "testbas" in path.parts:
        return False
    if path.parts[0] == "examples":
        return path.suffix.lower() in (".bas", ".cfg") or path.name == "README.md"
    if path.parts[:2] in (("licenses", "pico-sdk"), ("licenses", "pico-vfs")):
        basename = path.name.upper()
        return basename.startswith(("LICENSE", "LICENCE", "COPYING", "NOTICE")) or basename == "FF.C"
    return False


def validate(files: dict[str, bytes]) -> dict:
    assert files, "empty package"
    for name in files:
        path = PurePosixPath(name)
        assert path.parts[0] != "testbas", "development-only testbas in release package"
        assert not path.is_absolute() and ".." not in path.parts and "\\" not in name, name
        assert not any(part.startswith(".") for part in path.parts), name
        assert path.suffix.lower() not in {".zip", ".elf", ".map", ".o", ".obj", ".tmp"}, name
        if path.suffix.lower() == ".uf2":
            assert name == "build/CPokecombasic.uf2", ("non-production firmware", name)
    required = {"build/CPokecombasic.uf2", "flash-cpb.cmd", "README.md", "README.en.md",
                "build/firmware-manifest.json", "build/package-audit.json", "docs/manuals-manifest.json"}
    assert required <= files.keys(), sorted(required - files.keys())
    firmware = json.loads(files["build/firmware-manifest.json"])
    version = firmware["firmware_version"]
    stable = firmware.get("update_channel") == "stable"
    if stable:
        excluded = sorted(name for name in files if not stable_public_path(name, version))
        assert not excluded, ("non-public Stable package files", excluded)
        missing = STABLE_REQUIRED_FILES - files.keys()
        assert not missing, ("Stable package required files", sorted(missing))
        assert not (STABLE_PRIVATE_MANIFEST_FIELDS & firmware.keys()), "private firmware manifest fields"
    if validation := firmware.get("dictionary_validation"):
        proof_data=files[validation["proof_path"]]
        assert hashlib.sha256(proof_data).hexdigest()==validation["proof_sha256"]
        proof=json.loads(proof_data)
        assert proof["schema"]=="cpb-dictionary-trust-proof-v1"
        assert proof["validation_mode"]=="Full" and proof["full_production_validation"]=="PASS"
        assert proof["embedded_certificate"]["sha256"]==validation["trusted_certificate_sha256"]
        assert len(proof["assets"])==len(validation["trusted_assets"])==2
        if validation.get("runtime")=="CERTIFIED_BLOCKS_FOR_KNOWN_FULL_FOR_CUSTOM":
            assert validation["block_certificate_sha256"]==proof["block_certificate"]["sha256"]
            assert validation["block_bytes"]==proof["block_certificate"]["block_bytes"]==4096
            supplement=validation["manual_supplement"]
            assert hashlib.sha256(files[supplement["path"]]).hexdigest()==supplement["sha256"]
        for asset,known in zip(proof["assets"],validation["trusted_assets"]):
            assert asset["path"]==known["output_path"] and asset["bytes"]==known["output_bytes"]
            assert asset["sha256"]==asset["python_sha256"]==known["output_sha256"]
            assert asset["full_production_validation"]==asset["python_sha256_match"]==asset["embedded_identity_match"]=="PASS"
    if version in ("0.96", "0.97", "0.98", "0.99", "1.0") and firmware.get("font_format")=="CPF16 v1":
        from build_cpf16 import validate as validate_font
        for font in firmware["fonts"]:
            data=files["fonts/CPB/FONTS/"+font["file"]]
            assert hashlib.sha256(data).hexdigest()==font["sha256"]
            checked=validate_font(data)
            assert all(checked[key]==font[key] for key in ("glyph_count","file_size","crc32"))
        for name in ("LICENSE.EUC-JP","LICENSE.utf8.txt","AUTHORS.EUC-JP","AUTHORS.utf8.txt","README.md",
                     "shnmk16.bdf","shnmk16min.bdf","shnm8x16r.bdf"):
            assert "third_party/shinonome/"+name in files
        assert "tools/build_cpf16.py" in files
        assert "docs/development/archive/v0.96/cpf16-format.md" in files
        if not stable:
            assert "docs/development/archive/v0.96/font-host-performance.json" in files
    if version in ("0.96", "0.97", "0.98", "0.99", "1.0") and "dictionary" in firmware:
        from build_cpd import inspect as validate_dictionary
        dictionary=firmware["dictionary"]
        assert json.loads(files["dictionaries/manifest.json"])==dictionary
        data=files[dictionary["output_path"]]
        assert len(data)==dictionary["output_bytes"]
        assert hashlib.sha256(data).hexdigest()==dictionary["output_sha256"]
        entries=validate_dictionary(data)
        assert len(entries)==dictionary["statistics"]["output_readings"]
        assert sum(map(len,entries.values()))==dictionary["statistics"]["output_candidates"]
        assert entries["にほんご"]==["日本語"]
        assert hashlib.sha256(files["third_party/skk/SKK-JISYO.M"]).hexdigest()==dictionary["source_sha256"]
        assert hashlib.sha256(files["tools/build_cpd.py"]).hexdigest()==dictionary["converter_sha256"]
        assert all(name in files for name in ("third_party/skk/COPYING","third_party/skk/PROVENANCE.md",
            "docs/development/archive/v0.96/cpd-format.md","dictionaries/README.md"))
    assert version in {"0.94", "0.95", "0.96", "0.97", "0.98", "0.99", "1.0"}, ("unsupported package version", version)
    current_v099=(version=="0.99" and firmware.get("manual_status")=="CURRENT_V0.99_MANUALS")
    stable_version=version=="1.0"
    if stable_version:
        assert firmware.get("update_channel") in ("development", "stable")
        assert firmware["manual_status"]=="CURRENT_V1.0_MANUALS"
    if version=="0.99" or stable_version:
        if version=="0.99" and not current_v099:
            assert firmware["release_ready"] is False and firmware["hardware_acceptance"]=="PENDING"
            assert firmware["release_gate"]=="V099_OWNER_HARDWARE_ACCEPTANCE_PENDING"
            assert firmware["manual_status"]=="V0.98_PDF_WITH_V0.99_WEB_UPDATE_SUPPLEMENT"
        assert firmware["web_update"]["hostname_verification"] is True
        assert firmware["web_update"]["tls"]=="MBEDTLS_3.6.6_TLS1.2_VERIFY_REQUIRED"
        assert firmware["web_update"]["flash_writer"]=="EXISTING_SD_UPDATER"
        assert firmware["web_update"]["hardware"]=="NOT_RUN"
        assert firmware["web_update_memory"]["status"]==firmware["updater_ram_audit"]["status"]=="PASS"
        supplements=firmware["manual_supplements"]
        assert f"docs/v{version}-web-update-user-guide-ja.md" in {s["path"] for s in supplements}
        for item in supplements:
            assert hashlib.sha256(files[item["path"]]).hexdigest()==item["sha256"]
    current_v098=(version=="0.98" and firmware.get("manual_status")=="CURRENT_V0.98_MANUALS")
    owner_accepted=False
    if current_v098 or current_v099 or stable_version:
        assert firmware["manuals"]["version"]==version
        if acceptance := firmware.get("hardware_acceptance_record"):
            data=files[acceptance["path"]]
            assert hashlib.sha256(data).hexdigest()==acceptance["sha256"]
            record=json.loads(data)
            owner_accepted=(record.get("schema_version")==1 and record.get("status")=="USER_ACCEPTED"
                and record.get("version")==version and record.get("hardware_acceptance")=="PASS"
                and bool(record.get("product_blobs")) and bool(record.get("owner_acceptance_history"))
                and bool(record.get("accepted_build")) and bool(record.get("accepted_uf2_sha256"))
                and record.get("accepted_source")==acceptance.get("accepted_source")
                and acceptance.get("product_match") is True and acceptance.get("sdk_match") is True)
            if stable_version:
                owner_accepted = bool(
                    owner_accepted and acceptance.get("channel_match") is True
                    and record.get("accepted_update_channel")==firmware.get("update_channel")=="stable"
                    and re.fullmatch(r"[0-9a-f]{40}", str(record.get("accepted_source", "")))
                    and re.fullmatch(r"[1-9][0-9]*", str(record.get("accepted_build", "")))
                    and re.fullmatch(r"[0-9a-f]{64}", str(record.get("accepted_uf2_sha256", "")))
                    and acceptance.get("accepted_build")==record["accepted_build"]
                    and acceptance.get("accepted_uf2_sha256")==record["accepted_uf2_sha256"]
                )
        if owner_accepted:
            assert firmware["hardware_acceptance"]=="FINAL CANDIDATE USER ACCEPTED; PRODUCT SOURCE MATCHED; NO NEW PUBLICATION DEVICE TEST"
        if firmware["release_ready"]:
            assert owner_accepted and firmware["release_gate"]=="OWNER_ACCEPTANCE_WITH_MATCHING_PRODUCT_SOURCE"
            assert firmware.get("full_validation")=="true" and firmware.get("host_test_mode")=="FULL"
        elif owner_accepted:
            assert firmware["release_gate"]=="OWNER_ACCEPTED; FULL_VALIDATION_PENDING"
        else:
            assert firmware["hardware_acceptance"]=="PENDING"
    elif version=="0.98":
        assert firmware["release_ready"] is False and firmware["hardware_acceptance"]=="PENDING"
        assert firmware["manual_status"]=="V0.97_PDF_WITH_V0.98_STAGE_MANUAL_DRAFT"
    if version=="0.98":
        assert "docs/v0.98-stage1-2-user-guide-ja.md" in files
    if bluetooth := firmware.get("bluetooth_files"):
        assert version=="0.98" and bluetooth["transport"]=="CLASSIC_OPP" and bluetooth["service_uuid"]=="0x1105"
        assert bluetooth["throughput"]==bluetooth["stack_high_water"]=="NOT_RUN"
        assert bluetooth["hardware"]==("OWNER_ACCEPTED" if owner_accepted else "NOT_RUN")
        assert bluetooth["file_limit_bytes"]==33554432
        if not current_v098:
            assert firmware["release_gate"]=="STAGE_3_OWNER_HARDWARE_ACCEPTANCE_PENDING"
        assert firmware["bluetooth_static_budget"]["status"]=="PASS"
        assert firmware["bluetooth_static_budget"]["new_fixed_bytes"]<=8192
        assert firmware["sd_update"]["image_limit_bytes"]==0x3fd000
        assert "docs/v0.98-stage3-user-guide-ja.md" in files
        for supplement in firmware["manual_supplements"]:
            assert hashlib.sha256(files[supplement["path"]]).hexdigest()==supplement["sha256"]
    release_docs = {f"docs/release/v{version}-{name}.md"
                    for name in ("release-notes", "release-checklist", "known-limitations")}
    assert release_docs <= files.keys(), sorted(release_docs - files.keys())
    audit = json.loads(files["build/package-audit.json"])
    entries = audit["files"]
    names = [item["path"] for item in entries]
    assert len(names) == len(set(names)), "duplicate audit entries"
    assert set(names) == files.keys() - {"build/package-audit.json"}, "untracked package file"
    for item in entries:
        assert hashlib.sha256(files[item["path"]]).hexdigest() == item["sha256"], item["path"]
    assert audit["source_sha"] == firmware["checkout_sha"]
    assert firmware["uf2_sha256"] == hashlib.sha256(files["build/CPokecombasic.uf2"]).hexdigest()
    assert len(files["build/CPokecombasic.uf2"]) == firmware["uf2_bytes"] > 0
    suite = firmware.get("host_test_mode", "FULL")
    assert suite in ("FAST", "FULL")
    assert firmware["host_results"]["tests"] >= (70 if suite == "FULL" else 30)
    if firmware.get("full_validation") == "true":
        assert suite == "FULL", "FULL validation cannot use a FAST host result"
    if suite == "FAST":
        assert firmware.get("release_ready") is not True, "FAST tests are not release acceptance"
    assert all(firmware["host_results"][key] == 0 for key in ("failures", "errors", "skipped"))
    updater = files["flash-cpb.cmd"].decode("utf-8").lower()
    assert "build\\cpokecombasic.uf2" in updater, "updater/firmware layout mismatch"
    manuals = json.loads(files["docs/manuals-manifest.json"])
    assert manuals == firmware["manuals"] and manuals["version"] == ("0.98" if version=="0.99" and not current_v099 else "0.97" if version=="0.98" and not current_v098 else version)
    for manual in manuals["manuals"]:
        for key in ("source", "output"):
            assert hashlib.sha256(files[manual[key]]).hexdigest() == manual[key + "_sha256"]
        assert files[manual["output"]].startswith(b"%PDF-")
    return {"pass": True, "source_sha": firmware["checkout_sha"], "files": len(files),
            "tests": firmware["host_results"]["tests"], "build": firmware["build_number"],
            "hardware_acceptance": firmware["hardware_acceptance"]}


def read_package(path: Path) -> dict[str, bytes]:
    if path.is_dir():
        return {str(p.relative_to(path)): p.read_bytes() for p in path.rglob("*") if p.is_file()}
    with zipfile.ZipFile(path) as archive:
        names = [item.filename for item in archive.infolist() if not item.is_dir()]
        assert len(names) == len(set(names)), "duplicate ZIP entries"
        return {name: archive.read(name) for name in names}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    args = parser.parse_args()
    print(json.dumps(validate(read_package(args.package)), indent=2))


if __name__ == "__main__":
    main()
