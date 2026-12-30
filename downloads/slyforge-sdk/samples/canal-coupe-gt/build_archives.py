"""Package the Blender model and an already compiled behavior into an editable project and a regional mod.
No compilers or external packages are used.
"""
from pathlib import Path
from uuid import uuid5,UUID
from zipfile import ZipFile, ZipInfo, ZIP_STORED
import argparse, json, hashlib, struct
PID=UUID('e8ebc595-2566-4f91-b081-600c2b9e8f20')
TITLE='Canal Coupe GT'
KEY='canal-coupe-gt'
MODEL='files/assets/models/vehicles/body.glb'
VEHICLES='files/vehicles.json'
def sha(blob):
    return hashlib.sha256(blob).hexdigest()
def dump(content):
    return json.dumps(content,separators=(',',':'),ensure_ascii=False).encode()
def source(files,root):
    for name in ('manifest.json','src/main.cpp','include/behavior.h','include/gt_nodes.h','include/gt_cockpit.h',VEHICLES):
        files[name]=(root/name).read_text('utf-8-sig').replace('\r\n','\n').encode()
    files[MODEL]=(root/MODEL).read_bytes()
    assert len(files[MODEL])<=1048576
    glb=files[MODEL]
    magic,version,size,chunk,j=struct.unpack_from('<4sIII4s',glb)
    assert (magic,version,size,j)==(b'glTF',2,len(glb),b'JSON')
    model=json.loads(glb[20:20+chunk])
    mounts={n['name']:n for n in model['nodes'] if 'slyForgeAttachmentType' in n.get('extras',{})}
    v,=json.loads(files[VEHICLES])['vehicles']
    assert v['id']==KEY and v['displayName']==TITLE and 'files/'+v['model']==MODEL
    assert len(mounts)==len(v['mounts'])==17
    assert v['headlights']['beamIntensity']==1
    assert all(f'headlight_{side}{suffix}' in mounts for side in ('left','right') for suffix in ('','_aux'))
    assert 'driver_approach' in mounts and 'driver_entry' in mounts
    for m in v['mounts']:
        n=mounts[m['name']]
        assert n['translation']==m['position'] and n['rotation']==m['rotation']
        assert n['extras']['slyForgeAttachmentType']==m['type']
    return files
def archive(out,files):
    with ZipFile(out,'w',compression=ZIP_STORED) as z:
        for name,value in files.items():
            item=ZipInfo(name,(2026,1,1,0,0,0))
            item.create_system=0
            item.external_attr=0x20
            z.writestr(item,value)
    with ZipFile(out) as z:
        assert z.testzip() is None
        assert {k:z.read(k) for k in z.namelist()}==files
    print(out.name,out.stat().st_size,sha(out.read_bytes()))
def pack(root,wasm,cover,out):
    dst=out.resolve();dst.mkdir(exist_ok=True,parents=True)
    raw=wasm.read_bytes()
    assert raw.startswith(b'\0asm\1\0\0\0') and len(raw)<2**20
    cover=cover.read_bytes()
    assert cover[:8]==b'\x89PNG\r\n\x1a\n' and len(cover)<=1048576
    w,h=struct.unpack_from('>2I',cover,16)
    assert 0<w<=2048 and 0<h<=2048
    files=source({},root)
    manifest=json.loads(files['manifest.json'])
    assert manifest['id']==KEY
    assert manifest['runtime']==dict(abi='behavior.2',entrypoint='binaries/main.wasm',behavior='vehicle',key=KEY)
    assert manifest['permissions']==['runtime.basic','behavior.vehicle','hud.panel','ui.menu']
    fields=dict(game='sly3',name=TITLE,author='Mr-Shakos',regions=['Europe','USA'],
                description='An open sports GT with animated instruments and a physical tumble on fast exits. Open the garage with L3 + R3, choose the GT and press Cross. Approach the driver door and use Triangle.')
    mod=dump(dict(**manifest,format='safehouse-mod',format_version=3,**fields))
    asset='assets/project/cover-'+sha(cover)+'.png'
    project=dump(dict(format='slymod',formatVersion=1,apiVersion=1,id=KEY,version=manifest['version'],**fields,
                      changes=[],guestBehavior='vehicle',policyVersion=2,workspace='slyforge.guest/1',projectGuid=str(PID),cover=asset))
    entries={asset:cover,**files}
    session=dict(version=2,projectId=str(PID),workspace='scripts',activeDocument='src/main.cpp',
                 manifestSha256=sha(project).upper(),revision=1,
                 files=[dict(path=k,id=str(uuid5(PID,k)),revision=1,sha256=sha(entries[k]).upper()) for k in sorted(entries)])
    archive(dst/(TITLE+'.slyn'),{'mod.json':project,'editor/session.json':dump(session),**entries})
    archive(dst/(KEY+'.sly3mod'),{'mod.json':mod,'binaries/main.wasm':raw,VEHICLES:files[VEHICLES],MODEL:files[MODEL],'cover.png':cover})
    (dst/'slyforge.project.json').write_bytes(dump(dict(schema='slyforge.guest/1',projectGuid=str(PID),project=TITLE+'.slyn'))+b'\n')
if __name__=='__main__':
    args=argparse.ArgumentParser(description=__doc__)
    args.add_argument('project',type=Path)
    args.add_argument('wasm',type=Path)
    args.add_argument('cover',type=Path)
    args.add_argument('destination',type=Path)
    a=args.parse_args()
    pack(a.project,a.wasm,a.cover,a.destination)
