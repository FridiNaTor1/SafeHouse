"""Pin the optional Vulkan GLSL compiler beside Sly3-Release.exe on Windows x64.

Use 'stage <bin>' on a packaging runner (including Linux cross-packaging),
then 'check <bin>' on Windows x64. No shader SDK, driver or game data needed.
"""
import argparse
import ctypes as c
import hashlib
import http.client
import os
from pathlib import Path
import sys
import time
import urllib.request

DLL = "shaderc_shared.dll"
SILK = "dotnet/Silk.NET/94605142f7b7bd6e69c9201e8e721d245c69eb7e/"
RAW = "https://raw.githubusercontent.com/"
# The win-x64 member of Silk.NET.Shaderc.Native 2.23.0 is byte-identical.
# Native build and notices: Silk.NET f9535d29 build/nuke/Native/Shaderc.cs,
# build/submodules/shaderc at ff84893d and its DEPS, not the C# bindings.
FILES = {
    DLL: (SILK + "src/Native/Silk.NET.Shaderc.Native/runtimes/win-x64/native/" + DLL,
          "8e13592eac48b94755e4aa4c41552b210b41ca906d0bfe35b0a6d47a97d0b7c6"),
    "Silk.NET.txt": (SILK + "LICENSE.md",
                     "725919ae6dd430f6302bd4e84958ae5b99f4f231b164382f6197df1413d4a9c1"),
    "shaderc.txt": ("google/shaderc/ff84893dd52d28f0b1737d2635733d952013bd9c/LICENSE",
                    "c71d239df91726fc519c6eb72d318ec65820627232b2f796219e87dcf35d0ab4"),
    "glslang.txt": ("KhronosGroup/glslang/467ce01c71e38cf01814c48987a5c0dadd914df4/LICENSE.txt",
                    "adb783e734e906d1f46db5df29991dbde84bdb0ceab502ac2febb44fe3c2b5f4"),
    "SPIRV-Tools.txt": ("KhronosGroup/SPIRV-Tools/01c8438ee4ac52c248119b7e03e0b021f853b51a/LICENSE",
                        "cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30"),
    "SPIRV-Headers.txt": ("KhronosGroup/SPIRV-Headers/2a9b6f951c7d6b04b6c21fe1bf3f475b68b84801/LICENSE",
                          "ff04ae7e6a468587fe59434fee2e67c0e2a749b592c794b764ff80f30b94a084"),
    "libcxx.txt": ("llvm/llvm-project/llvmorg-18.1.8/libcxx/LICENSE.TXT",
                   "539dd7aed86e8a4f12cbdd0e6c50c189c7d74847e4fecc64ce2c6ee3a01da38b"),
}
NOTICES = Path("licenses/shaderc")
SOURCES = ("Unmodified win-x64 native compiler, Silk.NET.Shaderc.Native 2.23.0 (Apache-2.0).\n"
           + "".join(f"{digest}  {name}  {RAW}{url}\n" for name, (url, digest) in FILES.items())).encode()


def amd64(file):
    with file.open("rb") as stream:
        stream.seek(0x3c)
        stream.seek(int.from_bytes(stream.read(4), "little"))
        if stream.read(6) != b"PE\0\0\x64\x86":
            raise ValueError(f"Expected Windows x64: {file}")


def verify(folder):
    amd64(folder / "Sly3-Release.exe")
    amd64(folder / DLL)
    for name, (_, digest) in FILES.items():
        path = (folder if name == DLL else folder / NOTICES) / name
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unverified shaderc file: {path}")
    if (folder / NOTICES / "SOURCES.txt").read_bytes() != SOURCES:
        raise ValueError("Unexpected shaderc attribution")


