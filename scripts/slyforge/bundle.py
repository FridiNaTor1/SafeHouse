"""Allowlist the files in the SDK downloads. Never upload publish or test folders."""
from hashlib import file_digest
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import subprocess
import tarfile
import zipfile


WASI_URL = ("https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-35/"
            "wasi-sdk-35.0-x86_64-windows.tar.gz")
WASI_HASH = "1B7B1A913800D15A033E70EC0D2EA5809023E683E08D0D57FD88C752545935AB"
BINARIES = {
    "clang.exe": "D5A4FEB2372C76B393CB55659D9CF785F5B3C1A0388BB8158155FE2BDB8B5611",
    "wasm-ld.exe": "9A5B8E6B5D8DF6DFFDD8736610EA00892EB66C1D64B35E76FEB1112E914AAD0D",
    "libxml2.dll": "4C47528E309B2995DFEB1F652296823E72F25324B6FCF472F096FE2DE1F3D988",
}
# Text notices for the WASI SDK and packages that reference an upstream
# license instead of shipping its text. Pin the source revision and raw bytes.
NOTICES = {
    "LLVM": ("llvm/llvm-project/5b10d2d74929eae78912771222c9855af97496f4/llvm/LICENSE.TXT",
             "8D85C1057D742E597985C7D4E6320B015A9139385CFF4CBAE06FFC0EBE89AFEE"),
    "libxml2": ("GNOME/libxml2/v2.15.2/Copyright",
                "5D4873884A890122A4B9B20AD56AC6F7DA1D796A5BFCF04A427970AC96217626"),
    "AvalonEdit": ("icsharpcode/AvalonEdit/862415d51eddc9eac93f462dbc522ffbf929cd52/LICENSE",
                   "7CFE74F11EAEF7A239E7C63D33595F924E7922FB3E3F3651014389620B228A07"),
    "MoonSharp": ("moonsharp-devs/moonsharp/3154416e535ab96c0d52bf12e3e472985a1532f4/LICENSE",
                  "0D42AEDD4C41975A7C4E616703DB9423C4BEA0E5108E57E045809A2CB9FB386C"),
    "Microsoft.IdentityModel": (
        "AzureAD/azure-activedirectory-identitymodel-extensions-for-dotnet/"
        "c12c2c787769479031888f48b8101186299741bd/LICENSE.txt",
        "CBA03F5387B05405E56B688376421ACAE396136AF4B5116738DC6E5160F87DDD"),
    "Microsoft.Bcl.Cryptography": (
        "dotnet/dotnet/70751fcf866e05a69b085a8d9e233b5da81aef80/src/runtime/LICENSE.TXT",
        "CFC21F5E8BD655AE997EEC916138B707B1D290B83272C02A95C9F821B8C87310"),
}
# The four IdentityModel packages declare the same MIT license and repository
# commit in their nuspecs. Require a fresh review when a package version changes.
MANAGED_NOTICES = {
    "AvalonEdit": ("6.3.1.120", "AvalonEdit"),
    "MoonSharp": ("2.0.0", "MoonSharp"),
    "Microsoft.IdentityModel.Abstractions": ("8.26.0", "Microsoft.IdentityModel"),
    "Microsoft.IdentityModel.JsonWebTokens": ("8.26.0", "Microsoft.IdentityModel"),
    "Microsoft.IdentityModel.Logging": ("8.26.0", "Microsoft.IdentityModel"),
    "Microsoft.IdentityModel.Tokens": ("8.26.0", "Microsoft.IdentityModel"),
    "Microsoft.Bcl.Cryptography": ("10.0.16", "Microsoft.Bcl.Cryptography"),
}


def checked(value, context):
    if not value:
        raise ValueError(f"Workbench check failed for {context}")


def digest(path):
    with path.open("rb") as source:
        return file_digest(source, "sha256").hexdigest().upper()


def fetch(url, expected, target):
    subprocess.run(["curl.exe", "--fail", "--location", "--proto", "=https", "--retry", "3",
                    "--silent", "--show-error", "--output", target, url], check=True, timeout=600)
    checked(digest(target) == expected, target.name)


