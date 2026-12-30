"""Assemble the Astra sample from the reviewed .slyn and the GitHub-built WASM."""
from pathlib import Path
import hashlib, json, struct, sys, wave, io, zipfile

project, module, output = map(Path, sys.argv[1:4])
wasm = module.read_bytes()
assert wasm[:8] == b'\0asm\1\0\0\0' and 1024 < len(wasm) <= 8388608
with zipfile.ZipFile(project / 'Astra Jetpack Pro.slyn') as archive:
    assert not archive.testzip()
    assert len(archive.namelist()) == len(set(archive.namelist()))
    def source(path):
        value = archive.read(path)
        assert value == (project / path).read_bytes(), f'Modified source {path}'
        return value

    metadata = json.loads(archive.read('mod.json'))
    config = json.loads(source('manifest.json'))
    assert config['id'] == metadata['id'] == 'astra-jetpack-pro'
    assert config['version'] == metadata['version']
    assert metadata['regions'] == ['Europe', 'USA']
    assert archive.read('editor/jetpack/source.glb') == (project / 'art/Astra Jetpack Pro.glb').read_bytes()
    assert config['permissions'] == ['runtime.basic','behavior.ability','hud.panel']
    assert config['runtime']['abi'] == 'behavior.2' and config['runtime']['entrypoint']=='binaries/main.wasm'
    config.update(format='safehouse-mod', format_version=3, game='sly3')
    for key in ['name','author','description','regions']:
        config[key] = metadata[key]
    source('include/behavior.h')
    source('include/jetpack_design.hpp')
    source('src/main.cpp')
    payload = {'mod.json':json.dumps(config, separators=(',',':'),ensure_ascii=False).encode(), 'binaries/main.wasm':wasm}
    base='files/Gadgets/Definitions/astra-jetpack-pro/'
    for item in ['ability.json','Models/attachment.glb','Audio/start.wav','Audio/stop.wav','Audio/limit.wav']:
        raw = source(base+item)
        if item.endswith('.wav'):
            with wave.open(io.BytesIO(raw)) as clip:
                assert clip.getsampwidth()==2 and clip.getnchannels() in (1,2)
                assert 8000<=clip.getframerate()<=48000 and 0<clip.getnframes()<=10*clip.getframerate()
        payload[base+item] = raw
    cover = (project / 'cover.png').read_bytes()
    assert cover.startswith(b'\x89PNG\r\n\x1a\n') and len(cover)<=4*1024*1024
    assert b'SlyForge-Evidence' not in cover and b'AppData' not in cover
    assert cover == archive.read('assets/project/cover-'+hashlib.sha256(cover).hexdigest()+'.png')
    payload['cover.png'] = cover

output.parent.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(output,'w',compression=zipfile.ZIP_STORED) as mod:
    for name,value in payload.items():
        entry=zipfile.ZipInfo(name,(1980,1,1,0,0,0))
        entry.create_system=0
        entry.external_attr=0x20
        mod.writestr(entry,value)
with zipfile.ZipFile(output) as mod:
    assert mod.testzip() is None
    assert list(payload) == mod.namelist()
    assert mod.read('binaries/main.wasm')==wasm
assert output.stat().st_size <= 16*1024*1024
print(hashlib.sha256(output.read_bytes()).hexdigest(),output.name)
