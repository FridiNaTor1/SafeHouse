"""Assemble the x64 preview on an isolated GitHub runner. No public release step."""
from pathlib import Path, PurePosixPath
import hashlib
import json
import os
import re
import shutil
import stat
import struct
import subprocess
import sys
import zipfile
import xml.etree.ElementTree as ET

import stage_shaderc

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "slyforge"))
import workbench as wb
sys.path.insert(0, str(HERE.parent / "sly3"))
import embed_shaders
from bundle import BINARIES, MANAGED_NOTICES, NOTICES, authoring_files, checked, digest, verify_authoring_files

WORK, TEMP = wb.WORK, wb.TEMP
SHA = os.environ["GITHUB_SHA"]
PRODUCT = "SlyForge-Studio-Full-win-x64"
FINAL = WORK / "dist" / (PRODUCT + ".zip")
KIT = WORK / "kit"
DATA = KIT / "Payload"
STUDIO = WORK / "authoring"
HOST = WORK / "host"
PORTABLE = WORK / "portable"
SOURCE = "blender-4.5.18.tar.xz"
BLENDER = "blender-4.5.18-windows-x64"
DOTNET = "windowsdesktop-runtime-9.0.23-win-x64.exe"
EXTERNAL = {
    "Source/ffmpeg-7.1.1.tar.xz": (
        "https://ffmpeg.org/releases/ffmpeg-7.1.1.tar.xz",
        "733984395e0dbbe5c046abda2dc49a5544e7e0e1e2366bba849222ae9e3a03b1", None),
    "Payload/" + BLENDER + ".zip": (
        "https://download.blender.org/release/Blender4.5/" + BLENDER + ".zip",
        "a30713554b8fe83e92114d7792a75cbc5204333b6edd886852c82195572a6c34", 398359975),
    "Source/" + SOURCE: (
        "https://download.blender.org/source/" + SOURCE,
        "856f2895daf1a26777131e7de2885af90d817b376dd2adae1b55d507785fb745", 85119660),
    "Payload/" + DOTNET: (
        "https://builds.dotnet.microsoft.com/dotnet/WindowsDesktop/9.0.23/" + DOTNET,
        "a68fe700452b90fb419d6fd7980453387a60d7dba53850a19d26d1c8b0999c03"
        "1b918a7406689c91cec41ad797c7d2902d40c0f33aedfd52d40769d355b0a272", None),
}
CA = {"4.5/python/lib/site-packages/" + name + "/cacert.pem"
      for name in ("certifi", "pip/_vendor/certifi")}
CA_SHA = "188ae83f98b8adb53b0ff3380ce9f8725b945923acab8aa22f66363485390ff7"
NATIVE = {"SlyMotionReader.exe", "SlySafeHouseBridge.dll"}
EXAMPLES = {
    "canal-coupe": ("Canal Coupe.slyn", "canal-coupe"),
    "canal-taxi": ("Canal Taxi.slyn", "canal-taxi"),
    "jetpack": ("Survey Jetpack.slyn", "outback-survey-jetpack"),
    "npc-arena": ("NPC Arena.slyn", "npc-arena"),
    "pip-vs-cinder": ("Pip vs Cinder.slyn", "pip-vs-cinder"),
}
PROJECTS = {f"Samples/{folder}/{file}" for folder, (file, _) in EXAMPLES.items()}
PACKAGES = {name + ".sly3mod" for _, name in EXAMPLES.values()}
ASTRA = "astra-jetpack-pro.sly3mod"
GLSL = "shader-engine.sly3mod"
# Alternative looks share one approved guest. The Venice projects are generated
# from reviewed sources and the stock projects for this exact revision.
SHADERS = {
    "Studio Look.slyn": (GLSL, 1),
    "Luna Notte.slyn": ("Luna-Notte.sly3mod", 1),
    "Luna Notte v2.slyn": ("Luna-Notte-v2.sly3mod", 2),
    "Cinematic v2.slyn": ("Cinematic-v2.sly3mod", 2),
    "Studio Look v2.slyn": ("Studio-Look-v2.sly3mod", 2),
}
VENICE = {
    "Venice Adaptive.slyn": ("Venice-Adaptive.sly3mod", 1),
    "Venice Weather.slyn": ("Venice-Weather.sly3mod", 2),
}
PACKAGE_IDS = {name: Path(name).stem for name in PACKAGES | {ASTRA}}
PACKAGE_IDS.update({name: "shader-engine" for name, _ in (SHADERS | VENICE).values()})
REQUIRED = NATIVE | PROJECTS | {"SlyForge.Project.ico", "GuestSDK/include/sly/sdk.h", "GuestSDK/sly-validate.exe",
                     "licenses/nlohmann-json.txt", "licenses/Survey-Jetpack.md", "BUILD.txt",
                     "licenses/Microsoft.Bcl.Cryptography/THIRD-PARTY-NOTICES.TXT"}
