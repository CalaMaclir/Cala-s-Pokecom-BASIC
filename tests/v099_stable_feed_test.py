"""Stable feed metadata cannot bless drafts, changed assets or unaccepted builds."""
import copy,hashlib,importlib.util
from pathlib import Path
spec=importlib.util.spec_from_file_location('stable',Path(__file__).resolve().parents[1]/'tools/stable_update_manifest.py')
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
uf2=bytes.fromhex('5546320a57515d9e')+bytes(504)
name='Cala-Pokecom-BASIC-v0.99-pico2w.uf2';tag='v0.99.0'
sums=(m.sha(uf2)+'  '+name+'\n').encode()
base='https://github.com/'+m.REPO+'/releases/'
release={'draft':False,'prerelease':False,'tag_name':tag,'html_url':base+'tag/'+tag,
    'assets':[{'name':n,'size':len(d),'digest':'sha256:'+m.sha(d),'browser_download_url':base+'download/'+tag+'/'+n} for n,d in [(name,uf2),('SHA256SUMS.txt',sums)]]}
config={'version':'0.99','tag':tag,'accepted_source':'b'*40,'development_source':'c'*40,'build_number':1040}
acceptance={'status':'USER_ACCEPTED','version':'0.99','accepted_source':'b'*40}
args=[release,config,acceptance,'d'*40,sums,uf2]
result=m.make(*args);assert result['schema']=='cpb-update-v1' and result['channel']=='stable' and not result['prerelease']
for which,mutation in [(0,{'draft':True}),(0,{'prerelease':True}),(0,{'tag_name':'other'}),(2,{'status':'PENDING'}),(2,{'accepted_source':'a'*40})]:
    bad=copy.deepcopy(args);bad[which].update(mutation)
    try:m.make(*bad)
    except AssertionError:pass
    else:raise AssertionError('invalid stable status accepted')
for which,data in [(4,sums.replace(m.sha(uf2).encode(),b'0'*64)),(5,uf2[:-1]),(5,uf2[:-1]+b'X')]:
    bad=copy.deepcopy(args);bad[which]=data
    try:m.make(*bad)
    except AssertionError:pass
    else:raise AssertionError('corrupt stable asset accepted')
print('Stable release acceptance, hashes, provenance and asset gates: PASS')
