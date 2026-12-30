"""Data-only library, array, authored light and budget tests for either SlyForge CLI.

--build compiles only the unchanged local C++ starter, never an imported project.
--web accepts the isolated browser fixture folder. No project is installed.
"""
import argparse
import json
from pathlib import Path
import zipfile

import test_shader_v1 as sdk
import test_shader_v2 as v2


GLOW="vec3 glow(vec3 c){return c*0.9;}\n"
FRAGMENT="""#include "lib/glow.glsl"
vec3 sfShade(vec3 c,vec2 uv) {
    vec3 taps[4];
    for (int i=0; i<4; ++i) {
        taps[i]=glow(sfSample(uv));
    }
    return mix(c,taps[0],0.5);
}
"""
PIPE=dict(version=2,technique="screen",params={},passes=["look"],libraries={"lib/glow.glsl":GLOW})


def projects():
    def case(name,ok,fragment=FRAGMENT,pipe=PIPE):
        body=v2.compact(pipe) if isinstance(pipe,dict) else pipe
        return name,{**v2.BASE,v2.PIPELINE:body,"src/post.frag":fragment.encode()},ok
    yield case("glow",True)
    yield case("glow-full",True,pipe=v2.compact(PIPE).ljust(16384,b" "))
    yield case("glow-oversize",False,pipe=v2.compact(PIPE).ljust(16385,b" "))
    yield case("glow-duplicate",False,pipe=v2.compact(PIPE).replace(b'"lib/glow.glsl":',br'"lib/glow.glsl":"","lib/\u0067low.glsl":'))
    yield case("glow-missing",False,pipe=dict(PIPE,libraries={}))
    yield case("glow-cycle",False,pipe=dict(PIPE,libraries={"lib/glow.glsl":'#include "lib/glow.glsl"'}))
    yield case("glow-path",False,pipe=dict(PIPE,libraries={"../glow.glsl":GLOW}))
    yield case("glow-bom",False,pipe=dict(PIPE,libraries={"lib/glow.glsl":"// \ufeff\n"+GLOW}))
    yield case("glow-unused",False,pipe=dict(PIPE,libraries={"lib/glow.glsl":GLOW,"lib/extra.glsl":""}))
    yield case("glow-raw",False,pipe=dict(PIPE,libraries={"lib/glow.glsl":"uniform vec3 host;\n"+GLOW}))
    yield case("glow-recursive",False,pipe=dict(PIPE,libraries={"lib/glow.glsl":GLOW.replace("c*0.9","glow(c)")}))
    yield case("glow-index",False,FRAGMENT.replace("taps[0]","taps[4]"))
    yield case("glow-bound",False,FRAGMENT.replace("i<4","i<5"))
    yield case("glow-immutable",False,FRAGMENT.replace("taps[i]=","i=0;taps[i]="))
    yield case("glow-depth",False,FRAGMENT.replace("taps[i]=","taps[int(c.x)]="))
    # Count one sample per helper invocation, including nested, repeated calls.
    for reads in (47,48,64,65):
        passes=["look","lights","bloom"] if reads<64 else ["look"]
        f="vec3 sfShade(vec3 c,vec2 uv){"+"c+=sfSample(uv);"*reads+"return c;}"
        yield case("reads-"+str(reads),reads in (47,64),f,dict(PIPE,passes=passes,libraries={}))
    simple="vec3 sfShade(vec3 c,vec2 uv){return c;}"
    passes=["look"]+[p["id"] for p in v2.SCHEMA["passes"] if p["id"]!="look"]
    params={p["id"]:p["max"] for p in v2.SCHEMA["params"]}
    yield case("all-host-passes",True,simple,dict(PIPE,libraries={},passes=passes,params=params))
    # Keep authored positions intact in both the editable copy and the module,
    # even with a dormant pass. Test lexical constraints before numeric parsing.
    first=[12,4,661,-2400,185,225,255,140,75,60]
    second=[31,4,610,-2600,100,250,70,145,250,45]
    light=dict(version=2,technique="screen",passes=["lights"],params={"power":1},points=[first,second])
    yield case("points-dual",True,simple,light)
    yield case("points-inactive",True,pipe=dict(PIPE,technique="raster",points=[first]))
    yield case("points-empty",True,simple,dict(light,points=[]))
    for count in (128,129):
        rows=[[i+1,39,1000000,-1000000,1000000,1200,255,255,255,200] for i in range(count)]
        yield case(f"points-{count}",count==128,simple,dict(light,points=rows))
    for label,rows in (("id",[first,[12,3,*second[2:]]]),("black",[[*first[:6],0,0,0,60]]),
                       ("extra",[first+[0]]),("short",[first[:-1]]),("world",[[12,40,*first[2:]]])):
        yield case("points-"+label,False,simple,dict(light,points=rows))
    for label,token in (("negzero",b"-0"),("float",b"661.0"),("exp",b"661e0"),("string",b'"661"')):
        raw=v2.compact(light).replace(b",661,",b","+token+b",")
        yield case("points-"+label,False,simple,raw)
    for p in v2.SCHEMA["params"]:
        if "choices" not in p: continue
        key=p["id"]
        for label,n,ok in (("integer",float(p["max"]),True),("fraction",0.5,False),("high",p["max"]+1,False)):
            yield case(f"choice-{key}-{label}",ok,simple,dict(PIPE,libraries={},params={key:n}))


def inspect(cli,path,project,ok):
    with zipfile.ZipFile(path,"x",zipfile.ZIP_STORED) as z:
        z.writestr("mod.json",sdk.STARTER["manifest"].encode())
        z.writestr("binaries/main.wasm",v2.ORIGINAL+v2.section(sdk.payload(project)))
    args=["inspect",path] if "portable" in cli.stem.lower() else ["library","inspect",path]
    response=sdk.run(cli,*args,success=ok)
    assert response and (not ok or b"shader-engine" in response)


def main():
    if not __debug__: raise RuntimeError("Run without -O.")
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cli",type=Path,required=True)
    parser.add_argument("--work",type=Path,required=True)
    parser.add_argument("--web",type=Path)
    parser.add_argument("--build",action="store_true")
    args=parser.parse_args()
    cli=args.cli.resolve()
    work=args.work.resolve()
    work.mkdir(parents=True,exist_ok=False)
    cases=list(projects())
    if args.web:
        for name in ("glow","glow-16384","glow-eight","luna","missing","unsafe","overrun"):
            cases.append(("web-"+name,sdk.files(args.web/(name+".slyn")),name not in ("missing","unsafe","overrun")))
    for name,project,ok in cases:
        archive=work/(name+".slyn")
        sdk.write(archive,project)
        sdk.roundtrip(cli,archive,work,project,ok)
        # Keep the inspection fixture distinct from a subsequent Portable build.
        inspect(cli,work/(name+"-review.sly3mod"),project,ok)
        if args.build and name in ("glow","points-dual"):
            sdk.build(cli,archive,project,work)
        print(name,"accepted" if ok else "rejected",flush=True)
    print("PASS",len(cases),"archives and package reviews. Trusted starter build=",args.build)


if __name__=="__main__":
    main()