REQUIRED.update("licenses/" + notice + ".txt" for notice in NOTICES)
# These assemblies use their exact NuGet package names. Keep the general DLL
# allowlist closed to other Microsoft packages.
REQUIRED.update(package + ".dll" for package in MANAGED_NOTICES if package.startswith("Microsoft."))
for product in ("SlySdk", "SlyForge.Cli"):
    REQUIRED.update(product + suffix for suffix in (".exe", ".dll", ".deps.json", ".runtimeconfig.json"))
REQUIRED.update("Toolchain/wasm32/bin/" + name for name in BINARIES)


def sha(path, method="sha256"):
    with path.open("rb") as file:
        return hashlib.file_digest(file, method).hexdigest()


def safe(name):
    parts = name.split("/")
    checked(len(name) <= 215 and name.isascii() and not re.search(r'[\x00-\x1f\x7f<>:"|?*\\]', name)
            and all(part and not part.endswith((".", " ")) and
                    not re.match(r"^(aux|con|prn|nul|com[0-9]|lpt[0-9])(\.|$)", part, re.I) for part in parts),
            "unsafe Windows filename")
    checked(not {p.lower() for p in parts} & {".git", ".env", ".ssh", "profiles", "recovery",
            "installations", "appdata", "saves", "users", "credentials", "privatekey", "extraction_manifest.json"},
            "unexpected local data")


def members(z, prefix="", *, blender=False):
    entries = z.infolist()
    checked(0 < len(entries) <= 16000 and sum(i.file_size for i in entries) <= 2 * 1024**3, "archive bounds")
    paths, files = {}, set()
    for entry in entries:
        full = entry.filename
        checked(full == entry.orig_filename and full.startswith(prefix) and entry.file_size <= 512 * 1024**2
                and entry.compress_type in (zipfile.ZIP_DEFLATED, zipfile.ZIP_STORED)
                and not (entry.flag_bits & 1) and not (entry.external_attr & 0x400)
                and stat.S_IFMT(entry.external_attr >> 16) in (0, stat.S_IFDIR if entry.is_dir() else stat.S_IFREG),
                "archive entry type")
        if full == prefix and entry.is_dir():
            continue
        name = full[len(prefix):]
        if entry.is_dir():
            name = name[:-1]
        safe(name)
        parts = name.split("/")
        for i in range(1, len(parts)+1):
            segment = "/".join(parts[:i])
            value = (segment, i < len(parts) or entry.is_dir())
            checked(paths.setdefault(segment.lower(), value) == value, "ambiguous archive path")
        if entry.is_dir():
            continue
        checked(name not in files, "duplicate entry")
        files.add(name)
        if name.lower().endswith((".key", ".pfx", ".p12", ".pem", ".pdb", ".dmp", ".secrets")):
            checked(blender and (name in CA or name in {"blender.pdb", "4.5/python/lib/venv/scripts/nt/python.pdb",
                    "4.5/python/lib/venv/scripts/nt/pythonw.pdb"}), "unexpected certificate, debug or key file")
        yield name, entry


def unpack(label, dest, prefix, origin):
    source = WORK / (label + ".zip")
    checked("sha256:" + sha(source) == origin[label]["digest"], label)
    dest.mkdir()
    with zipfile.ZipFile(source) as archive:
        for name, info in members(archive, prefix):
            file = dest / name
            file.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(info) as inp, file.open("xb") as out:
                shutil.copyfileobj(inp, out, 1024**2)
    if label in ("studio", "portable"):
        stamp = (dest / "BUILD.txt").read_text(encoding="utf-8").splitlines()
        checked(stamp.count("Source commit " + SHA) == 1, "wrong Workbench revision")


def amd64(file):
    with file.open("rb") as stream:
        checked(stream.read(2) == b"MZ", file.name)
        stream.seek(0x3c)
        stream.seek(struct.unpack("<I", stream.read(4))[0])
        checked(stream.read(6) == b"PE\0\0\x64\x86", "Windows x64 " + file.name)


def list_files(folder):
    return {f.relative_to(folder).as_posix(): f for f in folder.rglob("*") if f.is_file()}


