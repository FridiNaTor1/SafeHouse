"""Generate two editable Venice projects. Run build_venice.py OUTPUT [--check]."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import uuid
import zipfile

HERE = Path(__file__).resolve().parent
SAMPLES = Path(os.environ.get("LOCALAPPDATA", ".")) / "Programs/SlyForge Studio Dev/Samples/shader-studio"
TEMPLATES = {
    "Venice Adaptive": ("Studio Look.slyn", "7224aec8fa34bab30bd8a630cb0f73e0081d0326ae5857c57d8b236dd39ac5f1"),
    "Venice Weather": ("Studio Look v2.slyn", "e3e6881423105c5293f4e783739e81c82d56d8557ec3e35258a0de352ff0cb5c"),
}

WEATHER_POST = """// SlyForge Look: Venice Weather
// SlyForge: scene-weather 1
#include "lib/weather.glsl"

// The graph supplies bloom, shafts, wet reflections and parallax.
// Edit the four weather responses in the project's weather library.
const float sfShadowTint = 0.30; // @sf shadowTint
const float sfHighlightWarmth = 0.28; // @sf highlightWarmth
const float skyStrength = 0.71;
const float waterStrength = 0.65;

// Sample only the original sky that survived depth and occlusion.
// In a tunnel the colour grade returns to a neutral baseline.
vec4 veniceProbe(vec2 at) {
    return vec4(sfSample(at),1.0)*sfSkyMask(at);
}

