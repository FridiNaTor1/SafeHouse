"""Build the portable shader library. No game installation, network or compiler required."""
import argparse
import base64
import json
import hashlib
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parent
NATIVE = ROOT.parent / "native/SlySdk.Native"
STAGES = ("screen.vert", "common.glsl", "post.frag")


def read(name):
    return (ROOT / name).read_text(encoding="utf-8-sig")


def encode(value, indent=None):
    return json.dumps(value, ensure_ascii=False, allow_nan=False, indent=indent)


def number(n):
    return format(n, ".8f").rstrip("0").rstrip(".") + (".0" if int(n) == n else "")


def expand(spec, starter):
    vertex, common, lantern = [starter['project']['src/' + s] for s in STAGES]
    originals = dict(lantern=lantern, ink=starter['ink'], ripple=starter['ripple'],
                     bypass="// SlyForge Look: bypass\nvec3 sfShade(vec3 rgb, vec2 uv) { return rgb; }\n")
    template = read("luna.frag")
    controls = {p["id"]: p for p in spec["params"]}
    assert len(controls) == len(spec["params"]) and len({p["id"] for p in spec["presets"]}) == len(spec["presets"])
    assert spec["paths"] == ["src/" + f for f in STAGES]
    for p in spec["presets"]:
        name = p["id"]
        assert re.fullmatch(r'[a-z][a-z0-9-]*', name)
        assert 0 <= p["intensity"] <= 1 and abs(p["intensity"]*20 - round(p["intensity"]*20)) < 1e-8
        if name in originals:
            fragment = originals[name]
        else:
            assert p["defaults"].keys() == controls.keys()
            constants = []
            for key, c in controls.items():
                val = p["defaults"][key]
                assert c["min"] <= val <= c["max"]
                steps = (val-c["min"])/c["step"]
                assert abs(steps-round(steps)) < 1e-6
                symbol = "sf"+key[0].upper()+key[1:]
                constants.append(f"const float {symbol} = {number(val)}; // @sf {key}")
            samples = p["samples"]
            assert samples in (4,8)
            fragment = template
            for key, value in dict(id=name, controls="\n".join(constants), count=str(samples),
                    step="0.7853981634" if samples == 8 else "1.5707963268",
                    near="mod(float(i), 2.0)" if samples == 8 else "0.0").items():
                fragment = fragment.replace("{"+key+"}", value)
        assert len(fragment.encode("utf-8")) <= spec["fileBytes"]
        p.update(targets=spec["targets"],files=dict(zip(STAGES,(vertex,common,fragment))))
    spec["graph"] = json.loads(read('graph.json'))
    spec["pipeline"] = json.loads(read('pipeline.json'))
    spec["colourGLSL"] = read("colour.glsl")
    graph = spec["pipeline"]
    ids = {}
    for key in ("techniques","passes","params","debug","examples"):
        ids[key] = {entry["id"] for entry in graph[key]}
        assert len(ids[key]) == len(graph[key]), key
        for name in ids[key]:
            assert re.fullmatch(r"[a-z][a-zA-Z0-9]*", name), name
    resources = json.loads(read('resources.json'))
    assert resources['version'] == graph['version']
    assert resources['project']['definition'] == graph['file']
    assert resources['project']['stages'] == spec['paths']
    info = resources.pop('passes')
    assert set(info) == ids['passes']
    graph['resources'] = resources
    # Declared prerequisites order enabled operations. They do not force
    # another operation to run. The geometry stage always runs first.
    done = set()
    while len(done) != len(info):
        found = {name for name, row in info.items() if set(row['after']) <= done} - done
        assert found, 'Cyclic or unknown prerequisites'
        done.update(found)
    for op in graph['passes']:
        row = info[op['id']]
        assert row['outputs'] and row['format'] and row['scale']
        assert set(row['inputs']) <= set(resources['inputs'])
        assert set(row['fallback']) == {'en', 'nl'}
        assert set(row['outputs']) <= ids['debug'] | {'scene.sdr','current'}
        assert all(name in row['outputs'] for name, owner in graph['debugPasses'].items()
                   if owner == op['id'])
        op['io'] = row
    params={p["id"]:p for p in graph["params"]}
    for name,p in params.items():
        assert p["min"] <= p["default"] <= p["max"] and p["step"] > 0, name
        assert p["group"] in ids["passes"] and isinstance(p["unit"],str), name
        if "choices" in p:
            assert p["min"] == 0 and p["step"] == 1 and int(p["default"]) == p["default"]
            assert [v["id"] for v in p["choices"]] == list(range(p["max"]+1))
    for name,owner in graph["debugPasses"].items():
        assert name in ids["debug"] and owner in ids["passes"], name
    for ex in graph["examples"]:
        assert len(set(ex["passes"])) == len(ex["passes"])
        assert set(ex["passes"]) <= ids["passes"]
        for name,x in ex["params"].items():
            p=params[name]
            assert p["min"] <= x <= p["max"] and ("choices" not in p or int(x) == x), name
    for key, fields in spec['graph']['parameters'].items():
        assert all(params[key][f] == v for f,v in fields.items() if f!='unit'), key
    for key, path, look in [('cinematic','cinematic.json','cinematic'),('studioLook','studio-look.json','balanced')]:
        reel = spec[key] = json.loads(read(path))
        assert reel['preset'] == look and 0 < reel['intensity'] <= 1
        assert reel['pipeline']['version'] == graph['version']
        assert reel['pipeline']['technique'] in ids['techniques']
        assert reel['pipeline']['debug'] == 'final'
        passes = reel['pipeline']['passes']
        assert len(passes) == len(set(passes)) and set(passes) <= ids['passes']
        for name,value in reel['pipeline']['params'].items():
            p = params[name]
            assert p['min'] <= value <= p['max'], name
            if key == 'studioLook':
                steps = (value - p['min']) / p['step']
                assert abs(steps-round(steps)) < 1e-6, name
    return spec