def validate_studio():
    files = list_files(STUDIO)
    authoring = authoring_files(wb.SDK)
    verify_authoring_files(STUDIO, wb.SDK)
    checked(not (REQUIRED - files.keys()), "missing Studio files " + str(sorted(REQUIRED - files.keys())))
    for name in NATIVE | {"SlySdk.exe", "SlyForge.Cli.exe", "GuestSDK/sly-validate.exe"}:
        amd64(files[name])
    for name, expected in BINARIES.items():
        checked(digest(files["Toolchain/wasm32/bin/" + name]) == expected, "compiler " + name)
    for name, (_, expected) in NOTICES.items():
        checked(digest(files["licenses/" + name + ".txt"]) == expected, "license " + name)
    for name, file in files.items():
        if name in REQUIRED or name in authoring:
            checked(file.stat().st_size, name)
            continue
        if re.fullmatch(r"(?:ICSharpCode\.AvalonEdit|MoonSharp\.Interpreter|CommunityToolkit\.[a-z.]+|"
                        r"HelixToolkit(?:\.[a-z.]+)?|Microsoft\.Extensions\.[a-z.]+)\.dll", name, re.I):
            continue
        if name.startswith("licenses/") and file.suffix.lower() in ("", ".md", ".txt"):
            continue
        if name.startswith("Assets/Help/") and file.suffix.lower() == ".md":
            continue
        if name.startswith(("GuestSDK/include/", "GuestSDK/starter/", "GuestSDK/samples/")) and \
                file.suffix.lower() in (".md", ".c", ".cpp", ".h", ".hpp", ".rs", ".py", ".json"):
            continue
        raise ValueError(f"Unreviewed Studio file: {name}")
    for path in (STUDIO / "GuestSDK/include").rglob("*"):
        if path.is_file():
            checked(sha(path) == sha(wb.SDK / "guest" / path.relative_to(STUDIO / "GuestSDK")), "header " + path.name)


def shader_files(path, expected):
    checked(not path.is_symlink() and path.stat().st_size <= 1024**2, path.name)
    with zipfile.ZipFile(path) as archive:
        checked(len(archive.infolist()) == len(expected) and
                sum(i.file_size for i in archive.infolist()) <= 1024**2 and
                {name for name, _ in members(archive)} == expected, "shader inventory " + path.name)
        return {name: archive.read(name) for name in expected}


def shader_json(data):
    def unique(pairs):
        obj = dict(pairs)
        checked(len(obj) == len(pairs), "duplicate shader metadata")
        return obj
    return json.loads(data, object_pairs_hook=unique)


def check_shader(project, package, sample, version):
    stages = {"screen.vert", "post.frag", "common.glsl"}
    if version == 2:
        stages.add("pipeline.json")
    files = shader_files(project, {"mod.json", "manifest.json", "src/main.cpp"} | {"src/" + f for f in stages})
    checked(files["src/main.cpp"] == (sample / "src/main.cpp").read_bytes().replace(b"\r\n", b"\n"),
            "unexpected shader guest " + project.name)
    meta = shader_json(files["mod.json"])
    checked(set(meta) == {"format", "formatVersion", "apiVersion", "workspace", "id", "projectGuid", "name",
                          "author", "description", "version", "game", "regions", "changes"} and
            meta["format"] == "slymod" and meta["formatVersion"] == meta["apiVersion"] == 1 and
            meta["workspace"] == "slyforge.guest/1" and meta["id"] == "shader-engine" and
            meta["name"] == project.stem and meta["game"] == "sly3" and meta["regions"] == ["Europe", "USA"]
            and meta["changes"] == [], "shader identity " + project.name)
    # The only guest setting an example can change is its intensity.
    manifest = shader_json(files["manifest.json"])
    reference = shader_json((sample / "manifest.json").read_bytes())
    strength = manifest["settings"]["sf_shader_strength"]["default"]
    reference["settings"]["sf_shader_strength"]["default"] = strength
    checked(type(strength) in (float, int) and 0 <= strength <= 1 and manifest == reference and
            manifest["id"] == meta["id"] and manifest["version"] == meta["version"] and
            manifest["permissions"] == ["runtime.basic", "hud.write", "world.read"], "shader manifest " + project.name)
    sources = {}
    for name in stages:
        raw = files["src/" + name]
        text = raw.decode("utf-8-sig")
        checked(len(raw) <= 16384 and not text.startswith("\ufeff") and "\0" not in text and
                (name == "common.glsl" or text.strip()), project.name + " " + name)
        sources[name] = text
    if version == 2:
        pipeline = shader_json(sources["pipeline.json"])
        checked(type(pipeline["version"]) is int and pipeline["version"] == 2 and
                isinstance(pipeline["passes"], list) and pipeline["passes"], "shader pipeline " + project.name)

    mod = shader_files(package, {"mod.json", "binaries/main.wasm"})
    expected = {**manifest, "format": "safehouse-mod", "format_version": 3,
                **{k: meta[k] for k in ("name", "author", "description", "game", "regions")}}
    checked(shader_json(mod["mod.json"]) == expected, "packaged shader manifest " + package.name)
    tag = f"slyforge.shaders.{version}".encode()
    body = json.dumps({"studio-look": sources}, sort_keys=True, ensure_ascii=False, separators=(",", ":")).encode()
    wasm = mod["binaries/main.wasm"]
    checked(1 + len(tag) + len(body) <= 65536 and wasm.count(b"slyforge.shaders.") == 1 and
            wasm.endswith(bytes([len(tag)]) + tag + body), "packaged shader source " + package.name)
    return expected, wasm


