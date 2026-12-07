"""Write reviewable identity and hashes for the firmware ZIP."""
import hashlib
import json
import os
import re
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

def apply_stage10_acceptance(root, manifest):
    path=root/"docs/release/v0.96-stage10-acceptance.json"
    if not path.is_file():
        return
    record=json.loads(path.read_text())
    assert record["stage"]==10 and record["release_ready"] is False
    assert record["stage9_hardware_acceptance"]=="PENDING"
    assert record["hardware_acceptance"] in ("PENDING", "PASS")
    assert record["hardware_timings"]==record["hardware_memory_high_water"]=="NOT_RUN"
    assert manifest["stage9_hardware_acceptance"]==record["stage9_hardware_acceptance"]
    accepted = record["hardware_acceptance"] == "PASS"
    if accepted:
        assert record.get("status") == "USER_ACCEPTED" and record.get("owner_acceptance_history")
        assert record["accepted_build"] and record["accepted_uf2_sha256"]
    matched = accepted and accepted_product_matches(root, record)
    hardware_status = "PASS" if matched else "PENDING"
    manifest.update(development_stage="v0.96 Stage 10", release_ready=False,
                    release_gate=("STAGE_10_USER_ACCEPTED; STAGE_9_ACCEPTANCE_AND_RELEASE_DECISION_PENDING"
                                  if matched else "STAGE_10_OWNER_HARDWARE_ACCEPTANCE_PENDING"),
                    hardware_acceptance=("STAGE_10_USER_ACCEPTED; STAGE_9_PENDING" if matched else "PENDING"),
                    stage10_hardware_acceptance=hardware_status,
                    hardware_timings=record["hardware_timings"],
                    hardware_memory_high_water=record["hardware_memory_high_water"],
                    stage10_baseline_commit=record["baseline_commit"],
                    stage10_baseline_tree=record["baseline_tree"],
                    stage10_owner_feedback=record["owner_feedback"],
                    program_input_footer={"width_pixels":320,"height_pixels":8,
                                          "fixed_sram_snapshot_bytes":7680,
                                          "restores_normal_bar_enabled":True,
                                          "quick_load_during_execution":False},
                    program_input_function_labels={"idle":["F1 EN/KANA","F6 HIRA/KATA"],
                        "composition_or_candidate":["F1 HIRA","F2 KATA","F3 H-KANA","F4 F-ALPHA","F5 H-ALPHA"]})
    if accepted:
        manifest["stage10_owner_acceptance"] = {
            "accepted_source": record["accepted_source"],
            "accepted_build": record["accepted_build"],
            "accepted_uf2_sha256": record["accepted_uf2_sha256"],
            "product_match": bool(matched),
            "owner_report": record["owner_acceptance_history"],
            "current_build_device_test": "NOT_RUN",
        }

def accepted_product_matches(root, record):
    if record.get("schema_version") != 1 or record.get("status") != "USER_ACCEPTED":
        return False
    paths = {"CMakeLists.txt"}
    for directory in ("src", "include", "third_party"):
        paths.update(str(p.relative_to(root)) for p in (root/directory).rglob("*") if p.is_file())
    if (root/"pico_sdk_import.cmake").is_file():
        paths.add("pico_sdk_import.cmake")
    if record.get("version") == "1.0":
        paths.add("tools/firmware_flash_guard.ld")
    expected = record.get("product_blobs", {})
    if set(expected) != paths:
        return False
    for path in paths:
        if not (root/path).is_file():
            return False
        data = (root/path).read_bytes()
        blob = hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()
        if blob != expected[path]:
            return False
    return True


