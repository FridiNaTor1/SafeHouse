#!/usr/bin/env python3
"""Compile C++17 HUD documents to WASM and exercise the real imports with a recording Node host.

python hud_documents.py TOOLCHAIN_BIN [--validator PATH_TO_SLY_VALIDATE]
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[4]
SDK = ROOT / "downloads/slyforge-sdk"
INCLUDE = ROOT / "tools/SlyForgeSDK/guest/include"
MIRROR = SDK / "samples/sdk/include"

PASSIVE = r"""
#include <sly/document.h>
namespace ui = slyforge::ui;
static constexpr ui::Widget gauge[] = {{1, {ui::Bar, 20, 20, 160, 10, 0, 0x55ccffff, {}}}};
static ui::View view;
extern "C" int sly_mod_init() { return SLY_OK; }
extern "C" void sly_mod_update(float) {
    if (ui::setValue(view, 1, 100) == SLY_E_STALE_HANDLE) ui::show(gauge, view);
    else ui::present(view);
}
extern "C" void sly_mod_shutdown() { ui::forget(); }
"""

PROBE = r"""
#include <sly/document.h>
#include <sly/document.h>
namespace ui = slyforge::ui;
namespace lang = sly::language;
static constexpr lang::Translation words[] = {
    {"en", "key", "Fuel {0}"}, {"nl", "key", "Brandstof {0}"},
    {"nl-BE", "key", "{1} {0} {1}"}, {"fr", "key", "Carburant {0}"},
    {"en", "markup", "A&B"}, {"en", "missing", "{3}"}, {"en", "broken", "{12}"},
    {"en", "long", "12345678901234567890123456789012345678901234{0}"},
    {"en", "clash", "First"}, {"EN", "clash", "Second"}
};
static constexpr ui::Widget layout[] = {
    {1, {ui::Label, 20, 20, 200, 16, 0, 0xffffffff, "Fuel"}},
    {2, {ui::Bar, 20, 40, 100, 8, 22, 0xff00ffff, {}}},
    {3, {ui::Counter, 20, 60, 120, 14, 123, 0xffffffff, {}}},
    {4, {ui::Label, 20, 90, 150, 16, 0, 0xffffffff, "Action"}, 0xcafe00ff}
};
static ui::View view, old;
static int result;
static int run(unsigned step) {
    const lang::Args args{{"80", "L"}};
    switch (step) {
    case 0: old = view; return ui::show(layout, view);
    case 1: return ui::setText(view, 1, words, "key", args);
    case 2: return ui::setValue(view, 2, 60);
    case 3: return ui::present(view);
    case 4: {
        ui::Input input{9,9,9,9};
        const int rc = ui::focus(view, 4, input);
        if (rc && (input.available != 9 || input.pressed != 9 || input.held != 9)) return -99;
        if (!rc && (input.available != 1 || input.reserved || !input.pressed)) return -98;
        return rc;
    }
    case 5: return ui::hide(view);
    case 6: return ui::setValue(old, 2, 50);
    case 7: return ui::setValue(view, 2, 101);
    case 8: return ui::setValue(view, 1, 0);
    case 9: return ui::setValue(view, 3, 0);
    case 10: return ui::setValue(view, 3, 1000000000);
    case 11: return ui::setText(view, 3, words, "key", args);
    case 12: return ui::setText(view, 99, words, "key", args);
    case 13: return ui::setText(view, 1, words, "markup");
    case 14: return ui::setText(view, 1, words, "missing");
    case 15: return ui::setText(view, 1, words, "broken");
    case 16: return ui::setText(view, 1, words, "clash");
    case 17: return ui::setText(view, 1, words, "unknown");
    case 18: return ui::setText(view, 1, words, "long", {{"abcd"}});
    case 19: return ui::setText(view, 1, words, "key", {{"&"}});
    case 20: return ui::setText(view, 1, lang::Catalog(words, "fr"), "key", args);
    case 21: { ui::Input input{}; return ui::focus(view, 1, input); }
    case 22: { const ui::Widget bad[] = {layout[0], layout[0]}; return ui::show(bad, view); }
    case 23: { ui::Widget bad[] = {layout[1]}; bad[0].item.x = 630; return ui::show(bad, view); }
    case 24: { ui::Widget bad[] = {layout[1]}; bad[0].focusColor = 255; return ui::show(bad, view); }
    case 25: { static constexpr ui::Widget bad[33]{}; return ui::show(bad, view); }
    case 26: { ui::Widget bad[] = {layout[0]}; bad[0].id = 0; return ui::show(bad, view); }
    case 27: return ui::setText(view, 1, words, "long", {{"abc"}});
    case 28: { lang::Text out{"unchanged"}; const int rc = lang::resolve(words, "missing", out);
               return out.bytes[0] == 'u' ? rc : -97; }
    case 29: return ui::setValue(view, 3, 999999999);
    default: return -90;
    }
}
// In the recording harness, init also reads the last result without a non-ABI export.
extern "C" int sly_mod_init() { return result; }
extern "C" void sly_mod_update(float step) { result = run(unsigned(step)); }
extern "C" void sly_mod_shutdown() { ui::forget(); }
"""

CHECK = r"""
const assert = require("node:assert/strict");
const load = name => new WebAssembly.Module(require("node:fs").readFileSync(name));
const probe = load(process.argv[1]), sample = load(process.argv[2]);
let vm, language="nl_BE", denied=0, inputError=0, submitError=0, pad=[0,0,0,0], calls=[], frame;
const memory = () => vm.exports.memory.buffer;
const host = {sly: {
    sly_mod_command(op, src, n, p, size) {
        calls.push("locale"); assert.deepEqual([op, src, n, size], [22, 0, 0, 32]);
        if (denied) return denied;
        const bytes = Buffer.from(memory(), p, 32);
        bytes.fill(0); bytes.write(language);
        return 0;
    },
    sly_ui_input(p, n) {
        calls.push("input"); assert.equal(n,16);
        if (inputError) return inputError;
        new Uint32Array(memory(), p, 4).set(pad); return 0;
    },
    sly_ui_submit(p, n) {
        calls.push("submit"); assert.equal(n,2440);
        if (submitError) return submitError;
        const raw=Buffer.from(memory(),p,n);
        const count=raw.readUInt32LE(0), modal=raw.readUInt32LE(4);
        assert.ok(count<=32 && modal<=1);
        if (modal) assert.ok(pad[0]===1 && !(pad[1]&32));
        frame={modal, items:[]};
        for(let i=0;i<count;i++) {
            const start=8+76*i;
            const text=raw.toString("ascii", start+28, start+76).split("\0")[0];
            frame.items.push({op:raw.readUInt32LE(start),value:raw.readInt32LE(start+20),
                              color:raw.readUInt32LE(start+24),text});
        }
        return 0;
    }
}};
vm=new WebAssembly.Instance(probe,host);
const run=(step,rc,...trace)=>{
    calls=[]; vm.exports.sly_mod_update(step);
    assert.equal(vm.exports.sly_mod_init(), rc, "result "+step);
    assert.deepEqual(calls, trace, "imports "+step);
};
for (const step of [1,2,3,4,5]) run(step,-4);
run(0,0,"submit");
assert.deepEqual(frame.items.map(i=>i.op),[3,2,3,3]);
assert.equal(frame.items[2].text,"123");
for (const step of [7,8,10,11,12,21,22,23,24,26]) run(step,-3);
run(25,-6); run(2,0); run(9,0);
assert.equal(frame.items[1].value,22);
for(const [locale,expected] of [["nl_BE","L 80 L"],["NL-NL","Brandstof 80"],["en","Fuel 80"],["de","Fuel 80"]]) {
    language=locale; run(1,0,"locale"); run(3,0,"submit");
    assert.equal(frame.items[0].text,expected);
    assert.equal(frame.items[1].value,60); assert.equal(frame.items[2].text,"0");
}
run(20,0,"locale"); run(3,0,"submit"); assert.equal(frame.items[0].text,"Carburant 80");
for (const step of [13,14,15,17,19,28]) run(step,-3,"locale");
run(16,-11,"locale"); run(18,-6,"locale");
for (denied of [-2,-5]) run(1,denied,"locale");
denied=0; language="x".repeat(32); run(1,-3,"locale"); language="en";
run(3,0,"submit"); assert.equal(frame.items[0].text,"Carburant 80");
run(27,0,"locale"); run(29,0); run(3,0,"submit");
assert.equal(frame.items[0].text.length,47); assert.equal(frame.items[2].text,"999999999");
run(4,-5,"input"); pad=[1,16,0,0]; run(4,-5,"input");
pad=[1,256,0,0]; inputError=-6; run(4,-6,"input"); inputError=0;
submitError=-2; run(4,-2,"input","submit"); submitError=0;
run(4,0,"input","submit"); assert.equal(frame.modal,1); assert.equal(frame.items[3].color,0xcafe00ff);
pad=[1,16,0,0]; run(4,0,"input","submit");
pad=[1,32,0,0]; run(4,-5,"input"); run(3,0,"submit");
assert.equal(frame.modal,0); assert.equal(frame.items[3].color,0xffffffff);
pad=[1,256,0,0]; run(4,0,"input","submit"); run(4,-5,"input");
run(4,0,"input","submit"); pad=[0,0,0,0]; run(4,-5,"input");
submitError=-6; run(0,-6,"submit"); run(5,-6,"submit"); submitError=0;
run(3,0,"submit"); assert.equal(frame.items[2].text,"999999999");
run(0,0,"submit"); run(6,-4);
run(5,0,"submit"); assert.deepEqual(frame,{modal:0,items:[]}); run(5,-4);
run(0,0,"submit"); vm.exports.sly_mod_shutdown(); run(3,-4);
vm=new WebAssembly.Instance(sample,host); language="nl"; assert.equal(vm.exports.sly_mod_init(),0);
const update=(available,pressed)=>{
    calls=[]; pad=[available,pressed,0,0]; vm.exports.sly_mod_update(1/60);
    assert.equal(calls.filter(c=>c==="submit").length,1);
    assert.ok(calls.filter(c=>c==="input").length<=1);
};
update(0,0); update(0,0); assert.equal(frame.items[1].text,"Brandstof 80%");
update(1,256); update(1,16); update(1,0);
assert.equal(frame.modal,1); assert.equal(frame.items[1].text,"Hitte 25%"); assert.equal(frame.items[2].value,25);
update(1,32); assert.equal(frame.modal,0);
vm.exports.sly_mod_event(2,0,0); update(0,0); assert.deepEqual(calls,["submit"]);
vm.exports.sly_mod_shutdown();
const passive=load(process.argv[3]);
assert.deepEqual(WebAssembly.Module.imports(passive).map(x=>x.name),["sly_ui_submit"]);
vm=new WebAssembly.Instance(passive,host); assert.equal(vm.exports.sly_mod_init(),0);
update(0,0); assert.equal(frame.items[0].value,0);
update(0,0); assert.equal(frame.items[0].value,100); assert.deepEqual(calls,["submit"]);
vm.exports.sly_mod_shutdown();
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bin", type=Path)
    parser.add_argument("--validator", type=Path)
    args = parser.parse_args()
    clang, linker = [shutil.which(tool, path=str(args.bin.resolve())) for tool in ("clang", "wasm-ld")]
    if not clang or not linker:
        parser.error("Expected clang and wasm-ld in TOOLCHAIN_BIN")
    assert (INCLUDE / "sly/document.h").read_bytes() == (MIRROR / "sly/document.h").read_bytes()
    sample = (SDK / "guide/Hud-documents.md").read_text(encoding="utf-8").split("```cpp\n", 1)[1].split("```", 1)[0]
    with tempfile.TemporaryDirectory(prefix="sly-hud-") as work:
        root = Path(work)
        flags = [clang, "--no-default-config", "--target=wasm32-unknown-unknown", "-mcpu=mvp",
                 "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-nostdlib", "-nostdinc", "-Oz"]
        memory = root / "memory.o"
        subprocess.run([*flags, "-std=c17", "-c", INCLUDE / "sly/detail/memory.c", "-o", memory], check=True, timeout=30)
        modules = []
        for name, include, code in (("probe", INCLUDE, PROBE), ("sample", MIRROR, sample), ("passive", INCLUDE, PASSIVE)):
            obj, wasm = root / (name + ".o"), root / (name + ".wasm")
            subprocess.run([*flags, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", include, "-x", "c++",
                            "-c", "-", "-o", obj], input=code.encode(), check=True, timeout=30)
            subprocess.run([linker, "--no-entry", "--export=sly_mod_init", "--export=sly_mod_update",
                            "--export=sly_mod_shutdown", "--export-memory", "--max-memory=16777216",
                            "--initial-memory=262144", "-z", "stack-size=131072", "--strip-all", obj,
                            "--start-lib", memory, "--end-lib", "-o", wasm], check=True, timeout=30)
            if args.validator:
                data = wasm.read_bytes()
                permissions = ["--ui-draw"] if name == "passive" else ["--ui-draw", "--ui-input"]
                subprocess.run([args.validator, *permissions], input=data, check=True, timeout=30)
                rejected = subprocess.run([args.validator, *permissions[:-1]], input=data, capture_output=True, timeout=30)
                missing = b"ui.draw" if name == "passive" else b"ui.input"
                assert rejected.returncode == 1 and missing in rejected.stderr, rejected
            modules.append(wasm)
        subprocess.run(["node", "-e", CHECK, *modules], check=True, timeout=30)
    print("PASS C++17 WASM HUD document, mirrored guide, passive imports, localization, focus, stale views and errors")


if __name__ == "__main__":
    main()
