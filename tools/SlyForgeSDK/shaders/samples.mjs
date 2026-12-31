// Run after generate.py. Exercise the real browser packer under Node 22+.
// A stable GUID is only used for the shipped example, never for a new author.
import { readFileSync, writeFileSync, mkdirSync, existsSync } from 'node:fs';
import { join, resolve, dirname } from 'node:path';
import { pathToFileURL, fileURLToPath } from 'node:url';
import { createRequire } from 'node:module';
import assert from 'node:assert/strict';
const here=dirname(fileURLToPath(import.meta.url));
const example=resolve(here, '../../../downloads/slyforge-sdk/samples/shader-studio');
if(!process.argv[2]) throw Error('node samples.mjs <path-to-pages-root> [--check]');
const lab=join(resolve(process.argv[2]),'slyforge/lab');
const check=process.argv.includes('--check');
function file(target,data) {
    if(check) assert.deepEqual(readFileSync(target),data,target);
    else if (!existsSync(target)||!readFileSync(target).equals(data)) {
        mkdirSync(dirname(target),{recursive:true});
        writeFileSync(target,data);
    }
}
globalThis.window=globalThis;
await import(pathToFileURL(join(lab,'template.js')));
const guid='b979b989-bfef-5aa9-9837-e6e2c421ace2';
// The prebuilt module stays untouched. Only sample identity is fixed for reproducibility.
Object.defineProperty(globalThis,'crypto',{value:{randomUUID:()=>guid}});
const fixed=JSON.parse(window.studioExample.project['mod.json']);
window.studioExample.project['mod.json']=JSON.stringify({...fixed,name:'Luna Notte'},null,2)+'\n';
for(const script of ['catalog','package','preview'])
    await import(pathToFileURL(join(lab,script+'.js')));
const snapshot=window.studioCatalog.presets.find(x=>x.id==='luna-notte');
const {files,intensity}=snapshot;
const author='Mr-Shakos';
assert.equal(intensity,.65);
window.studioPreview.prepare(files);

const project=window.studioPack.generate(files,author,intensity,true);
const loaded=await window.studioPack.open(project);
assert.equal(loaded.author,author);
assert.equal(loaded.intensity,intensity);
assert.equal(loaded.playable,true);
for (const name in files) assert.equal(loaded.files[name],files[name]);
const mod=window.studioPack.generate(files,author,intensity,false,loaded.context);
for(const [name,blob] of [['Luna Notte.slyn',project],['Luna-Notte.sly3mod',mod]]) {
    const data=Buffer.from(await blob.arrayBuffer());
    if(blob===project) assert(data.includes(Buffer.from(guid)));
    assert(data.includes(Buffer.from('Luna Notte')));
    file(join(lab,name),data);
    file(join(example,name),data);
    console.log(check?'checked':'generated',name,data.length);
}

// Explicit v2 copy. Leave the v1 project, shader strings, starter and save
// slots alone. A new identity lets both projects coexist in recent files.
const v2guid='c0ddba6c-ff1a-5e39-b59f-3de1a6b0ded4';
window.crypto.randomUUID=()=>v2guid;
window.studioExample.project['mod.json']=JSON.stringify({...fixed,name:'Luna Notte v2'},null,2)+'\n';
// The writer snapshots the approved project at load time (same as the browser).
const require=createRequire(import.meta.url);
const writer=require.resolve(join(lab,'package.js'));
delete require.cache[writer];
require(writer);
const pipeline=JSON.stringify(window.studioCatalog.pipeline.defaults,null,2)+'\n';
const enhanced=window.studioPack.generate(files,author,intensity,true,null,{pipeline});
const restored=await window.studioPack.open(enhanced);
assert.equal(restored.pipeline,pipeline);
assert.equal(restored.playable,true);
assert.equal(restored.intensity,intensity);
for(const name in files) assert.equal(restored.files[name],files[name]);
const enhancedMod=window.studioPack.generate(files,author,intensity,false,restored.context);
for(const [name,blob] of [['Luna Notte v2.slyn',enhanced],['Luna-Notte-v2.sly3mod',enhancedMod]]) {
    const data=Buffer.from(await blob.arrayBuffer());
    if(blob===enhanced) {
        assert(data.includes(Buffer.from(v2guid)));
        assert(data.includes(Buffer.from('Luna Notte v2')));
    }
    else assert(data.includes(Buffer.from('slyforge.shaders.2')));
    file(join(lab,name),data);
    file(join(example,name),data);
    console.log(check?'checked':'generated',name,data.length);
}

// These are independent editable designs. Both use the reviewed starter
// module. Neither requires texture assets or a developer account.
for (const [title, guid, recipe] of [
    ['Cinematic v2', 'ad9f82ef-eb24-52b1-bec8-0abec131b652', window.studioCatalog.cinematic],
    ['Studio Look v2', '6e3ec96e-2c79-491c-bf4b-18ed135f3b18', window.studioCatalog.studioLook],
]) {
    const look = window.studioCatalog.presets.find(x => x.id === recipe.preset);
    window.crypto.randomUUID = () => guid;
    window.studioExample.project['mod.json'] = JSON.stringify({...fixed,name:title},null,2)+'\n';
    delete require.cache[writer];
    require(writer);
    const pipeline = JSON.stringify(recipe.pipeline,null,2)+'\n';
    const project = window.studioPack.generate(look.files,author,recipe.intensity,true,null,{pipeline});
    const reread = await window.studioPack.open(project);
    assert.equal(reread.pipeline,pipeline);
    assert.equal(reread.playable,true);
    assert.equal(reread.intensity,recipe.intensity);
    for(const name in look.files) assert.equal(reread.files[name],look.files[name]);
    const mod = window.studioPack.generate(look.files,author,recipe.intensity,false,reread.context);
    for(const [name,blob] of [[title+'.slyn',project],[title.replaceAll(' ','-')+'.sly3mod',mod]]) {
        const data = Buffer.from(await blob.arrayBuffer());
        if(blob===project) assert(data.includes(Buffer.from(guid)));
        else assert(data.includes(Buffer.from('slyforge.shaders.2')));
        file(join(lab,name),data);
        file(join(example,name),data);
        console.log(check?'checked':'generated',name,data.length);
    }
}