def apply_owner_acceptance(root, manifest, actual_sdk):
    """Bind owner acceptance to product/SDK identity; only FULL can be release-ready."""
    version=manifest["firmware_version"]
    path=root/f"docs/release/v{version}-hardware-acceptance.json"
    if not path.is_file():
        return
    record=json.loads(path.read_text())
    matched=accepted_product_matches(root,record)
    sdk_matched=(actual_sdk.get("verified") is True
        and actual_sdk.get("commit")==record.get("pico_sdk_commit")
        and actual_sdk.get("submodules")==record.get("pico_sdk_submodules"))
    manifest["pico_sdk_identity"]=actual_sdk
    manifest["hardware_acceptance_record"]={
        "path":str(path.relative_to(root)),"sha256":hashlib.sha256(path.read_bytes()).hexdigest(),
        "accepted_source":record.get("accepted_source"),"evidence_url":record.get("evidence_url"),
        "product_match":matched,"sdk_match":sdk_matched,"publication_build_device_test":"NOT_RUN"}
    accepted=(matched and sdk_matched and record.get("version")==version
        and record.get("pico_sdk")==manifest["pico_sdk"])
    if version in ("0.98", "0.99", "1.0"):
        accepted = accepted and record.get("hardware_acceptance")=="PASS" and bool(record.get("owner_acceptance_history"))
        accepted = accepted and bool(record.get("accepted_build")) and bool(record.get("accepted_uf2_sha256"))
    if version == "1.0":
        accepted_build = str(record.get("accepted_build", ""))
        accepted_uf2_sha256 = str(record.get("accepted_uf2_sha256", ""))
        channel_match = record.get("accepted_update_channel") == manifest.get("update_channel") == "stable"
        manifest["hardware_acceptance_record"].update(
            accepted_build=record.get("accepted_build"),
            accepted_uf2_sha256=record.get("accepted_uf2_sha256"),
            channel_match=channel_match,
        )
        accepted = bool(
            accepted and channel_match
            and re.fullmatch(r"[0-9a-f]{40}", str(record.get("accepted_source", "")))
            and re.fullmatch(r"[1-9][0-9]*", accepted_build)
            and re.fullmatch(r"[0-9a-f]{64}", accepted_uf2_sha256)
        )
    manifest["release_candidate"]=True
    manifest["release_ready"]=False
    if not accepted:
        manifest["hardware_acceptance"]="PENDING"
        manifest["release_gate"]="OWNER_ACCEPTANCE_PRODUCT_OR_SDK_MISMATCH"
        if version=="0.98":
            manifest.pop("stage3_owner_acceptance",None)
            manifest["bluetooth_files"]["hardware"]="NOT_RUN"
            manifest["sd_update"]["hardware"]="NOT_RUN"
        return
    manifest["hardware_acceptance"]="FINAL CANDIDATE USER ACCEPTED; PRODUCT SOURCE MATCHED; NO NEW PUBLICATION DEVICE TEST"
    if version=="0.98":
        manifest["stage3_owner_acceptance"]={"status":"OWNER_ACCEPTED","source_sha":record["accepted_source"],
            "build":record["accepted_build"],"current_binary_device_test":"NOT_RUN",
            "scope":record["scope"],"unmeasured":record["unmeasured"]}
        manifest["bluetooth_files"]["hardware"]="OWNER_ACCEPTED"
        manifest["sd_update"]["hardware"]="OWNER_ACCEPTED"
        manifest["bluetooth_optimization"]="DEFERRED"
    full=(manifest.get("host_test_mode")=="FULL" and manifest.get("full_validation")=="true")
    manifest["release_ready"]=full
    manifest["release_candidate"]=not full
    manifest["release_gate"]=("OWNER_ACCEPTANCE_WITH_MATCHING_PRODUCT_SOURCE" if full
                              else "OWNER_ACCEPTED; FULL_VALIDATION_PENDING")


def sdk_identity(sdk):
    def git(*args):
        return subprocess.check_output(['git','-C',str(sdk),*args],text=True).strip()
    try:
        commit=git('rev-parse','HEAD')
        dirty=bool(git('status','--porcelain','--untracked-files=all','--ignore-submodules=none'))
        # Preserve each leading state marker; '+'/'-'/'U' are not accepted.
        lines=subprocess.check_output(['git','-C',str(sdk),'submodule','status','--recursive'],text=True).splitlines()
        submodules={}
        for line in lines:
            if not line:continue
            if line[0]!=' ':dirty=True
            fields=line[1:].split()
            if len(fields)<2:return {'verified':False}
            submodules[fields[1]]=fields[0]
        return {'verified':not dirty,'commit':commit,'submodules':submodules}
    except (subprocess.CalledProcessError,FileNotFoundError):
        return {'verified':False}


