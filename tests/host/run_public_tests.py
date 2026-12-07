#!/usr/bin/env python3
"""Run the public host regressions and verify CTest and JUnit inventories."""

import argparse
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / "tests/host"
BUILD = ROOT / "build-host"
REMOVED_TRANSPORT = re.compile(rb"BLUETOOTH_SERIAL|Serial Port Profile|SPP Test Terminal|Bluetooth Console")


def public_inventory():
    names = json.loads((HOST / "public-test-inventory.json").read_text(encoding="utf-8"))
    if not names or names != sorted(set(names)):
        raise RuntimeError("Public test inventory must be nonempty, sorted and unique")
    return set(names)


def verify_names(actual, expected):
    if len(actual) != len(set(actual)) or set(actual) != expected:
        raise RuntimeError(
            f"Public test inventory mismatch: missing={sorted(expected - set(actual))}, "
            f"unexpected={sorted(set(actual) - expected)}, total={len(actual)}"
        )

def check_removed_transport():
    # The current firmware retains RFCOMM for Bluetooth OPP file transfer.
    for directory in (ROOT / "include", ROOT / "src"):
        if not directory.is_dir():
            raise FileNotFoundError(directory)
        for path in sorted(directory.rglob("*")):
            if path.is_file() and REMOVED_TRANSPORT.search(path.read_bytes()):
                raise RuntimeError(f"Removed Bluetooth serial console transport in {path.relative_to(ROOT)}")


def run(expected):
    dictionary = ROOT / "optional-dictionaries/CPB/DICT/SKK_L.CPD"
    if not dictionary.is_file():
        subprocess.run([sys.executable, "tools/build_cpd.py", "--build-large"], cwd=ROOT, check=True)
    subprocess.run(["cmake", "-S", str(HOST), "-B", str(BUILD), "-G", "Ninja"], cwd=ROOT, check=True)
    compile_entries = json.loads((BUILD / "compile_commands.json").read_text(encoding="utf-8"))
    if not compile_entries:
        raise RuntimeError("Public host build has no compilation entries")
    for entry in compile_entries:
        arguments = entry.get("arguments") or shlex.split(entry["command"])
        if "-UNDEBUG" not in arguments or not any("assertions_enabled.hpp" in arg for arg in arguments):
            raise RuntimeError(f"Missing host assertion guard: {entry['file']}")

    output = subprocess.check_output(
        ["ctest", "--test-dir", str(BUILD), "--show-only=json-v1"], cwd=ROOT, text=True
    )
    inventory = json.loads(output)["tests"]
    verify_names([test["name"] for test in inventory], expected)
    for test in inventory:
        properties = {item["name"]: item["value"] for item in test["properties"]}
        if properties.get("DISABLED") or not properties.get("RUN_SERIAL"):
            raise RuntimeError(f"Disabled or non-serial public test: {test['name']}")
    (BUILD / "public-test-inventory.json").write_text(output, encoding="utf-8")
    jobs = int(os.environ.get("CPB_HOST_JOBS", "2"))
    if jobs < 1:
        raise ValueError("CPB_HOST_JOBS must be positive")
    subprocess.run(["cmake", "--build", str(BUILD), "--parallel", str(jobs)], cwd=ROOT, check=True)
    report = BUILD / "test-results.xml"
    subprocess.run(
        ["ctest", "--test-dir", str(BUILD), "--parallel", "1", "--output-on-failure",
         "--no-tests=error", "--output-junit", str(report)],
        cwd=ROOT,
        check=True,
    )
    cases = list(ET.parse(report).iter("testcase"))
    verify_names([case.attrib["name"] for case in cases], expected)
    if any(case.find(tag) is not None for case in cases for tag in ("failure", "error", "skipped")):
        raise RuntimeError("Public JUnit contains a failed or unexecuted test")
    print(f"Public host regression: {len(cases)} passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true", help="Only verify the checked-in inventory")
    parser.add_argument("--check-removed-transport", action="store_true")
    args = parser.parse_args()
    if args.check_removed_transport:
        check_removed_transport()
        return
    expected = public_inventory()
    if args.self_test:
        print(f"Public host inventory: {len(expected)} tests")
    else:
        run(expected)


if __name__ == "__main__":
    main()
