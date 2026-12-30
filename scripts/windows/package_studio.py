"""Package an audited, self-contained Studio publish tree using the shared Windows wizard."""
import argparse
import hashlib
import json
from pathlib import Path, PureWindowsPath
import re
import stat
import subprocess
import sys
import zipfile

if __package__:
    from .package_setup import nsis_string, wizard_defines
else:
    from package_setup import nsis_string, wizard_defines


ROOT = Path(__file__).resolve().parents[2]
TOOLS = (
    "Toolchain/llvm-mingw/bin/clangd.exe",
    "Toolchain/llvm-mingw/bin/x86_64-w64-mingw32-clang++.exe",
    "Toolchain/cmake/bin/cmake.exe",
    "Toolchain/ninja/ninja.exe",
    "Toolchain/wasm32/bin/clang.exe",
    "Toolchain/wasm32/bin/wasm-ld.exe",
    "Toolchain/wasm32/bin/libxml2.dll",
    "Toolchain/libxml2-Copyright.txt",
    "Toolchain/THIRD-PARTY-NOTICES.txt",
)


def verify_name(name):
    parts = name.split("/")
    if (not name.isascii() or re.search(r'[\x00-\x1f"$\x60<>:*?|\\]', name)
            or any(not part or part.endswith((".", " ")) for part in parts)
            or name.lower().endswith((".pfx", ".p12", ".pem", ".key"))
            or name.lower() in ("uninstall.exe", ".slyforge-studio.ini")):
        raise ValueError(f"Invalid Studio entry {name!r}")


def digest(stream):
    result = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        result.update(block)
    return result.hexdigest()


def verify_payload(stage, archive, files):
    if len({name.lower() for name in files}) != len(files):
        raise ValueError("Duplicate Windows path")
    for name in files:
        verify_name(name)
    for name in (*TOOLS, "SlySdk.exe", "SlySdk.dll", "SlyForge.Project.ico", "SlyForge.Cli.exe",
                 "WorldEditor/Sly3-Release.exe", "GuestRuntime/Sly3-Release.exe"):
        if name not in files:
            raise ValueError(f"Missing {name}")
    total = compiler_size = 0
    expected = {name for name in files if name.startswith("Toolchain/")}
    with zipfile.ZipFile(archive) as z:
        for entry in z.infolist():
            name = entry.filename
            verify_name(name.rstrip("/") if entry.is_dir() else name)
            if not name.startswith("Toolchain/") or stat.S_ISLNK(entry.external_attr >> 16):
                raise ValueError(f"Unexpected compiler entry {name}")
            if entry.is_dir():
                continue
            with z.open(entry) as stream:
                if name not in expected or digest(stream) != files[name].lower():
                    raise ValueError(f"Unknown, duplicate or changed compiler file {name}")
            expected.remove(name)
            compiler_size += entry.file_size
    if expected:
        raise ValueError(f"Compiler archive is incomplete ({len(expected)} missing)")
    for name, checksum in files.items():
        if name.startswith("Toolchain/"):
            continue
        path = stage / name
        if not path.is_file() or path.resolve() != path:
            raise ValueError(f"Missing or redirected file {name}")
        with path.open("rb") as stream:
            if digest(stream) != checksum.lower():
                raise ValueError(f"Modified file {name}")
        total += path.stat().st_size
    return total + compiler_size, compiler_size


def write_lists(stage, names, generated):
    directories, remove, include, owned = set(), [], [], ["Uninstall.exe"]
    current = None
    for name in sorted(names):
        verify_name(name)
        path = PureWindowsPath(name)
        parent = "" if str(path.parent) == "." else str(path.parent)
        directories.update(str(d) for d in path.parents if str(d) != ".")
        owned.append(str(path))
        if name.startswith("Samples/"):
            key = hashlib.sha256(name.encode()).hexdigest()[:20]
            args = f'"{parent}" "{path.name}" "{key}"'
            include.append("!insertmacro Sample " + args)
            remove.append("!insertmacro RemoveSample " + args)
            current = None
            continue
        remove.append(f'Delete "$INSTDIR\\{path}"')
        if name.startswith("Toolchain/"):
            continue
        if current != parent:
            include.append('SetOutPath "$INSTDIR' + ("\\" + parent if parent else "") + '"')
            current = parent
        include.append('File "' + nsis_string(stage / name) + '"')
    dirs = sorted(directories, key=lambda d: (len(d), d))
    remove.extend(f'RMDir "$INSTDIR\\{d}"' for d in reversed(dirs))
    checks = [f'IfFileExists "$INSTDIR\\{PureWindowsPath(name)}" 0 unpack_error' for name in TOOLS]
    for name, lines in (("owned.txt", dirs + owned), ("remove.nsh", remove),
                        ("payload.nsh", include), ("toolchecks.nsh", checks)):
        (generated / name).write_bytes(("\r\n".join(lines) + "\r\n").encode("utf-8"))
    return 248 - max(map(len, names))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", required=True, type=Path)
    parser.add_argument("--inventory", required=True, type=Path, help="JSON object of relative paths and SHA-256 values")
    parser.add_argument("--toolchain-zip", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--version", required=True)
    parser.add_argument("--makensis", default="makensis")
    args = parser.parse_args()
    version = args.version
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        parser.error("Use a three-part Studio version")
    stage = args.stage.resolve()
    out = args.output.resolve()
    if out == stage or stage in out.parents:
        parser.error("Keep build output outside the publish tree")
    archive = args.toolchain_zip.resolve()
    files = json.loads(args.inventory.read_text(encoding="utf-8-sig"))
    total, tools = verify_payload(stage, archive, files)
    build = out / "studio-installer"
    build.mkdir(parents=True, exist_ok=True)
    layout = wizard_defines(ROOT, build)
    if not layout:
        parser.error("Windows resource tools are required for Studio setup")
    max_root = write_lists(stage, files, build)
    if max_root < 4:
        parser.error("Studio payload paths are too long")
    target = out / f"SlyForge-Studio-{version}-Setup.exe"
    if target.exists():
        parser.error("Use an empty output folder to preserve existing signed installers")
    flags = dict(VERSION=version, FILE_VERSION=version + ".0", PRODUCT_NAME="SlyForge Studio v" + version,
                 OUTFILE=target, PUBLISH=stage, REMOVE_LIST=build / "remove.nsh", PAYLOAD_LIST=build / "payload.nsh",
                 OWNED=build / "owned.txt", TOOL_CHECKS=build / "toolchecks.nsh", TOOLCHAIN_ZIP=archive,
                 MAXROOT=max_root, SIZE_KB=(total + 1023) // 1024, TOOLCHAIN_KB=(tools + 1023) // 1024)
    prefix = "/" if sys.platform == "win32" else "-"
    definitions = {key: nsis_string(value) for key, value in flags.items()}
    definitions.update(layout)
    subprocess.run([args.makensis, prefix + "V2", prefix + "INPUTCHARSET", "UTF8",
                    *[prefix + "D" + key + "=" + value for key, value in definitions.items()],
                    str(Path(__file__).with_name("studio.nsi").resolve())], check=True)
    print(target)


if __name__ == "__main__":
    main()