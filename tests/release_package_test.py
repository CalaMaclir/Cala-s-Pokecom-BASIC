"""Exercise package and ZIP integrity checks with corruption/inclusion failures."""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('package_check', ROOT/'tools/validate_release_package.py')
module = importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
sha = lambda data: hashlib.sha256(data).hexdigest()
files = {'build/CPokecombasic.uf2': b'fixture firmware',
         'flash-cpb.cmd': b'set UF2=%~dp0build\\CPokecombasic.uf2',
         'README.md': b'0.95', 'README.en.md': b'0.95'}
manuals = []
for name in ('Install', 'System', 'Reference'):
    source, output = f'docs/{name}.md', f'docs/{name}.pdf'
    files[source], files[output] = b'0.95 manual', b'%PDF-fixture'
    manuals.append({'source': source, 'output': output,
                    'source_sha256': sha(files[source]), 'output_sha256': sha(files[output])})
manifest = {'version': '0.95', 'manuals': manuals}
files['docs/manuals-manifest.json'] = json.dumps(manifest).encode()
for name in ('release-notes', 'release-checklist', 'known-limitations'):
    files[f'docs/release/v0.95-{name}.md'] = b'0.95'
firmware = {'firmware_version': '0.95', 'checkout_sha': 'a'*40, 'manuals': manifest,
            'uf2_sha256': sha(files['build/CPokecombasic.uf2']), 'uf2_bytes': len(files['build/CPokecombasic.uf2']),
            'host_results': {'tests': 71, 'failures': 0, 'errors': 0, 'skipped': 0},
            'build_number': 'fixture', 'hardware_acceptance': 'PENDING'}
files['build/firmware-manifest.json'] = json.dumps(firmware).encode()
audit = {'source_sha': firmware['checkout_sha'], 'files':
         [{'path': name, 'sha256': sha(data)} for name, data in files.items()]}
files['build/package-audit.json'] = json.dumps(audit).encode()
assert module.validate(files)['pass']

def reject(bad):
    try: module.validate(bad)
    except (AssertionError, KeyError): pass
    else: raise AssertionError('invalid package accepted')

for name in ('inner.zip', '../escaped', '/absolute', 'back\\slash', 'build/debug.elf',
             'build/firmware.map', 'build/object.o', 'build/keyboard-i2c-recovery.uf2',
             'build/CPokecombasic-editor-perf.uf2', 'testbas/internal.bas', 'untracked.txt'):
    reject({**files, name: b'bad'})
for name in ('flash-cpb.cmd', 'build/CPokecombasic.uf2', 'docs/System.pdf', 'README.md'):
    reject({**files, name: b'corruption'})
reject({name: data for name, data in files.items() if name != 'flash-cpb.cmd'})

# Validate the previous package format too; reject unsupported or mismatched manuals.
def version_fixture(version, manual_version=None):
    result = {name.replace('v0.95-', f'v{version}-'): data for name, data in files.items()
              if name != 'build/package-audit.json'}
    revised_manuals = {**manifest, 'version': manual_version or version}
    revised_firmware = {**firmware, 'firmware_version': version, 'manuals': revised_manuals}
    result['docs/manuals-manifest.json'] = json.dumps(revised_manuals).encode()
    result['build/firmware-manifest.json'] = json.dumps(revised_firmware).encode()
    revised_audit = {'source_sha': revised_firmware['checkout_sha'], 'files':
                     [{'path': name, 'sha256': sha(data)} for name, data in result.items()]}
    result['build/package-audit.json'] = json.dumps(revised_audit).encode()
    return result

assert module.validate(version_fixture('0.94'))['pass']
assert module.validate(version_fixture('0.96'))['pass']
assert module.validate(version_fixture('0.97'))['pass']
reject(version_fixture('0.98'))
reject(version_fixture('0.97', '0.96'))
reject(version_fixture('0.96', '0.95'))
reject(version_fixture('0.95', '0.94'))

# A Stage package keeps verified v0.97 PDFs plus the explicit v0.98 draft;
# an arbitrary manual mismatch or a Release Ready claim must still fail.
stage=version_fixture('0.98','0.97')
stage_firmware=json.loads(stage['build/firmware-manifest.json'])
stage_firmware.update(release_ready=False,manual_status='V0.97_PDF_WITH_V0.98_STAGE_MANUAL_DRAFT')
stage['build/firmware-manifest.json']=json.dumps(stage_firmware).encode()
stage['docs/v0.98-stage1-2-user-guide-ja.md']=b'Stage manual source'
stage['build/package-audit.json']=json.dumps({'source_sha':stage_firmware['checkout_sha'],'files':
    [{'path':name,'sha256':sha(data)} for name,data in stage.items() if name!='build/package-audit.json']}).encode()