def add_shader_example(root):
    # Workbench supplies the Studio Look checkout and package for this commit.
    sample = root / "samples/shader-studio"
    payload = WORK / "glsl"
    project = "Studio Look.slyn"
    stages = {"screen.vert", "post.frag", "common.glsl"}
    loose = {"manifest.json", "src/main.cpp"} | {"src/" + f for f in stages}
    # The game bundles its own loader and loose profiles. Check the same pins
    # as the game, but package only the independently built Studio projects.
    loader = "dist/shader-engine.sly3mod"
    profiles = {f"profiles/{profile}/{name}": digest
                for profile, entries in embed_shaders.PROFILES.items() for name, digest in entries.items()}
    files = list_files(sample)
    checked(all(not f.is_symlink() and f.resolve().is_relative_to(root.resolve()) for f in files.values()) and
            files.keys() == loose | {"README.md", loader} | profiles.keys() | SHADERS.keys() |
            {name for name, _ in SHADERS.values() if name != GLSL}, "shader sample inventory")
    embed_shaders.read(files[loader], embed_shaders.ENGINE)
    for path, digest in profiles.items():
        embed_shaders.read(files[path], digest, text=True)
    checked(set(list_files(payload)) == {GLSL, project} | {"source/" + f for f in loose},
            "unexpected GLSL sample files")
    checked(sha(payload / project) == sha(sample / project), "wrong shader project revision")
    workspace = shader_files(payload / project, loose | {"mod.json"})
    for path in loose:
        data = (payload / "source" / path).read_bytes()
        checked(data == workspace[path] == (sample / path).read_bytes().replace(b"\r\n", b"\n"),
                "shader checkout " + path)

    generated = WORK / "venice-projects"

    # Rebuild each non-stock snapshot in isolation. Keep the original download
    # bytes only where a published package already exists.
    copies = {}

    def stage(snapshot, name, version, package=None):
        target = WORK / "shader-rebuilt" / name
        if package is not None:
            manifest, wasm = check_shader(snapshot, package, sample, version)
        if name != GLSL:
            result = wb.run(PORTABLE / "SlyForge.Portable.exe", "build", snapshot, "--snapshot",
                            "--region", "both", "-o", target, capture=True)
            if package is None:
                package = target
                manifest, wasm = check_shader(snapshot, package, sample, version)
            else:
                rebuilt = shader_files(target, {"mod.json", "binaries/main.wasm"})
                checked(shader_json(rebuilt["mod.json"]) == manifest and rebuilt["binaries/main.wasm"] == wasm,
                        "rebuilt shader differs " + name)
            checked(result["id"] == manifest["id"] and result["regions"] == manifest["regions"] and
                    not result["runtimeTested"], "rebuilt shader identity " + name)
        copies[snapshot] = STUDIO / "Samples/shader-studio" / snapshot.name
        copies[package] = STUDIO / "Packages" / name

    for filename, (name, version) in SHADERS.items():
        source = payload if name == GLSL else sample
        stage(source / filename, name, version, source / name)

    # Stock files must pass validation before the generator reads them.
    generator = wb.ROOT / "tools/SlyForgeSDK/shaders/build_venice.py"
    generated.mkdir()
    subprocess.run([sys.executable, "-I", "-B", generator, generated, "--templates", sample],
                   check=True, timeout=60)
    checked(list_files(generated).keys() == VENICE.keys(), "generated shader inventory")
    for filename, (name, version) in VENICE.items():
        snapshot = generated / filename
        with zipfile.ZipFile(snapshot) as archive:
            prefix = "profiles/" + Path(name).stem.lower() + "/"
            for path in profiles:
                if path.startswith(prefix):
                    checked(archive.read("src/" + path[len(prefix):]) == files[path].read_bytes().replace(b"\r\n", b"\n"),
                            "Studio and bundled shader differ " + path)
        stage(snapshot, name, version)

    dest = STUDIO / "Samples/shader-studio"
    shutil.copytree(payload / "source", dest)
    for source, target in copies.items():
        checked(not target.exists(), "duplicate shader target " + target.name)
        shutil.copyfile(source, target)


