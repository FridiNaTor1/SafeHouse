// An explicit source tag binds exactly one ordinary float declaration.
// The parser never changes whitespace, comments or other declarations.
const definitions = new Map(data.params.map(p => [p.id, p]));
const symbol = id => 'sf' + id.slice(0, 1).toUpperCase() + id.slice(1);
const pattern = /^([ \t]*const[ \t]+float[ \t]+(sf[A-Za-z]+)[ \t]*=[ \t]*)([0-9]{1,3}\.[0-9]{1,8})([ \t]*;[ \t]*\/\/[ \t]*@sf[ \t]+([a-zA-Z]+)(?:[ \t].*)?)$/;
function bindings(source) {
    const found = new Map(), used = new Set(), duplicate = new Set();
    let block = false;
    for (const match of source.matchAll(/[^\r\n]+/g)) {
        const line = match[0], candidate = block ? null : pattern.exec(line);
        // No strings in the v1 source grammar. Skip block comments. Ignore // tails.
        let code = '';
        for (let i=0; i<line.length; i++) {
            if (block) {
                if (line.startsWith('*/', i)) { block=false; i++; code += ' '; }
            } else if (line.startsWith('//', i)) break;
            else if (line.startsWith('/*', i)) { block=true; i++; code += ' '; }
            else code += line[i];
        }
        for (const m of code.matchAll(/\bfloat\s+(sf[A-Za-z]+)\b/g)) {
            if (used.has(m[1])) duplicate.add(m[1]);
            used.add(m[1]);
        }
        if (!candidate) continue;
        const id=candidate[5], p=definitions.get(id), value=Number(candidate[3]);
        if (p && candidate[2]===symbol(id) && value>=p.min && value<=p.max)
            found.set(id, {at:match.index+candidate[1].length, len:candidate[3].length, value});
    }
    for (const id of found.keys()) if (duplicate.has(symbol(id))) found.delete(id);
    return found;
}
function read(source) {
    return Object.fromEntries([...bindings(source)].map(([key,b]) => [key,b.value]));
}
function set(source,id,value) {
    const p=definitions.get(id), b=bindings(source).get(id);
    if (!p || !b || !Number.isFinite(value) || value<p.min || value>p.max)
        throw new Error('Invalid or missing shader control: ' + id);
    const literal=value.toFixed(8).replace(/0+$/, '').replace(/\.$/, '.0');
    return source.slice(0,b.at)+literal+source.slice(b.at+b.len);
}
function identify(source) {
    const name=/^\uFEFF?\/\/ SlyForge Look: ([a-z0-9-]+)[ \t]*(?:\r?\n|$)/.exec(source);
    if (name && data.presets.some(p=>p.id===name[1] && p.samples>0)) return name[1];
    const clean = source.replace(/^\uFEFF/,'').replace(/\r\n/g,'\n').trimEnd();
    return data.presets.find(p=>p.files['post.frag'].trimEnd()===clean)?.id || '';
}
window.studioCatalog = Object.freeze({...data, read, set, identify});
})();