assert module.validate(stage)['pass']
reject({name:data for name,data in stage.items() if name!='docs/v0.98-stage1-2-user-guide-ja.md'})
stage_firmware['release_ready']=True
reject({**stage,'build/firmware-manifest.json':json.dumps(stage_firmware).encode()})

# Stage 3 requires its independent hardware gate and verified manual supplement.
stage3=dict(stage);stage3['docs/v0.98-stage3-user-guide-ja.md']=b'Bluetooth manual'
s3=json.loads(stage3['build/firmware-manifest.json'])
s3.update(release_gate='STAGE_3_OWNER_HARDWARE_ACCEPTANCE_PENDING',
    bluetooth_files={'transport':'CLASSIC_OPP','service_uuid':'0x1105','hardware':'NOT_RUN','throughput':'NOT_RUN','stack_high_water':'NOT_RUN','file_limit_bytes':33554432},
    bluetooth_static_budget={'status':'PASS','new_fixed_bytes':8192},sd_update={'image_limit_bytes':0x3fd000},
    manual_supplements=[{'path':'docs/v0.98-stage3-user-guide-ja.md','sha256':sha(stage3['docs/v0.98-stage3-user-guide-ja.md'])}])
stage3['build/firmware-manifest.json']=json.dumps(s3).encode()
stage3['build/package-audit.json']=json.dumps({'source_sha':s3['checkout_sha'],'files':
    [{'path':n,'sha256':sha(d)} for n,d in stage3.items() if n!='build/package-audit.json']}).encode()
assert module.validate(stage3)['pass']
reject({n:d for n,d in stage3.items() if n!='docs/v0.98-stage3-user-guide-ja.md'})
for mutation in ({'release_ready':True},{'release_gate':'READY'},{'bluetooth_static_budget':{'status':'PASS','new_fixed_bytes':8193}}):
    reject({**stage3,'build/firmware-manifest.json':json.dumps({**s3,**mutation}).encode()})

# Preliminary FAST ZIP verifies current UF2 and hashes, but is not FULL acceptance.
# The final v0.98 edition needs a bound owner record and FULL; historical draft
# rejection tests above remain unchanged. Re-audit each mutation so the intended
# acceptance rule, rather than a stale package hash, must reject it.
accepted=dict(stage3)
am=json.loads(accepted['docs/manuals-manifest.json']);am['version']='0.98'
accepted['docs/manuals-manifest.json']=json.dumps(am).encode()
ar={'schema_version':1,'version':'0.98','status':'USER_ACCEPTED','hardware_acceptance':'PASS',
    'accepted_source':'b'*40,'accepted_build':1016,'accepted_uf2_sha256':'c'*64,
    'product_blobs':{'CMakeLists.txt':'d'*40},'owner_acceptance_history':['owner accepted']}
ar_path='docs/release/v0.98-hardware-acceptance.json'
accepted[ar_path]=json.dumps(ar).encode()
af={**s3,'manuals':am,'manual_status':'CURRENT_V0.98_MANUALS','release_ready':True,
    'full_validation':'true','host_test_mode':'FULL','release_gate':'OWNER_ACCEPTANCE_WITH_MATCHING_PRODUCT_SOURCE',
    'hardware_acceptance':'FINAL CANDIDATE USER ACCEPTED; PRODUCT SOURCE MATCHED; NO NEW PUBLICATION DEVICE TEST',
    'bluetooth_files':{**s3['bluetooth_files'],'hardware':'OWNER_ACCEPTED'},
    'hardware_acceptance_record':{'path':ar_path,'sha256':sha(accepted[ar_path]),
        'accepted_source':ar['accepted_source'],'product_match':True,'sdk_match':True}}
def repack(content, firmware_record):
    content={**content,'build/firmware-manifest.json':json.dumps(firmware_record).encode()}
    content['build/package-audit.json']=json.dumps({'source_sha':firmware_record['checkout_sha'],'files':
        [{'path':n,'sha256':sha(d)} for n,d in content.items() if n!='build/package-audit.json']}).encode()
    return content
assert module.validate(repack(accepted,af))['pass']
for mutation in ({'full_validation':'false','host_test_mode':'FAST'},
                 {'hardware_acceptance_record':{**af['hardware_acceptance_record'],'sdk_match':False}},
                 {'hardware_acceptance_record':{**af['hardware_acceptance_record'],'product_match':False}},
                 {'hardware_acceptance_record':{**af['hardware_acceptance_record'],'accepted_source':'wrong'}},
                 {'bluetooth_static_budget':{'status':'PASS','new_fixed_bytes':8193}}):
    reject(repack(accepted,{**af,**mutation}))