def get_wasi(work):
    archive = work / "wasi-sdk.tar.gz"
    fetch(WASI_URL, WASI_HASH, archive)
    output = work / "wasm32/bin"
    output.mkdir(parents=True)
    with tarfile.open(archive, "r|gz") as tar:
        for entry in tar:
            name = PurePosixPath(entry.name)
            if name.parent.name != "bin" or name.name not in BINARIES:
                continue
            checked(entry.isfile() and entry.size <= 128 * 1024**2, entry.name)
            path = output / name.name
            with tar.extractfile(entry) as source, path.open("xb") as dest:
                shutil.copyfileobj(source, dest)
            checked(digest(path) == BINARIES[name.name], path)
    checked({p.name for p in output.iterdir()} == BINARIES.keys(), "WASI SDK tool set")
    for package, (source, checksum) in NOTICES.items():
        fetch("https://raw.githubusercontent.com/" + source, checksum, work / (package + ".txt"))


def package_files(files, nuget, name, version, *, managed_root=None):
    package = nuget / name.lower() / version
    if not package.exists():
        package = Path(os.environ["DOTNET_ROOT"]) / "packs" / name / version
    checked(package.is_dir(), name)
    notices = [p for p in package.iterdir() if p.is_file() and
               p.name.lower().startswith(("license", "third-party-notices", "thirdpartynotices"))]
    if managed_root is None:
        checked(notices, f"license for {name}")
    elif name in MANAGED_NOTICES:
        expected, notice = MANAGED_NOTICES[name]
        checked(version == expected, f"unreviewed license for {name} {version}")
        source = managed_root / (notice + ".txt")
        checked(source.is_file() and not source.is_symlink() and digest(source) == NOTICES[notice][1],
                f"license for {name}")
        files[f"licenses/{notice}.txt"] = source
    else:
        # A third-party notice alone does not supply the package's own license.
        checked(any(p.name.lower().startswith("license") and p.stat().st_size for p in notices),
                f"license for {name}")
    for path in notices:
        files[f"licenses/{name}/{path.name}"] = path
    return package


def managed_dependencies(files, app, nuget):
    data = json.loads((app / "SlySdk.deps.json").read_bytes())
    for name, metadata in data["targets"][data["runtimeTarget"]["name"]].items():
        if data["libraries"][name]["type"] != "package":
            continue
        runtime = [PurePosixPath(k).name for k in metadata.get("runtime", {}) if k.endswith(".dll")]
        if not runtime:
            continue
        library, version = name.split("/")
        package_files(files, nuget, library, version, managed_root=app.parent)
        for filename in runtime:
            files[filename] = app / filename


def bundled_runtime(files, app, nuget, rid):
    data = json.loads((app / "SlyForge.Portable.runtimeconfig.json").read_bytes())
    frameworks = data["runtimeOptions"]["includedFrameworks"]
    version = next(f["version"] for f in frameworks if f["name"] == "Microsoft.NETCore.App")
    pack = package_files(files, nuget, "Microsoft.NETCore.App.Runtime." + rid, version)
    for dependency in (pack / "runtimes" / rid).rglob("*"):
        if dependency.suffix.lower() not in (".dll", ".so"):
            continue
        output = app / dependency.name
        if output.is_file():
            checked(digest(dependency) == digest(output), output.name)
            files[dependency.name] = output
    checked("System.Private.CoreLib.dll" in files, "bundled runtime")


def authoring_files(sdk):
    """Files read directly by the Harbor template and offline editor documentation."""
    assets = sdk / "docs/SlyForge-Design-Kit/assets"
    models = ("stone-parapet", "wooden-crate", "wooden-barrel", "street-lantern", "hanging-banner", "vault-door")
    textures = ("dark-wood", "purple-fabric", "purple-roof", "stone-brick")
    files = {"Assets/Models/" + name + ".glb": assets / "models" / (name + ".glb") for name in models}
    for name in textures:
        for layer in ("albedo", "normal"):
            png = f"{name}-{layer}.png"
            files["Assets/Textures/" + png] = assets / "textures" / png
    guides = sdk.parents[1] / "downloads/slyforge-sdk/samples/sdk"
    for path in [*sorted(guides.glob("*.md")), guides / "API-CATALOG.json", guides / "Shader-preview.py"]:
        files["Samples/sdk/" + path.name] = path
    checked("Samples/sdk/Levels.md" in files and "Samples/sdk/Headers.md" in files, "incomplete SDK guides")
    for name, source in files.items():
        checked(source.is_file() and not source.is_symlink() and source.stat().st_size, "missing " + name)
        if source.suffix == ".glb":
            data = source.read_bytes()
            checked(data[:8] == b"glTF\x02\0\0\0" and int.from_bytes(data[8:12], "little") == len(data), name)
        if source.suffix == ".png":
            data = source.read_bytes()
            checked(data[:8] == b"\x89PNG\r\n\x1a\n" and data[16:24] == (512).to_bytes(4, "big") * 2, name)
    return files


