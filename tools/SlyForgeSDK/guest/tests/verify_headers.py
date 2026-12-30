"""Check the SlyForge guest headers with the shipped compiler, linker and Node.

python verify_headers.py PATH_TO_TOOLCHAIN_BIN [--include PATH_TO_INCLUDE]
The wasm probe uses a recording host to check the wire contract independently
of gameplay. Run addon_independence.py separately against the real host.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bin", type=Path)
    parser.add_argument("--include", type=Path, default=Path(__file__).resolve().parents[1] / "include")
    args = parser.parse_args()
    headers = sorted(p.relative_to(args.include).as_posix() for p in (args.include / "sly").rglob("*.h"))
    if not headers or "sly/frames.h" not in headers:
        parser.error("Expected an include directory containing sly/frames.h")
    clang = shutil.which("clang", path=str(args.bin.resolve()))
    linker = shutil.which("wasm-ld", path=str(args.bin.resolve()))
    if not clang or not linker:
        parser.error("The bin directory must contain clang and wasm-ld")

    def build(source, *, obj=None, cpp=True):
        cmd = [clang, "--target=wasm32-unknown-unknown", "-ffreestanding", "-Wall", "-Wextra", "-Werror",
               "-I", str(args.include.resolve()), "-x", "c++" if cpp else "c", "-std=c++20" if cpp else "-std=c17"]
        cmd += ["-fsyntax-only"] if obj is None else ["-O2", "-c", "-o", str(obj)]
        subprocess.run(cmd + ["-"], input=source, text=True, check=True, timeout=30)

    for name in headers:
        build(f"#include <{name}>\n" * 2)
    build("".join(f"#include <{name}>\n" for name in headers))
    build('#include <sly/sdk.h>\n_Static_assert(SLY_E_BUSY == -9 && SLY_E_INTERNAL == -8, "status");', cpp=False)
    print(f"PASS {len(headers)} headers alone, repeated, combined, plus sdk.h in C17")

    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        obj = folder / "test.o"
        module = folder / "test.wasm"
        # Construct replies without relying on uninitialized data or a system C++ library.
        build(PROBE, obj=obj)
        subprocess.run([linker, obj, "--no-entry", "--export=probe", "-o", module], check=True, timeout=30)
        subprocess.run(["node", "-e", CHECK, module], check=True, timeout=30)
    print("PASS typed ObjectFrame, ObjectResult, DeckResult, header forwarding and local rejections")


PROBE = r"""
#include <sly/frames.h>
using namespace slyforge::behavior;
extern "C" int probe(unsigned test) {
    ObjectFrame request{};
    int rc = readFrame(request);
    if (rc != SLY_OK) return rc;
    if (test == 0) {
        ObjectResult reply{};
        reply.header = request.header;
        return submitFrame(reply);
    }
    DeckResult reply{};
    reply.motion.header = request.header;
    reply.action = LeaveHelm;
    return submitFrame(reply);
}
"""

CHECK = r"""
const assert = require("node:assert/strict");
const mod = new WebAssembly.Module(require("fs").readFileSync(process.argv[1]));
let kind, phase, busy, trace;
const vm = new WebAssembly.Instance(mod, {sly: {
    sly_mod_read_frame(p, n) {
        assert.equal(n, 60);
        trace.push("read");
        new Uint32Array(vm.exports.memory.buffer, p, 2).set([kind, phase]);
        return busy ? -9 : 0;
    },
    sly_mod_submit_frame(p, n) {
        const words = new Uint32Array(vm.exports.memory.buffer, p, n / 4);
        assert.equal(words[0], kind);
        assert.equal(words[1], phase);
        if (n === 44) assert.equal(words[8], 1);
        trace.push(n);
        return -2; // The wrapper must preserve the host return code.
    }
}});
for (const deck of [0, 1]) {
    for ([kind, phase, busy] of [[2, 23, false], [1, 23, false], [2, 10, false], [2, 23, true]]) {
        trace = [];
        const valid = kind === 2 && phase === 23 && !busy;
        assert.equal(vm.exports.probe(deck), busy ? -9 : valid ? -2 : -3);
        assert.deepEqual(trace, valid ? ["read", deck ? 44 : 32] : ["read"]);
    }
}
"""


if __name__ == "__main__":
    main()
