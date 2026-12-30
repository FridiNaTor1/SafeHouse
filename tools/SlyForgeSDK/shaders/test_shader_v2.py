"""V2 archive, package review and compatibility tests. No gameplay or guest execution."""
import argparse
import base64
import json
from pathlib import Path
import warnings
import zipfile

import test_shader_v1 as sdk


SCHEMA = json.loads(sdk.generate.read("pipeline.json"))
PIPELINE = SCHEMA["file"]
DEFAULTS = SCHEMA["defaults"]
BASE = next(p for name, p, _ in sdk.cases() if name == "luna-65")
ORIGINAL = base64.b64decode(sdk.STARTER["module"])


def compact(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode()


def section(body):
    return b"\0" + sdk.leb(len(body)) + body


def projects():
    current = {**BASE, PIPELINE: json.dumps(DEFAULTS, indent=2).replace("\n","\r\n").encode() + b"\r\n"}
    yield "local-luna-v2", current, True
    minimal = dict(version=2, params={}, technique="raster", passes=["bloom"])
    yield "local-bloom-v2", {**BASE, PIPELINE:compact(minimal)}, True
    for size in (16384,16385):
        body = (b"\xef\xbb\xbf" + current[PIPELINE]).ljust(size,b" ")
        yield f"local-bom-v2-{size}", {**BASE, PIPELINE:body}, size==16384
    for size in (65535,65536,65537):
        project = current.copy()
        for key in sdk.STAGES:
            project[key] += b"\n//"
        left = size - len(sdk.payload(project))
        for key in sdk.STAGES:
            count = min(left//2, 16384-len(project[key]))
            project[key] += b'"'*count
            left -= 2*count
        project[sdk.STAGES[-1]] += b"x"*left
        assert len(sdk.payload(project))==size
        yield f"local-section-v2-{size}", project, size<=65536
    alternate = dict(technique="raster",passes=["lights","bloom"],version=2,
                     params={"radius":4.111,"amount":0},debug="scene")
    yield "reordered", {**BASE, PIPELINE:compact(alternate)}, True
    yield "wrong-case", {**BASE, "src/Pipeline.json":compact(DEFAULTS)}, False
    for index, body in enumerate((
        b'', b'null', b'{}', b'[]', b'\xef\xbb\xbf\xef\xbb\xbf'+compact(minimal),
        b'{"version":2,"vers\\u0069on":2,"params":{},"technique":"screen","passes":["look"]}',
        b'{"version":2,"params":{"radius":4,"radius":2},"technique":"raster","passes":["look"]}',
        compact(minimal).replace(b':2,',b':2e0,'),
        compact(minimal).replace(b':2,',b':2.0,'),
        compact(minimal) + b'\0',
        compact({**minimal,"debug":"unknown"}),
        compact({**minimal,"unexpected":True}),
        compact({**minimal,"technique":"raytracing"}),
        compact({**minimal,"passes":[]}),
        compact({**minimal,"passes":["bloom","look"]}),
        compact({**minimal,"passes":["look","look"]}),
        compact({**minimal,"passes":["binding"]}),
        compact({**minimal,"params":{"power":None}}),
        compact({**minimal,"params":{"power":"1"}}),
        compact({**minimal,"params":{"radius":13}}),
        compact({**minimal,"params":{"radius":False}}),
        compact({**minimal,"params":{"privateKey":1}}),
        compact(minimal).replace(b'"params":{}',b'"params":{"power":1e9999}'),
    )):
        yield f"invalid-{index}", {**BASE, PIPELINE:body}, False


def review(cli, work):
    # These are data fixtures only. Neither command installs or runs a module.
    project = next(projects())[1]
    good = sdk.payload(project)
    graph = json.loads(good[19:])["studio-look"]
    wrong = {**graph,"pipeline.json":'{"version":2,"technique":"screen","params":{"power":9},"passes":["lights"]}'}
    malformed = good[:19] + compact({"studio-look":wrong})
    for name, extras, ok in (
        ("valid", section(good), True),
        ("invalid-param", section(malformed), False),
        ("missing-pipeline", section(good[:19]+sdk.payload(BASE)[19:]), False),
        ("wrong-pack-id", section(good[:19]+compact({"../file":graph})), False),
        ("duplicate-pack", section(good[:19]+b'{"studio-look":'+compact(graph)+b',"studio-look":'+compact(graph)+b'}'), False),
        ("extra-stage", section(good[:19]+compact({"studio-look":{**graph,"extra":"x"}})), False),
        ("mixed", section(sdk.payload(BASE))+section(good), False),
        ("duplicate-section", section(good)*2, False),
        ("unknown", section(good.replace(b"slyforge.shaders.2",b"slyforge.shaders.3")), False),
        ("oversize", section(good.ljust(65537,b" ")), False),
    ):
        path = work / ("review-"+name+".sly3mod")
        with zipfile.ZipFile(path, "x", zipfile.ZIP_STORED) as z:
            z.writestr("mod.json", sdk.STARTER["manifest"].encode())
            z.writestr("binaries/main.wasm", ORIGINAL+extras)
        command = ["inspect",path] if "portable" in cli.stem.lower() else ["library","inspect",path]
        result = sdk.run(cli,*command,success=ok)
        if ok:
            assert b"shader-engine" in result
        else:
            assert result, name
        print("review", name, "accepted" if ok else "rejected",flush=True)


def reject_archives(cli, work):
    """Data-only opens of ambiguous archives must fail before copying or review."""
    project = next(projects())[1]
    package = {"mod.json":sdk.STARTER["manifest"].encode(),
               "binaries/main.wasm":ORIGINAL+section(sdk.payload(project))}
    for extension, entries, target in (("slyn",project,PIPELINE),("sly3mod",package,"binaries/main.wasm")):
        for case, extra in (("duplicate",target),("alias",target.upper()),
                            ("backslash",target.replace("/","\\")),("parent","../untrusted"),
                            ("link",None)):
            path = work / f"reject-{case}.{extension}"
            with zipfile.ZipFile(path, "x", zipfile.ZIP_STORED) as z:
                for key, value in entries.items():
                    info = zipfile.ZipInfo(key)
                    if case=="link" and key==target:
                        info.external_attr = 0o120777 << 16
                    z.writestr(info,value)
                if extra:
                    with warnings.catch_warnings():
                        warnings.filterwarnings("ignore",message="Duplicate name:",category=UserWarning)
                        z.writestr(extra,entries[target])
            if extension=="slyn":
                dest = work / (path.stem + "-saved.slyn")
                error = sdk.run(cli, "shader-info", path, "--save-copy", dest, success=False)
                assert error and not dest.exists()
            else:
                command = ["inspect",path] if "portable" in cli.stem.lower() else ["library","inspect",path]
                error = sdk.run(cli,*command,success=False)
                assert error
            print("rejected",path.name,flush=True)


def main():
    if not __debug__:
        raise RuntimeError("Run without -O so all checks are active.")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--cli", type=Path, required=True)
    parser.add_argument("--web", type=Path)
    parser.add_argument("--build", action="store_true", help="Only the trusted local C++ starter is compiled.")
    args = parser.parse_args()
    work = args.work.resolve()
    work.mkdir(parents=True,exist_ok=False)
    cli = args.cli.resolve()
    previous = None
    samples = list(projects())
    if args.web:
        web = args.web.resolve()
        paths = sorted((web/"v2").glob("*.slyn")) + [web/"ui-v2-edited.slyn"]
        for path in paths:
            sample = sdk.files(path)
            ok = path.stem not in ("bom-v2-16385","section-v2-65537")
            samples.append(("web-"+path.stem,sample,ok))
            if ok:
                data = sdk.files(path.with_suffix(".sly3mod"))["binaries/main.wasm"]
                assert data == ORIGINAL + section(sdk.payload(sample))
    for name, project, ok in samples:
        path = work / (name+".slyn")
        sdk.write(path, project)
        sdk.roundtrip(cli,path,work,project,ok)
        if args.build and name.startswith("local-"):
            if ok:
                previous = sdk.build(cli,path,project,work)
            else:
                assert previous is not None
                sdk.build(cli,path,project,work,previous)
        print(name, "accepted" if ok else "rejected",flush=True)
    review(cli,work)
    reject_archives(cli,work)
    print(f"PASS {len(samples)} projects, 10 reviews and 10 ZIP rejections. Trusted starter builds={args.build}")


if __name__ == "__main__":
    main()
