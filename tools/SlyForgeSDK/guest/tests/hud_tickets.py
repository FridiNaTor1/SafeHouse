#!/usr/bin/env python3
"""Build a real HUD WASM guest and exercise its document tickets and leases.

python -B hud_tickets.py CLI SCRATCH
Use a matching SDK CLI, an existing scratch directory and Node.js.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile


PROBE = r"""
#include <sly/document.h>
namespace ui = slyforge::ui;
namespace lang = sly::language;
static constexpr lang::Translation messages[] = {{"nl","fuel","Brandstof {0}%"}, {"en","fuel","Fuel {0}%"}};
static constexpr lang::Catalog words(messages);
static constexpr ui::Widget panel[] = {
    {1,{ui::Label,  20,20,180,16,0,0xffffffff,"..."}},
    {2,{ui::Bar,    20,40,180,10,5,0xffffffff,{}}},
    {3,{ui::Counter,20,60,180,16,1,0xffffffff,{}}},
    {4,{ui::Label,  20,80,180,16,0,0xffffffff,"Change"},0xffc442ff}
};
static ui::View view;
static ui::Ticket label, gauge, counter, old;
static ui::Lease selection, copy;
static int result;
#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)
static int run(unsigned step) {
    int status = 42;
    switch (step) {
    case 0:
        CHECK(ui::getResult(label,status)==SLY_E_STALE_HANDLE && status==42);
        CHECK(ui::setText(view,1,words,"fuel",label)==SLY_E_STALE_HANDLE);
        CHECK(ui::setValue(view,2,70,gauge)==SLY_E_STALE_HANDLE);
        CHECK(ui::focus(view,4,selection)==SLY_E_STALE_HANDLE);
        CHECK(ui::renew(selection)==SLY_E_STALE_HANDLE);
        CHECK(ui::release(selection)==SLY_E_STALE_HANDLE);
        CHECK(ui::show(panel,view)==SLY_OK);
        break;
    case 1:
        CHECK(ui::setText(view,1,words,"fuel",label,{{"80"}})==SLY_OK);
        CHECK(ui::setValue(view,2,80,gauge)==SLY_OK);
        CHECK(ui::setValue(view,3,999999999,counter)==SLY_OK);
        CHECK(ui::getResult(label,status)==SLY_E_NOT_READY && status==42);
        CHECK(ui::setValue(view,2,-1,gauge)==SLY_E_INVALID_ARGUMENT);
        CHECK(ui::setValue(view,2,101,gauge)==SLY_E_INVALID_ARGUMENT);
        CHECK(ui::setValue(view,3,1000000000,counter)==SLY_E_INVALID_ARGUMENT);
        CHECK(ui::setValue(view,1,1,gauge)==SLY_E_INVALID_ARGUMENT);
        CHECK(ui::setText(view,3,words,"fuel",label)==SLY_E_INVALID_ARGUMENT);
        CHECK(ui::setText(view,1,words,"missing",label)==SLY_E_INVALID_ARGUMENT);
        CHECK(ui::focus(view,1,selection)==SLY_E_INVALID_ARGUMENT);
        CHECK(ui::focus(view,4,selection)==SLY_E_NOT_READY);
        CHECK(ui::getResult(gauge,status)==SLY_E_NOT_READY && status==42);
        break;
    case 2:
        CHECK(ui::setText(view,1,words,"fuel",label,{{"40"}})==SLY_E_DENIED);
        CHECK(ui::present(view)==SLY_OK);
        CHECK(ui::getResult(label,status)==SLY_OK && status==SLY_OK);
        CHECK(ui::getResult(gauge,status)==SLY_OK && status==SLY_OK);
        CHECK(ui::getResult(counter,status)==SLY_OK && status==SLY_OK);
        break;
    case 3:
        old = gauge;
        CHECK(ui::setValue(view,2,20,gauge)==SLY_OK);
        CHECK(ui::getResult(old,status)==SLY_E_STALE_HANDLE && status==42);
        CHECK(ui::getResult(label,status)==SLY_OK && status==SLY_OK);
        CHECK(ui::present(view)==SLY_E_LIMIT);
        CHECK(ui::getResult(gauge,status)==SLY_OK && status==SLY_E_LIMIT);
        break;
    case 4:
        CHECK(ui::present(view)==SLY_OK);
        CHECK(ui::getResult(gauge,status)==SLY_OK && status==SLY_E_LIMIT);
        CHECK(ui::setValue(view,2,10)==SLY_OK);
        CHECK(ui::getResult(gauge,status)==SLY_E_STALE_HANDLE);
        CHECK(ui::setText(view,1,words,"fuel",{{"10"}})==SLY_OK);
        CHECK(ui::getResult(label,status)==SLY_E_STALE_HANDLE);
        break;
    case 5:
        CHECK(ui::setValue(view,2,15,gauge)==SLY_OK);
        CHECK(ui::focus(view,4,selection)==SLY_E_DENIED);
        CHECK(ui::getResult(gauge,status)==SLY_OK && status==SLY_E_DENIED);
        CHECK(ui::renew(selection)==SLY_E_STALE_HANDLE);
        break;
    case 6:
        CHECK(ui::setValue(view,2,30,gauge)==SLY_OK);
        CHECK(ui::focus(view,4,selection)==SLY_OK);
        CHECK(ui::getResult(gauge,status)==SLY_OK && status==SLY_OK);
        CHECK(selection.sample.pressed==ui::Toggle);
        copy = selection;
        break;
    case 7:
        CHECK(ui::renew(selection)==SLY_E_LIMIT);
        CHECK(selection.sample.pressed==ui::Toggle);
        break;
    case 8:
        CHECK(ui::renew(selection)==SLY_OK && selection.sample.pressed==ui::Confirm);
        CHECK(ui::renew(copy)==SLY_E_STALE_HANDLE && ui::release(copy)==SLY_E_STALE_HANDLE);
        break;
    case 9:
        CHECK(ui::release(selection)==SLY_OK);
        CHECK(ui::renew(selection)==SLY_E_STALE_HANDLE);
        break;
    case 10: case 12: case 14: case 16:
        CHECK(ui::focus(view,4,selection)==SLY_OK);
        break;
    case 11: case 13:
        CHECK(ui::renew(selection)==SLY_E_NOT_READY);
        CHECK(selection.sample.pressed==ui::Toggle);
        CHECK(ui::release(selection)==SLY_E_STALE_HANDLE);
        CHECK(ui::present(view)==SLY_OK);
        break;
    case 15:
        CHECK(ui::show(panel,view)==SLY_OK);
        CHECK(ui::getResult(gauge,status)==SLY_E_STALE_HANDLE && status==42);
        CHECK(ui::renew(selection)==SLY_E_STALE_HANDLE);
        break;
    case 17:
        CHECK(ui::setValue(view,3,30,counter)==SLY_OK && ui::hide(view)==SLY_OK);
        CHECK(ui::getResult(counter,status)==SLY_E_STALE_HANDLE && status==42);
        CHECK(ui::release(selection)==SLY_E_STALE_HANDLE);
        break;
    default: return -1;
    }
    return 0;
}
extern "C" int sly_mod_init() { return result; }
extern "C" void sly_mod_update(float step) { result = run(unsigned(step)); }
extern "C" void sly_mod_shutdown() { ui::forget(); }
"""


CHECK = r"""
const assert = require("node:assert/strict");
const mod = new WebAssembly.Module(require("node:fs").readFileSync(process.argv[1]));
let calls, pad, error, canvas;
const vm = new WebAssembly.Instance(mod, {sly:{
    sly_mod_command(op, src, n, p, size) {
        calls += "T";
        assert.deepEqual([op,src,n,size],[22,0,0,32]);
        if (error.locale) return error.locale;
        const buffer = Buffer.from(vm.exports.memory.buffer,p,size);
        buffer.fill(0); buffer.write("nl-BE"); return 0;
    },
    sly_ui_input(p,n) {
        calls += "I";
        assert.equal(n,16);
        if (error.input) return error.input;
        new Uint32Array(vm.exports.memory.buffer,p,4).set([pad===null?0:1,pad||0,pad||0,0]);
        return 0;
    },
    sly_ui_submit(p,n) {
        calls += "S";
        assert.equal(n,2440);
        if (error.submit) return error.submit;
        const bytes = Buffer.from(vm.exports.memory.buffer,p,n);
        const item = index => 8+index*76;
        const text = index => bytes.toString("ascii",item(index)+28,item(index)+76).split("\0")[0];
        canvas = {count:bytes.readUInt32LE(0),modal:bytes.readUInt32LE(4),text:text(0),
                  value:bytes.readInt32LE(item(1)+20),counter:text(2),color:bytes.readUInt32LE(item(3)+24)};
        if (canvas.count) assert.equal(canvas.color,canvas.modal?0xffc442ff:0xffffffff);
        return 0;
    }
}});
function run(step,trace,buttons=null,fault={}) {
    calls=""; pad=buttons; error=fault;
    vm.exports.sly_mod_update(step);
    const line=vm.exports.sly_mod_init();
    assert.equal(line,0,"step "+step+" failed at C++ line "+line);
    assert.equal(calls,trace,"imports at step "+step);
}
run(0,"S");
run(1,"TTI");
assert.equal(canvas.value,5);
run(2,"TS",null,{locale:-2});
assert.deepEqual([canvas.text,canvas.value,canvas.counter],["Brandstof 80%",80,"999999999"]);
run(3,"S",null,{submit:-6}); assert.equal(canvas.value,80);
run(4,"ST"); assert.equal(canvas.value,20);
run(5,"IS",256,{submit:-2}); assert.equal(canvas.modal,0);
run(6,"IS",256); assert.equal(canvas.modal,1); assert.equal(canvas.value,30);
run(7,"I",0,{input:-6});
run(8,"IS",16);
run(9,"S"); assert.equal(canvas.modal,0);
run(10,"IS",256);
run(11,"IS",32); assert.equal(canvas.modal,0);
run(12,"IS",256);
run(13,"IS",null); assert.equal(canvas.modal,0);
run(14,"IS",256);
run(15,"S"); assert.equal(canvas.value,5);
run(16,"IS",256);
run(17,"S"); assert.equal(canvas.count,0);
vm.exports.sly_mod_shutdown();
"""


def test(cli, scratch):
    source = Path(__file__).resolve().parents[1] / "include/sly/document.h"
    assert (cli.parent / "GuestSDK/include/sly/document.h").read_bytes() == source.read_bytes()
    root = Path(tempfile.mkdtemp(prefix="hud-tickets-", dir=scratch))
    print(root, flush=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY", "SAFEHOUSE"))}
    env.update(dict.fromkeys(("USERPROFILE", "APPDATA", "LOCALAPPDATA", "HOME", "TMP", "TEMP"), str(root)))

    def run(*cmd):
        subprocess.run(cmd, check=True, cwd=root, env=env, timeout=120,
                       creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))

    project = root / "probe/hud-tickets.slyn"
    run(cli, "new", project, "--region", "Europe")
    (project.parent / "src/main.cpp").write_text(PROBE, encoding="utf-8")
    manifest = project.parent / "manifest.json"
    model = json.loads(manifest.read_bytes())
    model["permissions"] = ["runtime.basic", "hud.write", "ui.draw", "ui.input", "localization.read"]
    manifest.write_text(json.dumps(model), encoding="utf-8")
    run(cli, "build", project)
    run("node", "-e", CHECK, project.parent / "build/main.wasm")
    print("PASS HUD tickets and leases, 18 WASM steps including host rejection, stale operations and lost input")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("scratch", type=Path)
    args = parser.parse_args()
    test(args.cli.resolve(strict=True), args.scratch.resolve(strict=True))