def add_examples():
    root = wb.ROOT / "downloads/slyforge-sdk"
    universal = root / "universal"
    sums = {}
    for line in (universal / "SHA256SUMS.txt").read_text(encoding="utf-8-sig").splitlines():
        expected, path = line.split("  ", 1)
        checked(path not in sums and re.fullmatch("[0-9a-f]{64}", expected), "sample checksum row")
        sums[path] = expected

    def install(source, name):
        relative = source.relative_to(root).as_posix()
        safe(name)
        checked(not source.is_symlink() and source.resolve().is_relative_to(root.resolve()) and
                relative in sums and sha(source) == sums[relative], relative)
        target = STUDIO / name
        if target.exists():
            checked(name in PROJECTS and sha(target) == sums[relative], "Workbench sample mismatch " + name)
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)

    sources = list_files(universal / "Samples")
    checked({"universal/Samples/" + key for key in sources} ==
            {key for key in sums if key.startswith("universal/Samples/")}, "complete sample trees")
    for key, file in sources.items():
        name = "Samples/" + key
        checked(key.split("/")[0] in EXAMPLES and (name in PROJECTS or
                file.suffix.lower() in {".glb", ".h", ".cpp", ".json", ".md", ".png", ".wav"}), name)
        install(file, name)
    checked(list_files(universal / "Packages").keys() == PACKAGES, "the five universal mod packages")
    for package in sorted(PACKAGES):
        install(universal / "Packages" / package, "Packages/" + package)
    install(root / "samples/astra-jetpack-pro/dist" / ASTRA, "Packages/" + ASTRA)
    astra_dir = "samples/astra-jetpack-pro/"
    for relative in sums:
        if relative.startswith(astra_dir) and relative != astra_dir + "dist/" + ASTRA:
            checked(PurePosixPath(relative).suffix.lower() in {".glb", ".h", ".hpp", ".cpp", ".json", ".png",
                    ".wav", ".slyn"}, relative)
            install(root / relative, "Samples/astra-jetpack-pro/" + relative[len(astra_dir):])
    examples = {**EXAMPLES, "astra-jetpack-pro": ("Astra Jetpack Pro.slyn", "astra-jetpack-pro")}
    for folder, (filename, mod_id) in examples.items():
        path = STUDIO / "Samples" / folder
        with zipfile.ZipFile(path / filename) as z:
            for name, info in members(z):
                if name.startswith(("files/", "include/", "src/")) or name == "manifest.json":
                    checked((path / name).read_bytes() == z.read(info), "sample differs from snapshot " + name)
            if folder == "astra-jetpack-pro":
                model = root / astra_dir / "art/Astra Jetpack Pro.glb"
                checked(model.read_bytes() == z.read("editor/jetpack/source.glb"), "Astra editable model")
                shutil.copyfile(model, path / model.name)
        checked(json.loads((path / "manifest.json").read_bytes())["id"] == mod_id, folder)
    add_shader_example(root)


def validate_host(run):
    files = list_files(HOST)
    manifest = {}
    for line in (HOST / "SHA256SUMS.txt").read_text(encoding="utf-8-sig").splitlines():
        hashcode, name = line.split("  ", 1)
        checked(name not in manifest and re.fullmatch("[0-9a-f]{64}", hashcode), "host checksum row")
        manifest[name] = hashcode
    checked(manifest.keys() == files.keys() - {"SHA256SUMS.txt"}, "host manifest membership")
    for key, hashcode in manifest.items():
        checked(sha(files[key]) == hashcode, "host digest " + key)
    build = (HOST / "BUILD.txt").read_text(encoding="utf-8").splitlines()
    checked("Commit " + SHA in build and f"Run {run['run']} attempt {run['attempt']}" in build, "host revision")
    folder = HOST / "bin"
    deps = (folder / "playtest-dependencies.txt").read_text(encoding="utf-8-sig").splitlines()
    checked(0 < len(deps) < 64 and len(set(d.lower() for d in deps)) == len(deps) and
            all(re.fullmatch(r"[a-z0-9+_.-]+\.dll", d, re.I) for d in deps), "host dependency names")
    binaries = {"Sly3-Release.exe", "SlyForgeWorldEditor.dll", "safehouse.exe"}
    checked(not set(deps) & binaries, "unexpected host dependency")
    checked(stage_shaderc.DLL in deps, "missing Vulkan shader compiler in playtest-dependencies.txt")
    stage_shaderc.verify(folder)
    for name in binaries | set(deps):
        amd64(folder / name)
    regular = {"BUILD.txt", "portable.txt", "SHA256SUMS.txt", "bin/playtest-dependencies.txt"}
    regular.update("bin/" + f for f in binaries | set(deps))
    for name in files.keys() - regular:
        checked(name == "bin/licenses/ffmpeg/COPYING.LGPLv2.1" or
                (name.startswith("bin/licenses/") and files[name].suffix.lower() in ("", ".md", ".txt")),
                "unexpected host entry " + name)
    for notice in ("THIRD_PARTY_NOTICES.md", "WAMR/LICENSE", "stb/LICENSE", "libchdr/LICENSE.txt",
                   "AtkinsonHyperlegible/OFL.txt", "NotoSans/OFL.txt", "sdl2/LICENSE.txt", "faudio/LICENSE",
                   "llvm-mingw/LICENSE.TXT", "glfw/LICENSE.md", "common/lz4.txt"):
        checked((folder / "licenses" / notice).stat().st_size, notice)
    ffmpeg = folder / "licenses/ffmpeg"
    checked((ffmpeg / "COPYING.LGPLv2.1").stat().st_size and
            (ffmpeg / "BUILD-CONFIGURATION.txt").read_text().splitlines()[0] == "ffmpeg-7.1.1 windows" and
            "avcodec-61.dll" in {d.lower() for d in deps}, "FFmpeg license and configuration")
    return deps