bad_record=json.dumps({**ar,'owner_acceptance_history':[]}).encode()
reject(repack({**accepted,ar_path:bad_record},{**af,'hardware_acceptance_record':{
    **af['hardware_acceptance_record'],'sha256':sha(bad_record)}}))
assert module.validate(repack(accepted,{**af,'release_ready':False,'full_validation':'false',
    'host_test_mode':'FAST','release_gate':'OWNER_ACCEPTED; FULL_VALIDATION_PENDING'}))['pass']

fast=version_fixture('0.97')
fast_manifest=json.loads(fast['build/firmware-manifest.json'])
fast_manifest.update(full_validation='false',host_test_mode='FAST',
                     host_results={'tests':45,'failures':0,'errors':0,'skipped':0})
fast['build/firmware-manifest.json']=json.dumps(fast_manifest).encode()
fast['build/package-audit.json']=json.dumps({'source_sha':fast_manifest['checkout_sha'],
    'files':[{'path':n,'sha256':sha(d)} for n,d in fast.items()
             if n!='build/package-audit.json']}).encode()
assert module.validate(fast)['pass']
reject({**fast,'build/firmware-manifest.json':
        json.dumps({**fast_manifest,'full_validation':'true'}).encode()})
reject({**fast,'build/firmware-manifest.json':
        json.dumps({**fast_manifest,'host_results':{**fast_manifest['host_results'],'tests':29}}).encode()})

with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)/'artifact.zip'
    with zipfile.ZipFile(path, 'w') as archive:
        for name, data in files.items(): archive.writestr(name, data)
    assert module.validate(module.read_package(path))['pass']
    # One extraction with the original relative layout, then revalidate all hashes.
    with zipfile.ZipFile(path) as archive: archive.extractall(Path(tmp)/'extracted')
    assert module.validate(module.read_package(Path(tmp)/'extracted'))['pass']
print('Package / original ZIP / one extraction / hashes / debug / nested ZIP rejection: PASS')

# v0.99 supplement packages preserve every v0.98 PDF hash and cannot claim
# hardware readiness. Recompute audit hashes so mutations test the actual gate.
web=version_fixture('0.99','0.98');wf=json.loads(web['build/firmware-manifest.json'])
guide='docs/v0.99-web-update-user-guide-ja.md';web[guide]=b'Web update supplement'
wf.update(release_ready=False,release_gate='V099_OWNER_HARDWARE_ACCEPTANCE_PENDING',
    manual_status='V0.98_PDF_WITH_V0.99_WEB_UPDATE_SUPPLEMENT',
    web_update={'hostname_verification':True,'tls':'MBEDTLS_3.6.6_TLS1.2_VERIFY_REQUIRED','flash_writer':'EXISTING_SD_UPDATER','hardware':'NOT_RUN'},
    updater_ram_audit={'status':'PASS'},web_update_memory={'status':'PASS'},
    manual_supplements=[{'path':guide,'sha256':sha(web[guide])}])
assert module.validate(repack(web,wf))['pass']
for change in ({'release_ready':True},{'hardware_acceptance':'PASS'},{'release_gate':'READY'},
               {'manual_supplements':[]},{'web_update':{**wf['web_update'],'hostname_verification':False}},
               {'web_update_memory':{'status':'NOT_RUN'}}):reject(repack(web,{**wf,**change}))
reject(repack({**web,guide:b'corrupt'},wf))
print('v0.99 web package hardware/TLS/manual/memory gates: PASS')

# Current v0.99 documents require source/SDK-bound acceptance before readiness.
current=version_fixture('0.99','0.99');cf=json.loads(current['build/firmware-manifest.json'])
cf.update({k:v for k,v in wf.items() if k in ('web_update','updater_ram_audit','web_update_memory','manual_supplements')})
current[guide]=web[guide]
cf.update(manual_status='CURRENT_V0.99_MANUALS',release_ready=False,hardware_acceptance='PENDING',release_gate='V099_OWNER_HARDWARE_ACCEPTANCE_PENDING')
assert module.validate(repack(current,cf))['pass']
reject(repack(current,{**cf,'release_ready':True}))
record=json.loads(accepted[af['hardware_acceptance_record']['path']])
record['version']='0.99'
acceptance_path='docs/release/v0.99-hardware-acceptance.json'
current[acceptance_path]=json.dumps(record).encode()
acceptance={**af['hardware_acceptance_record'],'path':acceptance_path,'sha256':sha(current[acceptance_path])}
cf.update(hardware_acceptance_record=acceptance,release_ready=True,release_gate='OWNER_ACCEPTANCE_WITH_MATCHING_PRODUCT_SOURCE',
    hardware_acceptance='FINAL CANDIDATE USER ACCEPTED; PRODUCT SOURCE MATCHED; NO NEW PUBLICATION DEVICE TEST',full_validation='true',host_test_mode='FULL')
