"""Build the workbench on hosted GitHub runners. No installed game or Studio is used."""
import json
import os
from pathlib import Path
import subprocess
import sys
import zipfile

from bundle import archive, checked, digest, get_wasi, restore, stage, verify_authoring_files


if os.environ.get("GITHUB_ACTIONS") != "true" or os.environ.get("RUNNER_ENVIRONMENT") != "github-hosted":
    raise SystemExit("Use the SlyForge Workbench workflow on GitHub-hosted runners.")

ROOT = Path(os.environ["GITHUB_WORKSPACE"])
SDK = ROOT / "tools/SlyForgeSDK"
SAMPLES = ROOT / "downloads/slyforge-sdk/universal"
TEMP = Path(os.environ["RUNNER_TEMP"])
WORK = TEMP / "workbench"
WIN = sys.platform == "win32"
RID = "win-x64" if WIN else "linux-x64"
EXE = ".exe" if WIN else ""
VALIDATOR = TEMP / ("sly-validate" + EXE)
NUGET = WORK / "packages"
STUDIO = "SlyForge-Studio-win-x64"
PORTABLE = "SlyForge-Portable-" + RID
os.environ["NUGET_PACKAGES"] = str(NUGET)
os.environ["DOTNET_CLI_HOME"] = str(WORK / "dotnet-home")


def note(line):
    print(line, flush=True)
    with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as file:
        print(line + "\n", file=file)


def run(*args, capture=False, cwd=WORK, timeout=600):
    result = subprocess.run(args, cwd=cwd, timeout=timeout, check=True,
                            stdout=subprocess.PIPE if capture else None)
    if capture:
        return json.loads(result.stdout)


def publish(project, name, *properties, bundled=False):
    output = WORK / name
    kit = [f"-p:GuestValidatorPath={VALIDATOR}", f"-p:GuestToolchainDirectory={WORK / 'wasm32'}"] if WIN else [
        f"-p:LinuxValidatorPath={VALIDATOR}"]
    run("dotnet", "publish", SDK / project, "-r", RID, "-c", "Release", "--self-contained",
        str(bundled).lower(), "-o", output, "-p:DebugType=None", "-p:DebugSymbols=false",
        "-p:ContinuousIntegrationBuild=true", "--nologo", *kit, *properties)
    return output


def build():
    WORK.mkdir()
    (WORK / "dist").mkdir()
    (WORK / "global.json").write_text(json.dumps({"sdk": {"version": "9.0.321", "rollForward": "disable"}}))
    run("dotnet", "--version")
    checked(VALIDATOR.is_file(), f"Missing validator {VALIDATOR}")
    if WIN:
        get_wasi(WORK)
    portable = publish("portable/SlyForge.Portable.csproj", "portable", bundled=True)
    files = stage(portable, SDK, NUGET, VALIDATOR, RID, desktop=False)
    archive(WORK, PORTABLE, files, note)
    if not WIN:
        return
    # The public command parser is at guest/cli/Program.cs. The workbench project
    # explicitly links it, so do not include it twice from the same directory.
    cli = publish("guest/cli/SlyForge.Cli.csproj", "cli", f"-p:PublicSdk={SDK}",
                  "-p:EnableDefaultCompileItems=false")
    publish("guest/tests/regions/Regions.csproj", "regions")
    studio = publish("native/SlySdk.Native/SlySdk.Native.csproj", "studio",
                     "-p:IncludeSlyForgePlaytest=false", "-p:IncludeSlyForgeAuthoringSamples=true",
                     f"-p:SafeHouseSourceDirectory={ROOT / 'Sly3-Release'}")
    files = stage(studio, SDK, NUGET, VALIDATOR, RID, desktop=True)
    files["SlyMotionReader.exe"] = TEMP / "SlyMotionReader.exe"
    files["SlySafeHouseBridge.dll"] = TEMP / "bridge/SlySafeHouseBridge.dll"
    files["licenses/nlohmann-json.txt"] = ROOT / "licenses/nlohmann-json.txt"
    starters = sorted(SAMPLES.glob("Samples/*/*.slyn"))
    checked(len(starters) == 5, "Expected five universal starters in the project browser")
    for starter in starters:
        files[starter.relative_to(SAMPLES).as_posix()] = starter
    for name in (".exe", ".dll", ".deps.json", ".runtimeconfig.json"):
        files["SlyForge.Cli" + name] = cli / ("SlyForge.Cli" + name)
    archive(WORK, STUDIO, files, note)


def smoke_ui(studio, flag, report):
    output = WORK / flag
    output.mkdir()
    try:
        # No game profile, installation, test player or private data is supplied.
        run(studio / "SlySdk.exe", "--smoke-" + flag, output, timeout=240, cwd=studio)
        lines = (output / report).read_text(encoding="utf-8-sig").splitlines()
        checked(lines and all(line.startswith("PASS ") for line in lines), "Incomplete WPF checks")
    except Exception:
        error = output / "smoke-error.txt"
        if error.exists():
            print(error.read_text(encoding="utf-8-sig")[:4000], file=sys.stderr)
        raise
    note(f"Windows UI {flag} passed {len(lines)} checks.")
    return output


def test_levels(studio, cli):
    levels = smoke_ui(studio, "water-light", "water-light.txt")
    for item, scope, records in (("plain", "none", []), ("islands", "custom-level", []),
                                 ("Europe", "native-world", [3, 4]), ("USA", "native-world", [4]),
                                 ("common-Europe", "native-world", [3, 4]), ("common-USA", "native-world", [3, 4])):
        path = levels / (item + ".sly3mod")
        before = digest(path)
        outcome = run(cli, "inspect", path, capture=True)
        caps = outcome["capabilities"]
        checked(caps["inspection"] == "metadata-only" and caps["atmosphereScope"] == scope and
                caps["nativeAtmosphereRecords"] == records and before == digest(path), item)
        if item.startswith("common-"):
            checked(outcome["regions"] == ["Europe", "USA"], item + " dual-region export")
    note("Portable recognized the Studio environment exports and preserved the original bytes.")