def csharp(spec):
    def join(items):
        return ",\n        ".join(items)
    def row(items):
        return "new("+", ".join(map(encode,items))+")"
    params = [row([p["id"],p["en"],p["nl"],p["min"],p["max"],p["step"],p["unit"],
                   p["help"]["en"],p["help"]["nl"],p["group"]]) for p in spec["params"]]
    presets = []
    for p in spec["presets"]:
        d = ", ".join(f"[{encode(k)}] = {encode(v)}" for k,v in p["defaults"].items())
        initial = [p["id"],p["en"],p["nl"],p["description"]["en"],p["description"]["nl"],
                   p["intensity"],p["targets"]]
        presets.append(row(initial)[:-1]+", new Dictionary<string,double> { "+d+" },\n            "+
                       ", ".join(encode(p["files"][s]) for s in STAGES)+")")
    table = spec["colourGLSL"].split("const uint caneBlueTable[256]",1)[1].split(");",1)[0]
    ranks = b"".join(int(word,16).to_bytes(4,"little") for word in re.findall(r"0x([0-9A-Fa-f]{8})u",table))
    assert len(ranks) == 1024
    noise = encode(base64.b64encode(ranks).decode("ascii"))
    return read("bindings.cs.in").replace("@BLUE@", noise).replace("@PARAMS@", join(params)).replace("@PRESETS@", join(presets)).replace("@PIPELINE@",encode(encode(spec["pipeline"])))


def desktop_starter(original, starter):
    # Regenerate just the five constants. Preserve all unrelated C# code.
    project = starter["project"]
    block = '    internal const string PassThrough = '+encode(project["src/screen.vert"])+';\n'
    for name, value in [('Helpers',project["src/common.glsl"]), ('Lantern',project["src/post.frag"]),
                        ('Ink',starter['ink']), ('Ripple',starter['ripple'])]:
        block += '    internal const string '+name+' = """\n'
        block += ''.join(('        '+line if line else '')+'\n' for line in value.rstrip('\n').splitlines())
        block += '        """;\n'
    a = original.index("    internal const string PassThrough")
    b = original.index('        """;',original.index("    internal const string Ripple",a))+len('        """;\n')
    return original[:a]+block+original[b:]


def cpp(desc):
    body = [
        "// Generated by tools/SlyForgeSDK/shaders/generate.py.",
        "#pragma once", "#include <string_view>", "namespace slyforge::packs::contract {",
        "struct Parameter { std::string_view id; double low, high, initial; bool discrete{}; };",
        "inline constexpr Parameter parameters[]{"
    ]
    for p in desc["params"]:
        body.append("    {"+", ".join(encode(p[k]) for k in ("id","min","max","default"))+", "+encode("choices" in p)+"},")
    body.append("};")
    for section in ["techniques","passes","debug"]:
        names = ", ".join(encode(v["id"]) for v in desc[section])
        body.append("inline constexpr std::string_view "+section+"[]{"+names+"};")
    return "\n".join(body+["}",""])