def verify_authoring_files(studio, sdk):
    for target, path in authoring_files(sdk).items():
        checked(digest(studio / target) == digest(path), "installed authoring asset " + target)


def stage(app, sdk, nuget, validator, rid, desktop):
    windows = rid == "win-x64"
    product = "SlySdk" if desktop else "SlyForge.Portable"
    files = {product + ext: app / (product + ext)
             for ext in (".exe" if windows else "", ".dll", ".deps.json", ".runtimeconfig.json")}
    if desktop:
        files.update(authoring_files(sdk))
        managed_dependencies(files, app, nuget)
        files["SlyForge.Project.ico"] = app / "SlyForge.Project.ico"
        files["licenses/Survey-Jetpack.md"] = sdk / "samples/gadgets/README.md"
        for help_file in (sdk / "src/help").glob("*.md"):
            key = "Assets/Help/" + help_file.name
            files[key] = app / key
    else:
        bundled_runtime(files, app, nuget, rid)
        files["README.md"] = sdk / "portable/README.md"
    if windows:
        for binary, expected in BINARIES.items():
            key = "Toolchain/wasm32/bin/" + binary
            checked(digest(app / key) == expected, key)
            files[key] = app / key
        for notice in ("LLVM", "libxml2"):
            files[f"licenses/{notice}.txt"] = app.parent / (notice + ".txt")
    key = "GuestSDK/" + validator.name
    checked(digest(app / key) == digest(validator), key)
    files[key] = app / key
    for folder in ("include", "starter", "samples"):
        for source in (sdk / "guest" / folder).rglob("*"):
            if not source.is_file():
                continue
            name = source.relative_to(sdk / "guest").as_posix()
            if source.suffix not in {".c", ".h", ".hpp", ".cpp", ".rs", ".md"} and name not in {
                "samples/npc-arena/export.py", "samples/npc-arena/manifest.json"
            }:
                raise ValueError(f"Unexpected guest kit file {name}")
            key = "GuestSDK/" + name
            checked(digest(app / key) == digest(source), key)
            files[key] = app / key
    return files


def archive(work, title, files, note):
    checked(len({key.casefold() for key in files}) == len(files), "distinct filenames")
    target = work / "dist" / (title + ".zip")
    instructions = ("Use the Windows x64 .NET 9 Desktop Runtime and open SlySdk.exe.\n"
                    "This authoring build omits the native world editor, game runtime and disc data.\n"
                    if title.startswith("SlyForge-Studio") else
                    "Portable includes the .NET runtime. See README.md for compiler requirements.\n")
    with zipfile.ZipFile(target, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=5) as z:
        z.writestr(title + "/BUILD.txt", instructions + "Source commit " + os.environ["GITHUB_SHA"] + "\n")
        for key, path in sorted(files.items()):
            checked(path.is_file() and not path.is_symlink() and not path.is_junction(), key)
            checked(not PurePosixPath(key).is_absolute() and ".." not in PurePosixPath(key).parts and
                    "\\" not in key and ":" not in key, key)
            z.write(path, title + "/" + key)
    with zipfile.ZipFile(target) as z:
        checked(len(z.infolist()) == len(files) + 1, title)
        for key, path in files.items():
            with z.open(title + "/" + key) as member:
                checked(file_digest(member, "sha256").hexdigest().upper() == digest(path), key)
    note(f"Built {target.name} from {os.environ['GITHUB_SHA']}. SHA-256 {digest(target)}")


def restore(work, title):
    root = work / "extracted"
    path = root / title
    checked(not path.exists(), title)
    with zipfile.ZipFile(work / "dist" / (title + ".zip")) as z:
        for item in z.infolist():
            checked(item.filename.startswith(title + "/") and
                    (root / item.filename).resolve().is_relative_to(path.resolve()), item.filename)
            output = Path(z.extract(item, root))
            if os.name == "posix" and item.external_attr >> 16 & stat.S_IXUSR:
                output.chmod(0o755)
    return path