def test_workbench(studio, cli):
    verify_authoring_files(studio, SDK)
    ui = smoke_ui(studio, "workbench-v1", "checks.txt")
    package, = (ui / "release").rglob("*.sly3mod")
    doc = run(cli, "inspect", package, "--region", "both", capture=True)
    checked(doc["regions"] == ["Europe", "USA"] and doc["capabilities"]["inspection"] == "validated-package"
            and not doc["runtimeTested"], "Expected one approved-format guest for both regions")
    note("The workbench produced one PAL and USA package. The game was not started.")


def test_examples(cli):
    examples = sorted(SAMPLES.glob("Samples/*/*.slyn"))
    examples.append(SAMPLES.parent / "samples/astra-jetpack-pro/Astra Jetpack Pro.slyn")
    checked(len(examples) == 6, "Missing universal projects")
    expected_ids = set()
    for project in examples:
        slug = project.parent.name
        mod = "outback-survey-jetpack" if slug == "jetpack" else slug
        packages = project.parent / "dist" if slug == "astra-jetpack-pro" else SAMPLES / "Packages"
        original = run(cli, "inspect", packages / (mod + ".sly3mod"), "--region", "both", capture=True)
        checked(original["id"] == mod and original["regions"] == ["Europe", "USA"], mod)
        rebuilt = run(cli, "build", project, "--snapshot", "--region", "both", "-o",
                      WORK / (mod + ".sly3mod"), capture=True)
        for field in ("id", "version", "family", "abi", "regions", "permissions", "dependencies"):
            checked(original[field] == rebuilt[field], f"{mod} changed {field} when rebuilt")
        checked(not rebuilt["runtimeTested"], "A build must not claim gameplay coverage")
        expected_ids.add(mod)
        note(f"Rebuilt {mod} on {RID} with matching identity, permissions and PAL/USA support.")
    checked(len(expected_ids) == 6, "Duplicate starter IDs")


def test_glsl(cli):
    example = SAMPLES.parent / "samples/shader-studio"
    project = example / "Studio Look.slyn"
    target = WORK / "shader-engine.sly3mod"
    result = run(cli, "build", project, "--snapshot", "--region", "both", "-o", target, capture=True)
    checked(result["id"] == "shader-engine" and result["regions"] == ["Europe", "USA"], "GLSL editions")
    report = run(cli, "inspect", target, "--region", "both", capture=True)
    checked("world.read" in report["permissions"] and not report["runtimeTested"], "GLSL permissions")
    with zipfile.ZipFile(project) as workspace, zipfile.ZipFile(target) as mod:
        wasm = mod.read("binaries/main.wasm")
        marker = b"slyforge.shaders.1"
        checked(wasm.count(marker) == 1, "Expected one approved shader section")
        effects = json.loads(wasm.split(marker)[1])
        files = ("screen.vert", "common.glsl", "post.frag")
        expected = {key: workspace.read("src/" + key).decode("utf-8") for key in files}
        checked(effects == {"studio-look": expected}, "GLSL source changed during packaging")
        with zipfile.ZipFile(WORK / "dist" / f"SlyForge-GLSL-{RID}.zip", "w", zipfile.ZIP_DEFLATED) as bundle:
            for name in sorted(set(workspace.namelist()) - {"mod.json"}):
                source = workspace.read(name)
                checked((example / name).read_bytes().replace(b"\r\n", b"\n") == source, name)
                bundle.writestr("source/" + name, source)
            bundle.write(project, project.name)
            bundle.write(target, target.name)
    note("GLSL sources, approval metadata and dual-region .sly3mod verified.")


def test():
    checked(__debug__, "Python assertions must be enabled")
    cli = restore(WORK, PORTABLE) / ("SlyForge.Portable" + EXE)
    test_examples(cli)
    test_glsl(cli)
    for name in ("compatibility", "environments", "portable"):
        run(sys.executable, "-B", SDK / f"portable/test_{name}.py", cli, timeout=900)
        note(f"Portable {name} passed on {RID}.")
    if not WIN:
        return
    studio = restore(WORK, STUDIO)
    standard = studio / "SlyForge.Cli.exe"
    run(standard, "doctor", cwd=studio)
    run(WORK / "regions/Regions.exe", WORK / "regional-exports", "--export")
    failures = []
    for label, probe in (
        ("World inspector", lambda: run(sys.executable, "-B", ROOT / "scripts/slyforge/test_world_bridge.py",
                                       studio / "SlySafeHouseBridge.dll")),
        ("Motion reader", lambda: run(sys.executable, "-B", SDK / "native/MotionReader/test_motion_reader.py",
                                      studio / "SlyMotionReader.exe")),
        ("PAL and USA", lambda: run(sys.executable, "-B", SDK / "portable/test_dual_levels.py", standard, cli, timeout=900)),
        ("Model Studio", lambda: smoke_ui(studio, "model-studio", "checks.txt")),
        ("Atmospheres", lambda: test_levels(studio, cli)),
        ("Workbench", lambda: test_workbench(studio, cli)),
    ):
        try:
            probe()
            note(f"{label} checks passed.")
        except Exception as error:
            error.add_note(label)
            failures.append(error)
    if failures:
        raise ExceptionGroup("Studio checks failed", failures)


if __name__ == "__main__":
    {"build": build, "test": test}[sys.argv[1]]()