def cpp_controls(desc):
    """Build the pause palette from the same rows as both authoring tools."""
    body = [
        "// Generated by tools/SlyForgeSDK/shaders/generate.py.",
        "#pragma once", "#include <string_view>", "namespace slyforge::live::catalog {",
        "using std::string_view;",
        "struct Text { string_view en, nl; };",
        "struct Numeric { string_view id, pass; Text label, hint; double step; string_view unit; unsigned start, count; };",
        "struct Entry { string_view id; Text label; string_view needs; };",
    ]
    def q(s):
        return json.dumps(s, ensure_ascii=False)

    def label(row):
        return "{" + q(row["en"]) + ", " + q(row["nl"]) + "}"

    choices = []
    body.append("inline constexpr Numeric controls[]{")
    for p in desc["params"]:
        options = p.get("choices", [])
        start = len(choices)
        if options:
            assert [o["id"] for o in options] == list(range(0, p["max"]+1)) and p["min"] == 0
            choices.extend(label(o) for o in options)
        assert p["step"] > 0
        body.append("    {" + ", ".join([q(p["id"]), q(p["group"]), label(p), label(p["help"]),
                    str(p["step"]), q(p["unit"]), str(start), str(len(options))]) + "},")
    body += ["};", "inline constexpr Text choices[]{"] + ["    "+entry+"," for entry in choices] + ["};"]
    for key in ("techniques", "passes", "debug"):
        body.append("inline constexpr Entry "+key+"[]{")
        for p in desc[key]:
            need = desc["debugPasses"].get(p["id"], "") if key == "debug" else ""
            body.append("    {" + q(p["id"]) + ", " + label(p) + ", " + q(need) + "},")
        body.append("};")
    return "\n".join(body+["}",""])


def colour(text):
    assert ')SFcolour"' not in text
    return ('// Generated by tools/SlyForgeSDK/shaders/generate.py.\n'
            '#pragma once\nnamespace slyforge::packs {\n'
            'inline constexpr auto studioColour = R"SFcolour(\n'+text+')SFcolour";\n}\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pages",type=Path,help="Local gh-pages root (optional)")
    parser.add_argument("--check",action="store_true",help="Report drift without writing")
    args = parser.parse_args()
    starter = json.loads(read("starter.json"))
    spec = expand(json.loads(read("studio.json")), starter)
    src = NATIVE / 'GuestShaders.cs'
    outputs = {ROOT.parents[2]/'platform/shader_pipeline_generated.h':cpp(spec["pipeline"]),
               ROOT.parents[2]/'Sly3-Release/shader_live_catalog.h':cpp_controls(spec["pipeline"]),
               ROOT.parents[2]/'Sly3-Release/shader_studio_colour.h':colour(spec["colourGLSL"]),
               NATIVE/'ShaderCatalog.Generated.cs': csharp(spec),
               src:desktop_starter(src.read_text(encoding="utf8"),starter)}
    if args.pages:
        lab = args.pages.resolve()/'slyforge/lab'
        if not (lab/'index.html').is_file(): parser.error("Expected the GitHub Pages root.")
        quay=(NATIVE/'Assets/Studio/quay.png').read_bytes()
        if (lab/'quay.png').read_bytes()!=quay: sys.exit("Run the synthetic quay generator first")
        outputs[lab/'offline-quay.js'] = ("// Local file mode. Same synthetic quay as the desktop resource.\n"
             +"window.studioOfflineQuay = 'data:image/png;base64,"+base64.b64encode(quay).decode('ascii')+"';\n")
        outputs[lab/'template.js'] = ('// From SlyForge Workbench. Keep the approved module and its C++ source together.\n'
                                     + 'window.studioExample = '+encode(starter,2)+';\n')
        outputs[lab/'catalog.js'] = ('// Generated from tools/SlyForgeSDK/shaders. Regenerate with generate.py.\n'
             +'(() => {\n"use strict";\nconst data = '+encode(spec,2)+';\n'+read('bindings.js'))
        # Reuse the same routes in the downloadable offline gallery. Its file:
        # presentation hides the web-only comparison and keeps all four albums.
        gallery = args.pages.resolve()/'shader-studio/index.html'
        kit = ROOT.parents[2]/'downloads/slyforge-sdk/shader-studio'
        page = gallery.read_text(encoding="utf-8")
        checksum = hashlib.sha256(page.encode('utf8')).hexdigest().upper()
        outputs[kit/'Galerij.html'] = page
        sums = kit/'SHA256SUMS.txt'
        manifest, n = re.subn(r"(?mi)^[0-9a-f]{64}  Galerij\.html$",checksum+"  Galerij.html",
                              sums.read_text(encoding="utf8"))
        if n!=1:
            sys.exit("Missing or repeated Galerij.html digest")
        outputs[sums] = manifest
    failed = []
    for path, target in outputs.items():
        raw = path.read_bytes() if path.exists() else b''
        exact = path.name in ("Galerij.html", "SHA256SUMS.txt")
        if (raw.decode("utf8") if exact else raw.decode("utf8").replace("\r\n","\n")) == target:
            print("ok",path.name)
        elif args.check:
            failed.append(path.name)
        else:
            if not exact and b"\r\n" in raw: target = target.replace("\n","\r\n")
            path.write_bytes(target.encode("utf8"))
            print("wrote",path.name)
    if failed:
        sys.exit("Out of date: "+", ".join(failed))


if __name__ == "__main__":
    main()