def main():
    root=Path(__file__).resolve().parents[1]
    uf2=root/"build/CPokecombasic.uf2"
    cases=list(ET.parse(root/"build-host/test-results.xml").getroot().iter("testcase"))
    counts={"tests":len(cases),"failures":sum(c.find("failure") is not None for c in cases),
            "errors":sum(c.find("error") is not None for c in cases),
            "skipped":sum(c.find("skipped") is not None for c in cases)}
    host_suite = "FULL" if (
        os.environ.get("FULL_VALIDATION", "true") == "true"
        or os.environ.get("PERFORMANCE_MODE", "off") == "report"
    ) else "FAST"
    assert counts["tests"] >= (70 if host_suite == "FULL" else 30), counts
    assert counts["failures"] == counts["errors"] == counts["skipped"] == 0, counts
    codegen=json.loads((root/"build/local-numeric-codegen.json").read_text())
    assert codegen["pass"] and not codegen["fma_instructions"]
    from performance_policy import load_summary, same, ACCEPTED_SHA
    mode=os.environ.get("PERFORMANCE_MODE","off")
    performance=load_summary(root/"build",mode)
    same(json.loads((root/"build/performance-status.json").read_text()),performance,"performance summary")
    if mode=="report":
        evidence_name="stage5-evidence.json" if "v093_stage5ab_compile_vm_cache" in performance.get("reports",{}) else "v093-evidence.json" if "v093_stage1_compile_vm_cache" in performance.get("reports",{}) else "stage3-evidence.json"
        evidence=json.loads((root/"build"/evidence_name).read_text())
        same(evidence["checkout_sha"],subprocess.check_output(["git","rev-parse","HEAD"],cwd=root,text=True).strip(),"measured checkout")
    inventory=json.loads((root/"build-host/test-inventory.json").read_text())
    inventory_tests=inventory.get("tests",[])
    assert len(inventory_tests)==counts["tests"],(len(inventory_tests),counts)
    assert {c.attrib["name"] for c in cases}=={t["name"] for t in inventory_tests}
    metrics=json.loads((root/"build-host/host-metrics.json").read_text())
    assert metrics["host_suite"] == host_suite, (metrics.get("host_suite"), host_suite)
    assert metrics["selected_tests"] == counts["tests"]
    assert metrics["registered_tests"] == counts["tests"] + len(metrics["not_run_tests"])
    if host_suite == "FULL":
        assert not metrics["not_run_tests"]
    checkout=subprocess.check_output(["git","rev-parse","HEAD"],cwd=root,text=True).strip()
    event=os.environ.get("GITHUB_EVENT_NAME","")
    cache=(root/"build/CMakeCache.txt").read_text()
    import re
    firmware_version=re.search(r'^RMB_VERSION:STRING=(.+)$',cache,re.M).group(1)
    update_channel=re.search(r'^CPB_UPDATE_CHANNEL:STRING=(stable|development)$',cache,re.M)
    assert firmware_version != "1.0" or update_channel, "missing firmware update channel in CMake cache"
    manuals=json.loads((root/"docs/manuals-manifest.json").read_text())
    addendum=root/"docs/development/archive/v0.94/v0.94-stage1-2-files-system-information.md"
    stage99=firmware_version=="0.99" and (root/"docs/v0.99-web-update-user-guide-ja.md").is_file()
    stage98=firmware_version=="0.98" and (root/"docs/v0.98-stage1-2-user-guide-ja.md").is_file()
    development_manuals = (firmware_version == "0.94" and manuals["version"] == "0.93" and addendum.is_file()) or (stage98 and manuals["version"]=="0.97") or (stage99 and manuals["version"]=="0.98")
    assert manuals["version"]==firmware_version or development_manuals
    for manual in manuals["manuals"]:
        for key,hash_key in (("source","source_sha256"),("output","output_sha256")):
            assert hashlib.sha256((root/manual[key]).read_bytes()).hexdigest()==manual[hash_key]
    manifest={"firmware_version":firmware_version,"event":event,"checkout_sha":checkout,
              "stage2_baseline_sha":"a4b54b596a674dfa231c45743ff977376d8b62d4",
              "stage3_components":["3A Files UI","3B compiler/VM performance","3C release preparation"],
              "accepted_stage3_sha":ACCEPTED_SHA,
              "manuals":manuals,
              "full_validation":os.environ.get("FULL_VALIDATION","false"),
              "repository":os.environ["GITHUB_REPOSITORY"],
              "branch_head_sha":os.environ["CPB_BRANCH_HEAD_SHA"],
              "tested_merge_sha":checkout if event=="pull_request" else None,
              "baseline_sha":"35367d7b6156fce92fbebbee7407261041e7af28",
              "workflow_run_id":os.environ["GITHUB_RUN_ID"],
              "build_number":os.environ["GITHUB_RUN_NUMBER"],
              "run_attempt":os.environ["GITHUB_RUN_ATTEMPT"],
              "artifact_name":os.environ["CPB_ARTIFACT_NAME"],
              "board":"pico2_w","pico_sdk":"2.3.1",
              "host_results":counts,
               "host_test_mode":host_suite,
               "host_not_run_tests":metrics["not_run_tests"],
              "local_numeric_codegen":{"pass":codegen["pass"],"fma_count":len(codegen["fma_instructions"])},
              "performance_report":performance,
              "performance_gates":performance.get("reports",{"classic":"NOT_RUN","full_compile_vm_cache":"NOT_RUN"}),
              "uf2_path":"build/CPokecombasic.uf2",
              "uf2_bytes":uf2.stat().st_size,
              "uf2_sha256":hashlib.sha256(uf2.read_bytes()).hexdigest(),
              "host_metrics":metrics}
    if update_channel:
        manifest["update_channel"] = update_channel.group(1)
    if (root/"build/v093-evidence.json").is_file():
        manifest["development_stage"]="v0.93 Stage 1 Structured BASIC Performance"
        manifest["development_baseline_sha"]="1ee0477ca8b157e8e953cb4fecf48291705f3731"
    if (root/"docs/development/archive/v0.93/v0.93-stage3a3b-math-intops.md").is_file():
        manifest["development_stage"]="v0.93 Stage 3A/3B Math Functions and Integer Operators"
        manifest["development_baseline_sha"]="84b5fbc66ae9ce99995233abd60c117e96b06b78"
        manifest["stage3_components"]=["3A Math Functions", "3B Integer / Bit Operators"]
        manifest["compiled_cache_format"]=5
        manifest["numeric_storage"]="float32"
        manifest["log_compatibility"]="LOG base 10; use LN for the v0.92 LOG behavior"
    if (root/"docs/development/archive/v0.93/v0.93-stage3c3d3e-control-data-select.md").is_file():
        manifest["development_stage"]="v0.93 Stage 3C/3D/3E Control, DATA and SELECT"
        manifest["development_baseline_sha"]="bf3aa3191e473f9ef8552985ef60936f7d551648"
        manifest["stage3_components"]=["3A Math Functions", "3B Integer / Bit Operators",
                                       "3C EXIT FOR / EXIT DO", "3D DATA / READ / RESTORE",
                                       "3E SELECT CASE"]
        manifest["compiled_cache_format"]=6
    if (root/"docs/development/archive/v0.93/v0.93-stage4-hardware-stability.md").is_file():
        manifest["development_stage"]="v0.93 Stage 4 PicoCalc Hardware Stability"
        manifest["development_baseline_sha"]="29991481e38b22e3e4d8b8b4004b953c96d61c25"
        manifest["hardware_acceptance"]="PENDING USER HARDWARE TESTS"
        manifest["keyboard_bios_update_required"]=False
    if (root/"docs/development/archive/v0.93/v0.93-stage5ab-performance-integer-research.md").is_file():
        manifest["development_stage"]="v0.93 Stage 5A/5B Integer Research and VM Performance"
        manifest["development_baseline_sha"]="d2449c38971d9b04c777252ffe29ecc60bb6cffa"
        manifest["integer_for_experiment"]=False
        manifest["compiled_cache_format"]=6
        manifest["stage5c_integer_type"]="NOT IMPLEMENTED; DEFER pending RP2350 measurements"
    if manuals["version"] == "0.93" and (root/"docs/release/archive/v0.93/v0.93-release-checklist.md").is_file():
        manifest["development_stage"]="v0.93 Stage 6 Documentation and Release Candidate"
        manifest["development_baseline_sha"]="8a774c112bdcae4a5c57e8f6ffe150bf3f5153c0"
        manifest["hardware_acceptance"]="IMPLEMENTATION STAGES 1-5D USER ACCEPTED; NO NEW HARDWARE TEST IN STAGE 6"
    if (root/"docs/development/archive/v0.93/v0.93-additional-a1-wifi-retry-settle.md").is_file():
        manifest["development_stage"]="v0.93 Additional A-1 Wi-Fi Retry and Profile Connection"
        manifest["development_baseline_sha"]="fc978558110b73367982f34555c2ee4df9c484cf"
        manifest["hardware_acceptance"]="PENDING USER A-1 HARDWARE TESTS"
        manifest["wifi_radio_settle_timeout_ms"]=2000
        manifest["wifi_add_mode"]="CONNECT_THEN_SAVE"
        manifest["wifi_scan_completion_mode"]="OBSERVE_THEN_DRAIN"
        manifest["wifi_scan_drain_timeout_ms"]=10000
        manifest["ntp_failure_notification"]="MENU_WARNING_KEEP_WIFI"
    if development_manuals and not stage98 and not stage99:
        manifest["development_stage"]="v0.94 Stage 1+2 Files Input and System Information"
        manifest["development_baseline_sha"]="840129a5601578d10cf71c2059a035d7c3bcbc7b"
        manifest["stage3_components"]=["Stage 1 Playback input ownership", "Stage 2 Files UI", "System Information diagnostics"]
        manifest["hardware_acceptance"]="PENDING USER HARDWARE TESTS"
        manifest["release_candidate"]=False
        manifest["manuals_status"]="v0.93 baseline plus v0.94 development addendum"
        manifest["development_addendum"]={"path":str(addendum.relative_to(root)),"sha256":hashlib.sha256(addendum.read_bytes()).hexdigest()}
    stage3=root/"docs/development/archive/v0.94/v0.94-stage3-image-io.md"
    if development_manuals and not stage98 and not stage99 and stage3.is_file():
        manifest["development_stage"]="v0.94 Stage 3 Image I/O"
        manifest["development_baseline_sha"]="9e6cc7e0cbf996305a8ce03529be25f1743e63d3"
        manifest["stage3_components"]=["LOADIMAGE", "SAVEIMAGE / SAVE IMAGE compatibility", "Program / image I/O separation"]
        manifest["manuals_status"]="v0.93 baseline with v0.94 Stage 3 image I/O supplement"
        manifest["development_addendum"]={"path":str(stage3.relative_to(root)),"sha256":hashlib.sha256(stage3.read_bytes()).hexdigest()}
    stage46=root/"docs/development/archive/v0.94/v0.94-stage4-6-diagnostics-editor.md"
    if development_manuals and not stage98 and not stage99 and stage46.is_file():
        manifest["development_stage"]="v0.94 Stage 4-6 Error / Editor / Diagnostics"
        manifest["development_baseline_sha"]="2b6853c1788fe143f736782f437c5b85a72f7dd9"
        manifest["stage4_6_components"]=["Error Context / Last Error", "Structured auto-indent / Error-to-Editor", "Read-only Diagnostics / USB Serial Report"]
        manifest["manuals_status"]="v0.93 baseline with v0.94 Stage 3 and Stage 4-6 supplements"
        manifest["development_addendum"]={"path":str(stage46.relative_to(root)),"sha256":hashlib.sha256(stage46.read_bytes()).hexdigest()}
    stage789=root/"docs/development/archive/v0.94/v0.94-stage7-9-program-protection.md"
    if development_manuals and not stage98 and not stage99 and stage789.is_file():
        manifest["development_stage"]="v0.94 Stage 7-9 Build / Daily BASIC / Program Protection"
        manifest["development_baseline_sha"]="5fe98847bf18b867c4f938c6faa5c03b735f6ea6"
        manifest["stage7_9_components"]=["Manual-only keyboard recovery workflow", "Daily string / RTC functions",
            "Shared unsaved changes guard", "INFO / LASTERROR"]
        manifest["manuals_status"]="v0.93 baseline with v0.94 Stage 1-9 development supplements"
        manifest["development_addendum"]={"path":str(stage789.relative_to(root)),"sha256":hashlib.sha256(stage789.read_bytes()).hexdigest()}
    if firmware_version == "0.94" and manuals["version"] == "0.94":
        stage1011=root/"docs/development/archive/v0.94/v0.94-stage10-11-stability-release.md"
        assert stage1011.is_file()
        manifest["development_stage"]="v0.94 Stage 10-11 Stability / Release Candidate"
        manifest["development_baseline_sha"]="5d59da6d114343356c729616c1d7815548d43a1d"
        manifest["manuals_status"]="v0.94 current manuals; immutable historical v0.92 retained"
        manifest["release_candidate"]=True
        manifest["release_ready"]=False
        manifest["hardware_acceptance"]="STAGES 1-9 USER ACCEPTED; FINAL SOAK / SMOKE PENDING"
        manifest["release_gate"]="FINAL_HARDWARE_SOAK_AND_SMOKE_PENDING"
        manifest["development_addendum"]={"path":str(stage1011.relative_to(root)),"sha256":hashlib.sha256(stage1011.read_bytes()).hexdigest()}
        evidence=json.loads((root/"build/stability-evidence.json").read_text())
        assert evidence["host_stability_pass"] and evidence["hardware_status"] == "NOT_RUN"
        manifest["stability_evidence"]=evidence
    if firmware_version == "0.95":
        stage=root/"docs/development/archive/v0.95/v0.95-stage8-release-readiness.md"
        assert stage.is_file() and manuals["version"] == "0.95"
        manifest["development_stage"]="v0.95 Stage 8 Release Readiness"
        manifest["development_baseline_sha"]="a83a868b7f71835eedbe7eb2c177afc3d2476221"
        manifest["manuals_status"]="v0.95 development manuals; historical v0.92/v0.94 retained"
        manifest["release_candidate"]=True
        manifest["release_ready"]=False
        manifest["hardware_acceptance"]="STAGE_8_PENDING; STAGE_1_6_USER_REPORTED_PASSED; V0.94 ACCEPTANCE DOES NOT APPLY"
        manifest["release_gate"]="STAGE_8_HARDWARE_AND_PERFORMANCE_ACCEPTANCE_PENDING"
        manifest["numeric_storage"]={"Single":"float32","Double":"float64","Integer":"int32","String":"existing"}
        manifest["stage5c_integer_type"]="IMPLEMENTED AS NATIVE INT32 IN V0.95 STAGE 1+2; OLD FOR EXPERIMENT DISABLED"
        manifest["compiled_cache_format"]=9
        manifest["development_addendum"]={"path":str(stage.relative_to(root)),"sha256":hashlib.sha256(stage.read_bytes()).hexdigest()}
        double_codegen=json.loads((root/"build/double-codegen.json").read_text())
        assert double_codegen["pass"]
        manifest["double_codegen"]=double_codegen
        if mode=="report":
            timing=json.loads((root/"build/stage8-timing.json").read_text())
            assert timing["correctness"]=="PASS" and len(timing["kernels"])==12
            assert timing["source_shas"]["current"]==manifest["branch_head_sha"]
            memory=json.loads((root/"build/stage8-memory.json").read_text())
            manifest["stage8_evidence"]={
                "host_correctness":"PASS",
                "timing_scope":timing["scope"],
                "single_warnings":[k for k,v in timing["kernels"].items() if v["timing_status"]=="WARN"],
                "single_investigate":[k for k,v in timing["kernels"].items() if v["investigate"]],
                "runtime_sram":memory["runtime_sram_watermark"],
                "runtime_psram":memory["runtime_psram_watermark"],
                "runtime_stack":memory["runtime_stack_watermark"]}
    if firmware_version in ("0.96", "0.97", "0.98", "0.99", "1.0"):
        stage=root/"docs/development/archive/v0.96/v0.96-stage8.md"
        assert stage.is_file() and (manuals["version"] == firmware_version or stage98 or stage99)
        manifest["development_addendum"]={"path":str(stage.relative_to(root)),"sha256":hashlib.sha256(stage.read_bytes()).hexdigest()}
        manifest.update(development_stage="v0.96 Stage 8", release_candidate=True,
                        release_ready=False, hardware_acceptance="PENDING",
                        release_gate="STAGE_8_OWNER_HARDWARE_ACCEPTANCE_PENDING",
                        compiled_cache_format=10, string_encoding="UTF-8",
                        string_positions="Unicode code point; 1-origin",
                        runtime_screen_modes=["LEGACY","TEXT16"])
        manifest["fonts"]=json.loads((root/"fonts/CPB/FONTS/manifest.json").read_text())
        manifest["font_format"]="CPF16 v1"
        manifest["font_firmware_embedded"]=False
        manifest["stage7_hardware_acceptance"]="USER_ACCEPTED 2026-10-08; owner said stage 7 is OK"
        manifest["dictionary"]=json.loads((root/"dictionaries/manifest.json").read_text())
        manifest["dictionary_firmware_embedded"]=False
        manifest["ime_forms"]=["Hiragana","Katakana","HalfKatakana","FullAlpha","HalfAlpha"]
        manifest["text16_halfwidth_kana_columns"]=1
        manifest["double_codegen"]=json.loads((root/"build/double-codegen.json").read_text())
        assert manifest["double_codegen"]["pass"]
        stage9=root/"docs/release/v0.96-stage9-acceptance.json"
        if stage9.is_file():
            record=json.loads(stage9.read_text())
            assert record["stage"]==9 and record["hardware_acceptance"]=="PENDING"
            assert record["release_ready"] is False
            # Keep internal Stage 9 evidence in the separate hardware kit.
            manifest.pop("development_addendum",None)
            manifest.update(development_stage="v0.96 Stage 9",
                            release_gate="STAGE_9_OWNER_HARDWARE_ACCEPTANCE_PENDING",
                            stage9_hardware_acceptance=record["hardware_acceptance"],
                            stage8_owner_report=record["previous_stage_owner_report"],
                            hardware_timings=record["hardware_timings"],
                            hardware_memory_high_water=record["hardware_memory_high_water"])
            manifest["input_contexts"]={"basic_prompt":"Starts English; Ctrl+Space toggles Kana Kanji; Serial UTF-8 retained",
                                        "editor":"Editor preferences", "string_input":"Program Input preferences",
                                        "numeric_input":"English"}
            manifest["ime_hotkey"]="Ctrl+Space: English to Kana Kanji; kana mode to English"
            manifest["stage9_candidate_revision"]=record.get("candidate_revision","initial")
            manifest["stage9_owner_feedback"]=record.get("stage9_owner_feedback",{})
            manifest["stage9_owner_feedback_history"]=record.get("stage9_owner_feedback_history",[])
            manifest["editor_f1_action"]="Save when no composition; Hiragana form while composing"
            manifest["dictionary_choices"]=["SKK_M.CPD","SKK_L.CPD"]
            manifest["optional_dictionary"]=json.loads((root/"optional-dictionaries/manifest.json").read_text())
            certificate=root/"include/kana_dictionary_trusted.hpp"
            assert {"v096-dictionary-certificate-test","v096-dictionary-trust-gate"} <= {
                case.attrib["name"] for case in cases}
            proof_path="build-host/dictionary-trust-proof.json"
            proof=json.loads((root/proof_path).read_text())
            assert proof["schema"]=="cpb-dictionary-trust-proof-v1"
            assert proof["validation_mode"]=="Full" and proof["full_production_validation"]=="PASS"
            assert proof["embedded_certificate"]["sha256"]==hashlib.sha256(certificate.read_bytes()).hexdigest()
            for asset in proof["assets"]:
                assert asset["full_production_validation"]==asset["python_sha256_match"]==asset["embedded_identity_match"]=="PASS"
                assert hashlib.sha256((root/asset["path"]).read_bytes()).hexdigest()==asset["sha256"]
            for source in proof["parser_sources"]:
                assert hashlib.sha256((root/source["path"]).read_bytes()).hexdigest()==source["sha256"]
            manifest["dictionary_validation"]={
                "format":"CPBDICT v1", "backend":"portable software SHA-256",
                "trusted_certificate_sha256":hashlib.sha256(certificate.read_bytes()).hexdigest(),
                "trusted_assets":[{key:asset[key] for key in ("output_path","output_bytes","output_sha256")}
                    for asset in (manifest["dictionary"],manifest["optional_dictionary"])],
                "full_production_proof_gate":"v096-dictionary-trust-gate",
                "full_production_proof":"PASS",
                "proof_path":proof_path,
                "proof_sha256":hashlib.sha256((root/proof_path).read_bytes()).hexdigest(),
                "fallback":"Full CRC, UTF-8, ordering and candidate/region bounds",
                "cooperative_budget":{"bytes":4096,"reads":8,"candidates":32},
                "cancellation":"Esc; publish only after successful validation",
            }
            block_proof=proof.get("block_certificate")
            if block_proof:
                assert block_proof["generation"]=="AFTER_PRODUCTION_FULL"
                assert hashlib.sha256((root/block_proof["path"]).read_bytes()).hexdigest()==block_proof["sha256"]
                supplement="docs/dictionary-validation-ja.md"
                manifest["dictionary_validation"].update(
                    runtime="CERTIFIED_BLOCKS_FOR_KNOWN_FULL_FOR_CUSTOM",
                    block_bytes=block_proof["block_bytes"],
                    block_certificate_sha256=block_proof["sha256"],
                    selection="REUSE_VALID_SESSION_METADATA",recheck="FORCED_FULL",
                    background="BOUNDED_IDLE",new_sd_reads="VERIFY_BEFORE_USE",
                    manual_supplement={"path":supplement,"sha256":hashlib.sha256((root/supplement).read_bytes()).hexdigest()},
                )
            manifest["dictionary_search"]="exact first, longest kana stem first, deduplicated stable pages"
            manifest["files_home_action"]="Toggle popup; use Go to Root for root navigation"
        if firmware_version == "0.96" and (root/"docs/release/v0.96-stage10-acceptance.json").is_file():
            assert "v096-program-input-display-test" in {case.attrib["name"] for case in cases}
            apply_stage10_acceptance(root,manifest)
    if firmware_version == "0.97":
        stage=root/"docs/development/archive/v0.97/v0.97-stage3.md"
        assert stage.is_file() and manuals["version"] == "0.97"
        manifest.update(development_stage="v0.97 Stage 3", release_candidate=True,
                        release_ready=False, hardware_acceptance="PENDING",
                        release_gate="STAGE_3_OWNER_HARDWARE_ACCEPTANCE_PENDING",
                        compiled_cache_format=10, string_encoding="UTF-8",
                        runtime_screen_modes=["LEGACY","TEXT16"])
        manifest["development_addendum"]={"path":str(stage.relative_to(root)),"sha256":hashlib.sha256(stage.read_bytes()).hexdigest()}
    if stage98:
        stage=root/"docs/v0.98-stage1-2-user-guide-ja.md"
        manifest.update(development_stage="v0.98 Stage 1-2",release_candidate=True,release_ready=False,
            hardware_acceptance="PENDING",release_gate="STAGE_1_2_OWNER_HARDWARE_ACCEPTANCE_PENDING",
            compiled_cache_format=10,manual_status=("CURRENT_V0.98_MANUALS" if manuals["version"]=="0.98" else "V0.97_PDF_WITH_V0.98_STAGE_MANUAL_DRAFT"),
            dependency_pr=94,dependency_head="2e923239668fa8294bab3b65780c1c2e351152a1",
            sd_update={"format":"NORMAL_UF2", "signature_authentication":False,
                "image_limit_bytes":0x3fd000,"physical_flash_bytes":4194304,
                "preserved_tlv_offset":0x3fd000,"preserved_tlv_bytes":8192,"reserved_tail_bytes":4096,"recovery":"USB BOOTSEL","hardware":"NOT_RUN"},
            bmp_preview={"bits":24,"compression":"BI_RGB","dib_sizes":[40,108,124],"scaling":"NEAREST_NEIGHBOUR_FIT"})
        manifest["development_addendum"]={"path":str(stage.relative_to(root)),"sha256":hashlib.sha256(stage.read_bytes()).hexdigest()}
        assert {"v098-uf2-update-test","v098-bmp-preview-test","v098-scroll-test"} <= {case.attrib["name"] for case in cases}
        manifest["manuals_status"]=manifest["manual_status"]
        manifest["text16_scroll_host"]=json.loads((root/"build/v098-scroll-host-performance.json").read_text())
        manifest["updater_ram_audit"]=json.loads((root/"build/v098-updater-ram.json").read_text())
        assert manifest["text16_scroll_host"]["correctness"]==manifest["updater_ram_audit"]["status"]=="PASS"
    if stage98 and (root/"docs/v0.98-stage3-user-guide-ja.md").is_file():
        paths=["docs/v0.98-stage1-2-user-guide-ja.md","docs/v0.98-stage3-user-guide-ja.md"]
        manifest["manual_supplements"]=[{"path":p,"sha256":hashlib.sha256((root/p).read_bytes()).hexdigest()} for p in paths]
        manifest["development_addendum"]=manifest["manual_supplements"][1]
        manifest.update(development_stage="v0.98 Stage 1-3",release_candidate=True,release_ready=False,
            hardware_acceptance="PENDING",release_gate="STAGE_3_OWNER_HARDWARE_ACCEPTANCE_PENDING",
            predecessor_pr=95,predecessor_head="5a52281e7ff69a375016e57753a7ef71a90d7054",
            stage1_2_owner_acceptance={"status":"OWNER_ACCEPTED", "source_sha":"d6b52bd08f31052b6c6eaa706a2d160ee7f78fa0", "build":"991", "current_binary_device_test":"NOT_RUN"},
            bluetooth_files={"transport":"CLASSIC_OPP", "service_uuid":"0x1105", "single_file":True,
                "file_limit_bytes":33554432,"ascii_path_capacity_bytes":80,"obex_packet_bytes":1024,"queue_bytes":4096,
                "keyboard_coexistence":"EXPLICIT_TEMPORARY_DISCONNECT", "receive_publication":"SAFE_FILE_TRANSACTION",
                "hardware":"NOT_RUN", "windows_mac_interoperability":"NOT_RUN", "throughput":"NOT_RUN", "stack_high_water":"NOT_RUN"})
        assert {"v098-bluetooth-opp-test","v098-bluetooth-files-test","v098-bluetooth-files-ui-test"} <= {case.attrib["name"] for case in cases}
        manifest["bluetooth_static_budget"]=json.loads((root/"build/v098-bluetooth-memory.json").read_text())
        assert manifest["bluetooth_static_budget"]["status"]=="PASS"
    if stage99 or firmware_version == "1.0":
        assert {"v099-web-update-test","v099-tls-certificate-test","v098-uf2-update-test"} <= {case.attrib["name"] for case in cases}
        paths=[f"docs/v{firmware_version}-web-update-user-guide-ja.md"]
        manifest["manual_supplements"]=[{"path":p,"sha256":hashlib.sha256((root/p).read_bytes()).hexdigest()} for p in paths]
        manifest["development_addendum"]=manifest["manual_supplements"][0]
        current_manuals = f"CURRENT_V{firmware_version}_MANUALS"
        manual_status = current_manuals if manuals["version"] == firmware_version else "V0.98_PDF_WITH_V0.99_WEB_UPDATE_SUPPLEMENT"
        pending_gate = "STABLE_OWNER_HARDWARE_ACCEPTANCE_PENDING" if firmware_version == "1.0" else "V099_OWNER_HARDWARE_ACCEPTANCE_PENDING"
        manifest.update(development_stage="v1.0 Stable candidate" if firmware_version == "1.0" else "v0.99 Stage 1-6",
            release_candidate=True,release_ready=False,
            hardware_acceptance="PENDING",release_gate=pending_gate,
            development_baseline_sha="31a79dd819612e4e40043c08a8b3a12a0184b9df",
            manual_status=manual_status, manuals_status=manual_status,
            web_update={"schema":"cpb-update-v3-development/v2-stable","channels":["stable","development"],
                "development_encryption":"HPKE-X25519-HKDF-SHA256-ChaCha20Poly1305-v1",
                "development_key_file":"/CPB/KEYS/DEVKEY.BIN", "plaintext_development_fallback":False,
                "tls":"MBEDTLS_3.6.6_TLS1.2_VERIFY_REQUIRED", "hostname_verification":True,
                "signature_authentication":True, "signature_algorithm":"Ed25519", "signing_key_id":"cpb-ed25519-2026-01", "maximum_redirects":4,
                "manifest_limit_bytes":8192,"uf2_limit_bytes":8388608,
                "tls_allocation_limit_bytes":131072,"flash_writer":"EXISTING_SD_UPDATER",
                "hardware":"NOT_RUN","throughput":"NOT_RUN","heap_high_water":"NOT_RUN","stack_high_water":"NOT_RUN"})
        manifest["updater_ram_audit"]=json.loads((root/"build/v098-updater-ram.json").read_text())
        manifest["web_update_memory"]=json.loads((root/"build/v099-web-memory.json").read_text())
        assert manifest["updater_ram_audit"]["status"]==manifest["web_update_memory"]["status"]=="PASS"
    acceptance_path=root/f"docs/release/v{firmware_version}-hardware-acceptance.json"
    if acceptance_path.is_file():
        sdk_path=re.search(r'^PICO_SDK_PATH(?::[^=]+)?=(.+)$',cache,re.M)
        sdk=Path(sdk_path.group(1)) if sdk_path else root/'pico-sdk'
        apply_owner_acceptance(root,manifest,sdk_identity(sdk))
    text=json.dumps(manifest,ensure_ascii=False,indent=2)+"\n"
    (root/"build/firmware-manifest.json").write_text(text)
    print(text)
if __name__=="__main__":main()