vec3 sfShade(vec3 rgb,vec2 uv) {
    vec4 probes = veniceProbe(vec2(0.09,0.88)) + veniceProbe(vec2(0.35,0.94))
                + veniceProbe(vec2(0.65,0.94)) + veniceProbe(vec2(0.91,0.88));
    vec3 ambient = probes.rgb/max(0.001,probes.a);
    float level = luminance(ambient);
    float confidence = smoothstep(0.15,3.8,probes.a)*smoothstep(0.02,0.12,level);
    float day = mix(0.38,smoothstep(0.22,0.66,level),confidence);
    float dusk = confidence*smoothstep(0.035,0.36,ambient.r-ambient.b)*(1.0-0.64*day);
    float night = (1.0-day)*(1.0-dusk);

    // Invert the panorama mapping once for the horizon and the cloud plane.
    vec2 polar = sfSkyUV(uv);
    float lon = (polar.x-0.5)*6.283185307;
    float angle = polar.y*3.141592654;
    float radial = sin(angle);
    vec3 ray = vec3(cos(lon)*radial,sin(lon)*radial,cos(angle));
    float sky = sfSkyMask(uv);
    float water = sfWaterMask(uv);
    float y = luminance(rgb);
    float ink = smoothstep(0.015,0.12,y);
    float shade = ink*(1.0-smoothstep(0.06,0.49,y));
    float lit = smoothstep(0.32,0.85,y);
    float horizon = 1.0-smoothstep(0.02,0.64,ray.z);
    vec3 haze = vec3(-0.19,-0.07,0.10) + day*vec3(0.10,0.05,0.01)
              + horizon*(vec3(0.14,0.13,0.04) + dusk*vec3(0.42,0.01,-0.29));
    vec3 c = rgb + sky*ink*skyStrength*(rgb*haze + 0.046*y*horizon);
    vec3 tint = vec3(0.28,0.91,1.18) + day*vec3(0.13,0.18,-0.14) + dusk*vec3(0.36,0.12,-0.12);
    c += water*waterStrength*(0.47*(1.0-lit)*(y*tint-rgb) + 0.13*dusk*lit*vec3(1.0,0.53,0.20));
    c += (1.0-sky)*shade*sfShadowTint*(0.55+night)*rgb*vec3(-0.22,0.07,0.29);
    c += (1.0-sky)*lit*sfHighlightWarmth*(0.72+day+dusk)*vec3(0.098,0.033,-0.059);
    return sceneWeather(clamp(c,0.0,1.0),uv,ray,sky,water);
}
"""


def encode(data):
    return (json.dumps(data, ensure_ascii=False, indent=2, allow_nan=False) + "\n").encode()


def shader_source(filename):
    # Match the LF bytes of the bundled profiles, including GLSL embedded in JSON.
    return (HERE / filename).read_bytes().replace(b"\r\n", b"\n")


def weather_pipeline(template):
    # Keep sky coverage when a level supplies its own atmosphere, including
    # Afterglow Worlds. The low sky blend preserves the level's palette.
    # Synthetic rainfall stays disabled. Rain comes from game particles.
    pipeline = json.loads(template)
    pipeline["params"].update(
        contact=0.82, materialRelief=0.86, materialShadow=0.68, materialWet=0.16,
        aoStrength=0.52, ssrStrength=0.30, ssrReach=1450, waterReflection=0.96,
        waterFoam=0.16, waterGlints=0.73, airLayer=1, airSky=0.23, airFog=0.055, airHaze=0.065,
        airLamp=0.80, airShafts=0.54, airCorona=0.24, cloudCover=0.14,
        amount=0.29, threshold=0.62, gradeTemperature=0.11, gradeContrast=1.06,
        gradeSaturation=0.96, lensHalation=0.14, gradeSharpen=0.27,
    )
    schema = json.loads((HERE / "pipeline.json").read_bytes())
    bounds = {p["id"]: p for p in schema["params"]}
    for key, value in pipeline["params"].items():
        if not bounds[key]["min"] <= value <= bounds[key]["max"]:
            raise ValueError(f"{key} outside supported range")
    pipeline["libraries"] = {"lib/weather.glsl": shader_source("venice-weather.glsl").decode("utf-8")}
    result = encode(pipeline)
    if len(result) > 16384:
        raise ValueError("Pipeline exceeds 16 KiB")
    return result


def project(samples, name):
    filename, digest = TEMPLATES[name]
    source = (samples / filename).read_bytes()
    if hashlib.sha256(source).hexdigest() != digest:
        raise ValueError(f"Unexpected Dev guest template: {filename}")
    with zipfile.ZipFile(io.BytesIO(source)) as archive:
        files = {path: archive.read(path) for path in archive.namelist()}
    if "src/pipeline.json" in files:
        files["src/pipeline.json"] = weather_pipeline(files["src/pipeline.json"])
        files["src/post.frag"] = WEATHER_POST.encode()
        description = "Daylight, wet surfaces, snow and lightning. Requires a scene-weather host."
    else:
        files["src/post.frag"] = shader_source("venice-adaptive.frag")
        description = "Adaptive daylight and afterglow over the original sky and water."
    mod = json.loads(files["mod.json"])
    mod.update(name=name, description=description + " Select Studio Look in SafeHouse > Shaders.",
               projectGuid=str(uuid.uuid5(uuid.NAMESPACE_URL, "urn:slyforge:shader:" + name)))
    files["mod.json"] = encode(mod)
    # Fixed ZIP metadata keeps the same project byte-identical across machines.
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w") as archive:
        for path, data in files.items():
            entry = zipfile.ZipInfo(path)
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            archive.writestr(entry, data)
    return buffer.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--templates", type=Path, default=SAMPLES)
    parser.add_argument("--check", action="store_true", help="Compare existing projects without writing.")
    args = parser.parse_args()
    outputs = {args.output / (name + ".slyn"): project(args.templates, name) for name in TEMPLATES}
    if not args.check:
        args.output.mkdir(parents=True, exist_ok=True)
    for path, data in outputs.items():
        if not args.check:
            path.write_bytes(data)
        if path.read_bytes() != data:
            raise SystemExit(f"Project differs: {path}")
        print(hashlib.sha256(data).hexdigest(), path)


if __name__ == "__main__":
    main()