def pinned(url, digest):
    # The raw CDN can return 503 even for pinned objects. Fetch the same
    # object through the Contents API, without passing a repository token.
    owner, repo, revision, path = url.split("/", 3)
    alternate = urllib.request.Request(
        f"https://api.github.com/repos/{owner}/{repo}/contents/{path}?ref={revision}",
        headers={"Accept": "application/vnd.github.raw+json",
                 "User-Agent": "SafeHouse-shaderc-stage"},
    )
    sources = (RAW + url, alternate, RAW + url, alternate)
    for attempt, source in enumerate(sources):
        try:
            with urllib.request.urlopen(source, timeout=40) as response:
                data = response.read(8 * 1024**2 + 1)
                if len(data) > 8 * 1024**2:
                    raise ValueError(f"Oversized shaderc input: {url}")
                size = response.headers.get("Content-Length")
                if size is not None and len(data) != int(size):
                    raise OSError("Truncated shaderc input")
        except (OSError, http.client.HTTPException) as exc:
            if attempt + 1 == len(sources):
                raise
            print(f"Retrying {url} after {exc}", flush=True)
            time.sleep(2 ** attempt)
            continue
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"SHA-256 mismatch fetching {url}")
        return data


def stage(folder):
    amd64(folder / "Sly3-Release.exe")
    data = {name: pinned(*pin) for name, pin in FILES.items()}
    (folder / NOTICES).mkdir(parents=True)
    data["SOURCES.txt"] = SOURCES
    for name, content in data.items():
        with ((folder if name == DLL else folder / NOTICES) / name).open("xb") as file:
            file.write(content)


def smoke(folder):
    # Reproduce shader_compile.h's C ABI and LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | SYSTEM32.
    if sys.platform != "win32" or c.sizeof(c.c_void_p) != 8:
        raise RuntimeError("The shaderc smoke check requires Windows x64")
    lib = c.CDLL(str(folder / DLL), winmode=0x900)

    def bind(name, result, *args):
        fn = getattr(lib, "shaderc_" + name)
        fn.restype, fn.argtypes = result, args
        return fn

    ptr, text, size, num = c.c_void_p, c.c_char_p, c.c_size_t, c.c_int
    init = bind("compiler_initialize", ptr)
    release = bind("compiler_release", None, ptr)
    build = bind("compile_into_spv", ptr, ptr, text, size, num, text, text, ptr)
    status = bind("result_get_compilation_status", num, ptr)
    message = bind("result_get_error_message", text, ptr)
    length = bind("result_get_length", size, ptr)
    binary = bind("result_get_bytes", ptr, ptr)
    free = bind("result_release", None, ptr)
    for kind, body, valid in (
            (0, b"void main(){gl_Position=vec4(0,0,0,1);}", True),
            (1, b"layout(location=0) out vec4 col; void main(){col=vec4(1);}", True),
            (1, b"void main(){col = ;}", False)):
        code = b"#version 450\n" + body + b"\n"
        compiler = init()
        if not compiler:
            raise RuntimeError("No shaderc compiler")
        try:
            result = build(compiler, code, len(code), kind, b"post.frag" if kind else b"screen.vert", b"main", None)
        finally:
            release(compiler)
        if not result:
            raise RuntimeError("No shaderc result")
        try:
            if valid:
                if status(result):
                    raise RuntimeError(message(result))
                n, p = length(result), binary(result)
                if not p or not 20 <= n <= 1048576 or n % 4 or c.string_at(p, 4) != b"\x03\x02#\x07":
                    raise RuntimeError("Invalid SPIR-V")
            elif not status(result) or not message(result):
                raise RuntimeError("Missing diagnostics for malformed GLSL")
        finally:
            free(result)
    print("shaderc: vertex and fragment SPIR-V plus rejected invalid GLSL", folder)


if __name__ == "__main__":
    if os.environ.get("GITHUB_ACTIONS") != "true":
        raise SystemExit("Use this packaging step on GitHub Actions only")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("stage", "check"))
    parser.add_argument("bin", type=Path)
    args = parser.parse_args()
    target = args.bin.resolve(strict=True)
    if args.action == "stage":
        stage(target)
    verify(target)
    if args.action == "check":
        smoke(target)
    print(DLL, FILES[DLL][1])
