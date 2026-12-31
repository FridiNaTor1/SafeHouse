"""V1 archive and native round-trip checks. Use --work with a new, empty output directory.

No imported C++ or WASM executes. --build uses only the repository's original starter.
The optional --host invokes the trusted installed offline checker, never a project path.
"""
import argparse
import base64
import json
from pathlib import Path
import re
import subprocess
import zipfile

import generate

HERE = Path(__file__).resolve().parent
OLD = HERE.parents[2] / "downloads/slyforge-sdk/samples/shader-studio/Studio Look.slyn"
STARTER = json.loads(generate.read("starter.json"))
SPEC = generate.expand(json.loads(generate.read("studio.json")), STARTER)
TAG = SPEC["section"].encode("ascii")
STAGES = SPEC["paths"]
MAX = SPEC["fileBytes"]
CAP = SPEC["sectionBytes"]


def files(path):
    with zipfile.ZipFile(path) as archive:
        assert len(archive.infolist()) == len(set(archive.namelist())) <= 128
        assert sum(info.file_size for info in archive.infolist()) < 2**20
        return {name: archive.read(name) for name in archive.namelist()}


def leb(n):
    return bytes([n]) if n < 128 else bytes([128 | (n & 127)]) + leb(n >> 7)


def payload(project):
    pipeline = "src/pipeline.json" in project
    tag = b"slyforge.shaders.2" if pipeline else TAG
    paths = [*STAGES, "src/pipeline.json"] if pipeline else STAGES
    data = {p[4:]: project[p].decode("utf-8-sig") for p in paths}
    encoded = json.dumps({"studio-look": data}, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    return leb(len(tag)) + tag + encoded.encode("utf-8")


def valid(project):
    try:
        for path in STAGES:
            data = project[path]
            if len(data) > MAX or data.decode("utf-8-sig").startswith("\ufeff") or b"\0" in data:
                return False
        return len(payload(project)) <= CAP
    except UnicodeDecodeError:
        return False


def write(path, project):
    with zipfile.ZipFile(path, "x", zipfile.ZIP_DEFLATED) as archive:
        for name, body in project.items():
            archive.writestr(name, body)


def cases():
    old = files(OLD)
    assert old == {k: v.encode() for k, v in STARTER["project"].items()}
    yield "old", old, True
    luna = next(p["files"] for p in SPEC["presets"] if p["id"] == "luna-notte")
    changed = {**old, **{"src/" + k: v.encode() for k, v in luna.items()}}
    for key, value in [("radius", 4.0), ("shadowTint", 0.25)]:
        fragment = changed[STAGES[2]].decode()
        fragment, count = re.subn(r"\d+\.\d+(?=; // @sf " + key + r"\b)", str(value), fragment)
        assert count == 1
        changed[STAGES[2]] = fragment.encode()
    changed[STAGES[2]] += '// ✨ 🌙 "glow" \\ \u2028 café\r\n'.encode()
    for name in ("manifest.json", "mod.json"):
        data = json.loads(old[name])
        if name == "manifest.json":
            data["settings"]["sf_shader_strength"]["default"] = 0.65
        else:
            data["author"] = "Noët 🌙 – 流れ"
        changed[name] = json.dumps(data, ensure_ascii=False).encode()
    yield "luna-65", changed, True
    yield "with-notes", {**changed, "editor/private-note.txt": b"retain this entry"}, True
    bom = b"\xef\xbb\xbf"
    common = old[STAGES[1]]
    for length in (MAX, MAX+1):
        body = (bom+common+"// 🌙".encode()).ljust(length, b"x")
        yield f"bom-{length}", {**old, STAGES[1]:body}, length == MAX
    for name, extra in (("bad-utf8",b"// \xed\xa0\x80"), ("nul",b"//\0"), ("double-bom",bom+bom)):
        yield name, {**old, STAGES[1]: extra+common}, False
    # Double quotes in comments expand to two bytes in JSON. Use a single
    # ordinary ASCII character for odd lengths. Each stage still fits 16 KiB.
    for size in (CAP-1, CAP, CAP+1, CAP+19):
        project = old.copy()
        for key in STAGES:
            project[key] += b"\n//"
        left = size - len(payload(project))
        for key in STAGES:
            quotes = min(left//2, MAX-len(project[key]))
            project[key] += b'"'*quotes
            left -= quotes*2
        project[STAGES[-1]] += b"x"*left
        assert len(payload(project)) == size and max(map(len, project.values())) <= MAX
        yield f"section-{size}", project, size <= CAP


def run(exe, *args, success=True, cwd=None):
    proc = subprocess.run([exe, *args], cwd=cwd, capture_output=True, timeout=120)
    assert (proc.returncode == 0) == success, (args, proc.returncode, proc.stderr[:1024])
    return proc.stdout if success else proc.stderr


def roundtrip(cli, path, work, project, ok):
    dest = work / (path.stem + "-saved.slyn")
    out = run(cli, "shader-info", path, "--save-copy", dest, success=ok)
    if not ok:
        assert not dest.exists() and out
        return
    report = json.loads(out)
    assert report["copied"] and not report["glslCompiled"] and not report["runtimeTested"]
    assert report["sectionBytes"] == len(payload(project))
    paths = [*STAGES]
    if "src/pipeline.json" in project:
        paths.append("src/pipeline.json")
        assert report["section"] == "slyforge.shaders.2"
        assert report["pipeline"] == json.loads(project["src/pipeline.json"])
        schema = json.loads(generate.read("pipeline.json"))
        declared = {p["id"]:p["default"] for p in schema["params"]}
        assert report["pipelineValues"] == {**declared, **report["pipeline"]["params"]}
    else:
        assert report["section"] == TAG.decode() and report.get("pipeline") is None
    assert report["stageBytes"] == {key: len(project[key]) for key in paths}
    assert report["author"] == json.loads(project["mod.json"])["author"]
    assert report["intensity"] == json.loads(project["manifest.json"])["settings"]["sf_shader_strength"]["default"]
    assert report["regions"] == ["Europe", "USA"]
    if path.stem == "luna-65":
        assert report["preset"] == "luna-notte" and report["values"]["radius"] == 4.0
        assert report["values"]["shadowTint"] == 0.25 and report["intensity"] == 0.65
    elif path.stem == "old":
        assert report["preset"] == "lantern"
    copy = files(dest)
    assert json.loads(copy.pop("mod.json")) == json.loads(project["mod.json"])
    assert copy == {k: v for k, v in project.items() if k != "mod.json"}
    before = dest.read_bytes()
    run(cli, "shader-info", path, "--save-copy", dest, success=False)
    assert dest.read_bytes() == before
    assert json.loads(run(cli, "shader-info", dest)) == dict(report, copied=False)


def build(cli, path, project, work, previous=None):
    # Only for locally generated fixtures in cases(), never external files.
    assert project["src/main.cpp"] == STARTER["project"]["src/main.cpp"].encode()
    if "portable" in cli.stem.lower():
        target = work / (path.stem + ".sly3mod")
        command = ["build", path, "--snapshot", "--region", "both", "-o", target]
        if previous is not None:
            command.append("--replace")
    else:
        checkout = work / (path.stem + "-checkout") / "Project.slyn"
        run(cli, "unpack", path, checkout)
        target = checkout.parent / "dist/shader-engine.sly3mod"
        command = ["build", checkout]
    if previous is not None:
        target.parent.mkdir(exist_ok=True)
        target.write_bytes(previous)
        error = run(cli, *command, success=False)
        assert (b"16 KiB" if path.stem.endswith("16385") else b"64 KiB") in error, error
        assert target.read_bytes() == previous, "Failed build overwrote a valid package"
        return
    run(cli, *command)
    package = files(target)
    expected = payload(project)
    assert package["binaries/main.wasm"].endswith(b"\0" + leb(len(expected)) + expected)
    meta = json.loads(package["mod.json"])
    assert meta["author"] == json.loads(project["mod.json"])["author"]
    assert meta["regions"] == ["Europe", "USA"] and meta["id"] == "shader-engine"
    for key in ("permissions", "settings"):
        assert meta[key] == json.loads(project["manifest.json"])[key]
    return target.read_bytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--cli", type=Path)
    parser.add_argument("--build", action="store_true", help="Build trusted fixtures and check failure rollback.")
    parser.add_argument("--web", type=Path, help="Local web round-trip test output directory.")
    parser.add_argument("--reader", type=Path, help="Built sly3_shader_pack_tests executable.")
    parser.add_argument("--host", type=Path, help="Trusted Sly3-Release.exe supporting --editor-glsl-check.")
    args = parser.parse_args()
    assert __debug__ and TAG == b"slyforge.shaders.1" and MAX == 16384 and CAP == 65536
    if args.build and not args.cli:
        parser.error("--build needs --cli")
    work = args.work.resolve()
    work.mkdir(parents=True, exist_ok=False)
    all_cases = list(cases())
    internal = {k for k, _, _ in all_cases}
    if args.web:
        for name in ("unicode", "luna-edited", "bytes-16384-bom", "bytes-16385-bom",
                     "section-65535", "section-65536", "section-65537"):
            contents = files(args.web / (name + ".slyn"))
            ok = name not in ("bytes-16385-bom", "section-65537")
            all_cases.append(("web-"+name, contents, ok))
            if ok:
                module = files(args.web / (name + ".sly3mod"))["binaries/main.wasm"]
                expected = payload(contents)
                assert module.startswith(base64.b64decode(STARTER["module"]))
                assert len(module.split(TAG, 1)[1])+19 == len(expected)
                assert json.loads(module.split(TAG, 1)[1]) == json.loads(expected[19:])
    modules = []
    previous = None
    for name, project, ok in all_cases:
        assert valid(project) == ok, name
        path = work / (name + ".slyn")
        write(path, project)
        if args.cli:
            roundtrip(args.cli.resolve(), path, work, project, ok)
        if ok:
            body = payload(project)
            module = work / (name + ".wasm")
            module.write_bytes(base64.b64decode(STARTER["module"]) + b"\0" + leb(len(body)) + body)
            modules.append(module)
            if args.build and name in internal:
                previous = build(args.cli.resolve(), path, project, work)
        elif args.build and name in ("bom-16385", "section-65537"):
            assert previous is not None
            build(args.cli.resolve(), path, project, work, previous)
    if args.reader:
        print(run(args.reader.resolve(), *modules).decode().strip())
    if args.host:
        host = args.host.resolve()
        stage = work / "stages"
        stage.mkdir()
        for name, project, _ in all_cases[:2]:
            for file in STAGES:
                (stage / file[4:]).write_bytes(project[file])
            assert b"slyforge-glsl/1" in run(host, "--editor-glsl-check", cwd=stage)
        (stage / "common.glsl").write_text("float f(){\n for(int i=0;i<8;i++){}return 1.;}", encoding="utf-8")
        error = run(host, "--editor-glsl-check", cwd=stage, success=False)
        assert b"common.glsl:2:" in error and b"post.frag:" in error
        (stage / "common.glsl").write_text("", encoding="utf-8")
        (stage / "post.frag").write_text("vec3 sfShade(vec3 c,vec2 uv){\nreturn missingName;\n}", encoding="utf-8")
        assert b"post.frag:2:" in run(host, "--editor-glsl-check", cwd=stage, success=False)
    print(f"PASS {len(all_cases)} archives. CLI={bool(args.cli)} build={args.build} "
          f"web={bool(args.web)} host={bool(args.host)} reader={bool(args.reader)}")


if __name__ == "__main__":
    main()