def vendor_files(origin):
    origin["thirdParty"] = {}
    for name, (url, expected, size) in EXTERNAL.items():
        dest = KIT / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["curl.exe", "--fail", "--location", "--proto", "=https", "--retry", "3",
                        "--silent", "--show-error", "--max-filesize", str(512 * 1024**2),
                        "--output", dest, url], check=True, timeout=600)
        method = "sha512" if len(expected) == 128 else "sha256"
        checked((size is None or size == dest.stat().st_size) and sha(dest, method) == expected, name)
        origin["thirdParty"][name] = {"url": url, method: expected, "sha256": sha(dest)}
    # Microsoft publishes the x64 desktop installer with a SHA-512 digest.
    wb.run("pwsh", "-NoProfile", "-NonInteractive", "-File", HERE / "Check.ps1", "-Runtime", DATA / DOTNET)


def publish_editor(deps):
    # This is the only SDK target that has to be republished. Keep both host
    # identities embedded in the DLL, with independent executable locations.
    editor = STUDIO / "WorldEditor"
    guest = WORK / "runtime"
    guest.mkdir()
    shutil.copytree(HOST / "bin", editor, ignore=shutil.ignore_patterns("safehouse.exe"))
    links = {}
    for name in ["Sly3-Release.exe", "playtest-dependencies.txt", *deps]:
        shutil.copyfile(editor / name, guest / name)
        links["GuestRuntime/" + name] = "WorldEditor/" + name
    shutil.copyfile(editor / "licenses/WAMR/LICENSE", guest / "WAMR-LICENSE.txt")
    links["GuestRuntime/WAMR-LICENSE.txt"] = "WorldEditor/licenses/WAMR/LICENSE"
    for file in sorted((editor / stage_shaderc.NOTICES).glob("*.txt")):
        name = file.relative_to(editor).as_posix()
        links["GuestRuntime/" + name] = "WorldEditor/" + name
    shutil.copytree(STUDIO / "Toolchain/wasm32", WORK / "wasm32")
    shutil.copyfile(STUDIO / "GuestSDK/sly-validate.exe", wb.VALIDATOR)
    (WORK / "global.json").write_text(json.dumps({"sdk": {"version": "9.0.321", "rollForward": "disable"}}))
    built = wb.publish("native/SlySdk.Native/SlySdk.Native.csproj", "bound-editor",
                       "-p:IncludeSlyForgePlaytest=true", "-p:IncludeSlyForgeAuthoringSamples=true",
                       f"-p:WorldEditorDirectory={editor}", f"-p:GuestRuntimeDirectory={guest}",
                       f"-p:SafeHouseBridgePath={STUDIO / 'SlySafeHouseBridge.dll'}",
                       f"-p:SafeHouseSourceDirectory={wb.ROOT / 'Sly3-Release'}")
    for suffix in ("runtimeconfig.json", "deps.json"):
        original = json.loads((STUDIO / ("SlySdk." + suffix)).read_bytes())
        current = json.loads((built / ("SlySdk." + suffix)).read_bytes())
        checked(original == current, f"Different WPF dependencies in {suffix}")
    for directory in ("WorldEditor", "GuestRuntime"):
        checked(sha(built / directory / "Sly3-Release.exe") == sha(editor / "Sly3-Release.exe"), directory)
        checked(sha(built / directory / stage_shaderc.DLL) == sha(editor / stage_shaderc.DLL), directory)
    for name, path in list_files(built / "GuestSDK").items():
        checked(sha(path) == sha(STUDIO / "GuestSDK" / name), "different editor guest file " + name)
    shutil.copyfile(built / "SlySdk.dll", STUDIO / "SlySdk.dll")
    return links


def payload(links):
    records = {}
    def record(target, member, kind, size, hashcode):
        safe(target)
        checked(target.lower() not in records, "duplicate payload destination " + target)
        records[target.lower()] = (hashcode, str(size), kind, member, target)

    files = list_files(STUDIO)
    with zipfile.ZipFile(DATA / "Studio.zip", "x", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, file in sorted(files.items()):
            safe(name)
            z.write(file, name)
            record(name, name, "S", file.stat().st_size, sha(file))
    # A single compressed copy. The installer writes separate regular files
    # for the guest and the world editor, without hardlinks or external DLL paths.
    for target, name in links.items():
        record(target, name, "S", files[name].stat().st_size, sha(files[name]))

    blender_names = set()
    with zipfile.ZipFile(DATA / (BLENDER + ".zip")) as z:
        for name, entry in members(z, BLENDER + "/", blender=True):
            blender_names.add(name)
            with z.open(entry) as stream:
                checksum = hashlib.file_digest(stream, "sha256").hexdigest()
            if name in CA:
                checked(checksum == CA_SHA, "Blender certificate bundle")
            record("Blender/" + name, entry.filename, "B", entry.file_size, checksum)
    checked(len(blender_names) == 5478 and blender_names.issuperset(CA | {"blender.exe", "copyright.txt",
            "license/license.md", "license/licenses.json", "license/spdx/GPL-2.0-or-later.txt",
            "license/spdx/GPL-3.0-or-later.txt"}), "Blender inventory or licenses")
    (DATA / "files.tsv").write_text("".join("\t".join(row) + "\n" for row in records.values()),
                                    encoding="utf-8", newline="\n")
    return records


def studio_version():
    project = ET.parse(wb.SDK / "native/SlySdk.Native/SlySdk.Native.csproj")
    version = project.findtext("PropertyGroup/Version", "")
    checked(re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version) and
            tuple(map(int, version.split("."))) >= (1, 1, 0), "Studio version for Windows Apps")
    checked(project.findtext("PropertyGroup/InformationalVersion") == version,
            "The Studio build and installer must advertise the same version")
    return version