assert module.validate(repack(current,cf))['pass']
for change in ({'hardware_acceptance_record':{**acceptance,'product_match':False}},
               {'hardware_acceptance_record':{**acceptance,'sdk_match':False}},
               {'full_validation':'false','host_test_mode':'FAST'},
               {'manuals':{**cf['manuals'],'version':'0.98'}}):reject(repack(current,{**cf,**change}))
print('v0.99 current manuals / source-SDK acceptance and FULL gates: PASS')


# The first Stable firmware has a newly tested version and channel.
stable = version_fixture('1.0')
stable_manifest = json.loads(stable['build/firmware-manifest.json'])
for name in module.STABLE_REQUIRED_FILES:
    stable[name] = b'fixture'
stable_manuals = stable_manifest['manuals']
for item, basename, slug in zip(
    stable_manuals['manuals'],
    ('install-manual', 'system-manual', 'programming-reference'),
    ('Install-Manual', 'System-Manual', 'Programming-Reference'),
):
    for key, name in (
        ('source', f'docs/{basename}-ja.md'),
        ('output', f'docs/Cala-Pokecom-BASIC-v1.0-{slug}-ja.pdf'),
    ):
        stable[name] = stable.pop(item[key])
        item[key] = name
stable['docs/manuals-manifest.json'] = json.dumps(stable_manuals).encode()
stable_guide = 'docs/v1.0-web-update-user-guide-ja.md'
stable[stable_guide] = b'Stable update guide'
stable_manifest.update(
    update_channel='stable', release_ready=False, release_gate='STABLE_OWNER_HARDWARE_ACCEPTANCE_PENDING',
    manual_status='CURRENT_V1.0_MANUALS', hardware_acceptance='PENDING',
    web_update=wf['web_update'], web_update_memory=wf['web_update_memory'], updater_ram_audit=wf['updater_ram_audit'],
    manual_supplements=[{'path': stable_guide, 'sha256': sha(stable[stable_guide])}],
)
assert module.validate(repack(stable, stable_manifest))['pass']
reject(repack(stable, {**stable_manifest, 'release_ready': True}))

stable_record = {**record, 'version': '1.0', 'accepted_update_channel': 'stable'}
stable_record_path = 'docs/release/v1.0-hardware-acceptance.json'
stable[stable_record_path] = json.dumps(stable_record).encode()
stable_acceptance = {
    **acceptance, 'path': stable_record_path, 'sha256': sha(stable[stable_record_path]),
    'accepted_build': stable_record['accepted_build'], 'accepted_uf2_sha256': stable_record['accepted_uf2_sha256'],
    'channel_match': True,
}
stable_manifest.update(
    hardware_acceptance_record=stable_acceptance, release_ready=True,
    release_gate='OWNER_ACCEPTANCE_WITH_MATCHING_PRODUCT_SOURCE',
    hardware_acceptance='FINAL CANDIDATE USER ACCEPTED; PRODUCT SOURCE MATCHED; NO NEW PUBLICATION DEVICE TEST',
    full_validation='true', host_test_mode='FULL',
)
assert module.validate(repack(stable, stable_manifest))['pass']
for mutation in (
    {'update_channel': 'development'},
    {'hardware_acceptance_record': {**stable_acceptance, 'channel_match': False}},
    {'hardware_acceptance_record': {**stable_acceptance, 'accepted_build': 1107}},
    {'hardware_acceptance_record': {**stable_acceptance, 'accepted_uf2_sha256': 'a' * 64}},
):
    reject(repack(stable, {**stable_manifest, **mutation}))
for rejected in (
    'setup-dev-key.cmd', 'tools/sign_update_manifest.py', 'tools/dev_update_crypto.py',
    'config/development-recipients.json', 'docs/development/restricted-development-updates.md',
    'docs/development/archive/v0.96/font-host-performance.json', 'docs/release/OFFICIAL_RELEASE_PROCEDURE.md',
    'docs/release/v0.94-hardware-acceptance.json', 'build/qualification/private.json',
    'examples/testbas/internal.BAS', 'build-host/host-metrics.json',
):
    reject(repack({**stable, rejected: b'internal fixture'}, stable_manifest))
reject(repack(stable, {**stable_manifest, 'stage9_owner_feedback_history': []}))
reject(repack({name: data for name, data in stable.items() if name != 'build-host/test-results.xml'}, stable_manifest))
print('v1.0 stable channel / hardware candidate provenance / public file gates: PASS')