def bootstrap(records, version):
    # Pin every input used by the installer directly in the setup program.
    fields = {"Version": version, "Manifest": sha(DATA / "files.tsv"), "AppHash": sha(DATA / "Studio.zip"),
              "BlenderHash": sha(DATA / (BLENDER + ".zip")), "BlenderRoot": BLENDER,
              "NetHash": sha(DATA / DOTNET), "NetFile": DOTNET, "ShortRevision": SHA[:10]}
    generated = WORK / "Constants.cs"
    generated.write_text(f'[assembly:System.Reflection.AssemblyFileVersion("{version}.0")]\n' +
        '[assembly:System.Reflection.AssemblyProduct("SlyForge Studio")]\n' +
        "internal static class Pins {\n" +
        "".join(f' internal const string {key} = "{value}";\n' for key, value in fields.items()) +
        f" internal const long Space = {sum(int(row[1]) for row in records.values()) + 256 * 1024**2}L;\n" +
        f" internal const int Longest = {max(len(row[4]) for row in records.values())};\n" +
        f" internal const int Count = {len(records)};\n" + "}\n", encoding="utf-8")
    compiler = Path(os.environ["SystemRoot"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
    common = ["/nologo", "/platform:x64", "/optimize+", "/codepage:65001",
              "/reference:System.IO.Compression.dll", "/reference:System.Windows.Forms.dll",
              "/reference:System.Drawing.dll", "/reference:Microsoft.CSharp.dll",
              generated, HERE / "Setup.cs", HERE / "StudioMaintenance.cs", HERE / "StudioShell.cs"]
    wb.run(compiler, "/target:winexe", f"/out:{KIT / 'Setup.exe'}",
           f"/win32icon:{wb.SDK / 'src/media/slyforge-app.ico'}",
           f"/resource:{wb.SDK / 'src/media/slyforge-app.ico'},SlyForge.ico", *common)
    # Test data and transaction failure injection never enter the product.
    wb.run(compiler, "/target:exe", "/main:StudioMaintenanceChecks", "/define:STUDIO_FIXTURE",
           f"/out:{WORK / 'StudioMaintenanceChecks.exe'}", *common, HERE / "StudioMaintenanceChecks.cs")
    amd64(KIT / "Setup.exe")


def assemble_download():
    shutil.copyfile(HERE / "READ-ME.txt", KIT / "READ-ME.txt")
    files = list_files(KIT)
    allowed = set(EXTERNAL) | {"Payload/Studio.zip", "Payload/files.tsv", "Setup.exe", "READ-ME.txt", "ORIGIN.json"}
    checked(files.keys() == allowed, "unexpected final file")
    checks = "".join(f"{sha(files[name])}  {name}\n" for name in sorted(files))
    (KIT / "SHA256SUMS.txt").write_text(checks, encoding="utf-8", newline="\n")
    # Already compressed archives are stored verbatim, keeping the outer ZIP
    # streamable on a small runner. No build folder can be uploaded by accident.
    FINAL.parent.mkdir()
    with zipfile.ZipFile(FINAL, "x", compression=zipfile.ZIP_STORED) as z:
        for name, source in list_files(KIT).items():
            z.write(source, "SlyForge/" + name)
    checked(FINAL.stat().st_size < 2 * 1024**3, "full installer too large")
    result = WORK / "checked"
    with zipfile.ZipFile(FINAL) as z:
        checked(len(z.infolist()) == len(allowed) + 1, "full archive membership")
        for entry in z.infolist():
            name = entry.filename.removeprefix("SlyForge/")
            checked(name in allowed | {"SHA256SUMS.txt"}, name)
            path = Path(z.extract(entry, result))
            checked(sha(path) == sha(KIT / name), "final ZIP entry " + name)
    return result / "SlyForge"


def smoke(folder):
    # Exercise setup's exact file-verification and staging implementation in a
    # disposable folder. No shortcut, registry operation or runtime installer.
    staged = WORK / "stage-check"
    wb.run(folder / "Setup.exe", "--layout-check", cwd=folder, timeout=90)
    wb.run(folder / "Setup.exe", "--stage-check", cwd=folder, timeout=600)
    repeat = subprocess.run([folder / "Setup.exe", "--stage-check"], cwd=folder, timeout=25)
    checked(repeat.returncode == 1, "setup must preserve an existing installation")
    wb.run(WORK / "StudioMaintenanceChecks.exe", cwd=WORK, timeout=180)
    wb.note("Checked the complete ownership inventory and the isolated upgrade, rollback and removal scenarios.")
    wb.run("pwsh", "-NoProfile", "-NonInteractive", "-File", HERE / "Check.ps1", "-Stage", staged)
    for name in ("WorldEditor", "GuestRuntime"):
        path = staged / name / "Sly3-Release.exe"
        checked(sha(path) == sha(HOST / "bin/Sly3-Release.exe"), name)
        wb.run(sys.executable, "-I", HERE / "stage_shaderc.py", "check", path.parent, timeout=60)
    amd64(staged / "Blender/blender.exe")
    version = subprocess.check_output([staged / "Blender/blender.exe", "--version"], cwd=staged, timeout=60)
    checked(b"Blender 4.5.18" in version, "bundled Blender version")
    wb.run(sys.executable, "-B", wb.ROOT / "scripts/slyforge/test_world_bridge.py",
           staged / "SlySafeHouseBridge.dll")
    wb.run(sys.executable, "-B", wb.SDK / "native/MotionReader/test_motion_reader.py",
           staged / "SlyMotionReader.exe")
    empty = WORK / "no-game"
    empty.mkdir()
    result = subprocess.run([staged / "GuestRuntime/Sly3-Release.exe", "--editor-skin-read", empty,
                             "1", "0", "25", "51", empty / "missing.sfb"],
                            cwd=empty, capture_output=True, timeout=20)
    checked(result.returncode == 2 and b"Expected a local game installation" in result.stderr and
            not (empty / "missing.sfb").exists(), "embedded skin reader must reject missing game data")
    wb.run(staged / "SlyForge.Cli.exe", "doctor", cwd=staged)
    cli = PORTABLE / "SlyForge.Portable.exe"
    check_packages(staged, cli)
    wb.smoke_ui(staged, "model-studio", "checks.txt")
    wb.test_levels(staged, cli)
    wb.test_workbench(staged, cli)
    wb.note("Verified the installed file set, both host fingerprints, the CLI and the Studio smoke projects.")


def check_packages(staged, cli):
    checked(list_files(staged / "Packages").keys() == PACKAGE_IDS.keys(), "staged package inventory")
    for name, mod_id in sorted(PACKAGE_IDS.items()):
        package = staged / "Packages" / name
        report = wb.run(cli, "inspect", package, "--region", "both", capture=True)
        checked(report["regions"] == ["Europe", "USA"] and report["capabilities"]["inspection"] == "validated-package"
                and report["id"] == mod_id and sha(package) == sha(STUDIO / "Packages" / name),
                "PAL and USA package " + name)
    wb.note(f"Verified the sample projects and all {len(PACKAGE_IDS)} dual-region packages, including "
            f"{len(SHADERS) + len(VENICE)} alternative shader-engine looks.")


def main():
    checked(wb.WIN and not os.getenv("GH_READ") and not os.getenv("GITHUB_TOKEN"), "isolated assembly step")
    origin = json.loads((WORK / "inputs.json").read_text(encoding="utf-8"))
    checked(origin["commit"] == SHA and origin["repository"] == os.environ["GITHUB_REPOSITORY"], "revision")
    checked(shutil.disk_usage(WORK).free > 7 * 1024**3, "available space on the assembly runner")
    unpack("studio", STUDIO, wb.STUDIO + "/", origin)
    unpack("portable", PORTABLE, wb.PORTABLE + "/", origin)
    unpack("glsl", WORK / "glsl", "", origin)
    unpack("host", HOST, "", origin)
    validate_studio()
    add_examples()
    deps = validate_host(origin["host"])
    vendor_files(origin)
    origin["originalEditor"] = sha(STUDIO / "SlySdk.dll")
    links = publish_editor(deps)
    origin.update({"editor": sha(STUDIO / "SlySdk.dll"), "hostExecutable": sha(HOST / "bin/Sly3-Release.exe"),
                   "assemblyRun": os.environ["GITHUB_RUN_ID"], "copies": links})
    version = studio_version()
    origin["studioVersion"] = version
    (STUDIO / "BUILD.txt").write_text(f"SlyForge Studio {version} for Windows x64\n"
        f"Source commit {SHA}\nNo game data is included. Use your own lawful extraction.\n", encoding="utf-8")
    for path in (KIT / "ORIGIN.json", STUDIO / "ORIGIN.json"):
        path.write_text(json.dumps(origin, indent=2) + "\n", encoding="utf-8")
    records = payload(links)
    bootstrap(records, version)
    smoke(assemble_download())
    wb.note(f"{FINAL.name} at {SHA} contains {len(records)} installed files. ZIP SHA-256 {sha(FINAL)}")


if __name__ == "__main__":
    main()
