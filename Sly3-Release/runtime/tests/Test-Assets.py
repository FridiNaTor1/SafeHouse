"""Use the published CLI and actual game with private, disposable format 3 installs."""
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

game, cli, data, samples, scratch = (Path(arg).resolve(strict=True) for arg in sys.argv[1:])
root = Path(tempfile.mkdtemp(prefix="assets-", dir=scratch))
edition = {"Europe": "PAL", "USA": "USA"}[json.loads((data / "extraction_manifest.json").read_bytes())["region"]]
print(root, flush=True)


def run(*args, reject=False):
    p = subprocess.run(args, cwd=home, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       timeout=180, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    log = p.stdout.decode("utf-8", errors="replace")
    if args[0] == game:
        (home / "game.log").write_text(log, encoding="utf-8")
    if bool(p.returncode) != reject:
        raise AssertionError((home, args, log[-1600:]))
    return log


def png(width, height):
    def chunk(tag, payload):
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload))
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    lines = (b"\0" + b"\x7f\x80\xff\xff" * width) * height
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
            chunk(b"IDAT", zlib.compress(lines)) + chunk(b"IEND", b""))


probe = r'''
#include <sly/assets.h>
namespace check_assets {
namespace a = sly::assets;
using sly::command::Ticket;
static a::Handle model, badge, spare;
static Ticket ticket;
static int step;
#define ASSET_LINE_(x) #x
#define ASSET_LINE(x) ASSET_LINE_(x)
#define VERIFY(x) do { if (!(x)) { sly::log(SLY_LOG_WARNING,"Asset assertion " ASSET_LINE(__LINE__)); __builtin_trap(); } } while (0)
static void result(int expected) {
    int status = 987;
    VERIFY(sly::command::getResult(ticket, status) == SLY_OK && status == expected);
}
static void tick() {
    a::Info info{};
    a::Handle h = 73;
    Ticket another = 19;
    switch (++step) {
    case 2:
        if (ACCESS_MODE == 0) {
            VERIFY(a::resolve(MODEL_ID, a::Model, h) == SLY_E_DENIED && h == 73);
            VERIFY(a::getInfo(h, info) == SLY_E_DENIED);
            VERIFY(a::request(h, another) == SLY_E_DENIED && another == 19);
            VERIFY(a::release(h) == SLY_E_DENIED);
            break;
        }
        VERIFY(a::resolve("../cover", a::Image, h) == SLY_E_INVALID_ARGUMENT && h == 73);
        VERIFY(a::resolve("cover", a::Image, h) == SLY_E_STALE_HANDLE && h == 73);
        VERIFY(a::resolve(OTHER_ID, a::Model, h) == SLY_E_STALE_HANDLE && h == 73);
        VERIFY(a::resolve(MODEL_ID, a::Image, h) == SLY_E_INVALID_ARGUMENT && h == 73);
        VERIFY(a::resolve(MODEL_ID, a::Model, model) == SLY_OK && model);
        VERIFY(a::resolve(MODEL_ID, a::Model, h) == SLY_OK && h == model);
        VERIFY(a::getInfo(model, info) == SLY_OK && !info.ready && info.bytes == EXPECT_BYTES && info.role == a::Model);
        if (ACCESS_MODE == 1) {
            VERIFY(a::request(model, another) == SLY_E_DENIED && another == 19);
            VERIFY(a::release(model) == SLY_E_DENIED);
            break;
        }
        VERIFY(a::resolve("badge", a::Image, badge) == SLY_OK && badge != model);
        VERIFY(a::request(model, ticket) == SLY_OK);
        VERIFY(a::request(badge, another) == SLY_E_BUSY && another == 19);
        {
            int status = 987;
            VERIFY(sly::command::getResult(ticket, status) == SLY_E_NOT_READY && status == 987);
        }
        return;
    case 3:
        result(SLY_OK);
        VERIFY(a::getInfo(model, info) == SLY_OK && info.ready);
        VERIFY(info.parts == EXPECT_PARTS && info.vertices == EXPECT_VERTICES && info.triangles == EXPECT_TRIANGLES);
        VERIFY(info.min[0] < -0.25f && info.max[1] > 1.f && info.max[2] > 0.1f && !info.width && !info.height);
        VERIFY(a::request(badge, ticket) == SLY_OK);
        VERIFY(a::release(badge) == SLY_OK && a::release(badge) == SLY_E_STALE_HANDLE);
        VERIFY(a::getInfo(badge, info) == SLY_E_STALE_HANDLE && info.parts == EXPECT_PARTS);
        VERIFY(a::resolve("badge", a::Image, h) == SLY_OK && h != badge);
        badge = h;
        return;
    case 4:
        result(SLY_E_STALE_HANDLE);
        VERIFY(a::getInfo(badge, info) == SLY_OK && !info.ready);
        VERIFY(a::request(badge, ticket) == SLY_OK);
        return;
    case 5:
        result(SLY_OK);
        VERIFY(a::getInfo(badge, info) == SLY_OK && info.ready && info.role == a::Image);
        VERIFY(info.width == 3 && info.height == 2 && !info.parts);
        VERIFY(a::resolve("wide", a::Image, h) == SLY_OK && a::request(h, ticket) == SLY_OK);
        return;
    case 6:
        result(SLY_E_LIMIT);
        VERIFY(a::resolve("wide", a::Image, h) == SLY_OK && a::getInfo(h, info) == SLY_OK && !info.ready && !info.width);
        VERIFY(a::release(h) == SLY_OK);
        VERIFY(a::resolve("spare", a::Model, spare) == SLY_OK && a::request(spare, ticket) == SLY_OK);
        return;
    case 7:
        result(BAD_MODEL ? SLY_E_INVALID_ARGUMENT : SLY_OK);
        VERIFY(a::getInfo(spare, info) == SLY_OK && info.ready == !BAD_MODEL);
        VERIFY(info.triangles == (BAD_MODEL ? 0 : EXPECT_TRIANGLES));
        VERIFY(a::release(spare) == SLY_OK && a::release(badge) == SLY_OK && a::release(model) == SLY_OK);
        VERIFY(a::request(model, another) == SLY_E_STALE_HANDLE && another == 19);
        VERIFY(a::resolve(MODEL_ID, a::Model, h) == SLY_OK && h != model && a::getInfo(h, info) == SLY_OK && !info.ready);
        break;
    default: return;
    }
    step = 100;
    VERIFY(sly::log(SLY_LOG_INFO, "Asset probe passed") == SLY_OK);
}
}
int sly_mod_init() { return sly::guest::onEvent(sly::guest::Tick); }
SLY_EVENT(unsigned topic, unsigned, unsigned) { if (topic == 3) check_assets::tick(); }
'''

for name, mode in [("jetpack", 2), ("canal-coupe", 2), ("jetpack", 1), ("canal-coupe", 0)]:
    home = root / f"{name}-{mode}"
    mods = home / "Mods"
    mods.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY2", "SLY3"))}
    env.update(TEMP=str(home), TMP=str(home), SDL_AUDIODRIVER="dummy")
    source = home / "project"
    shutil.copytree(samples / name / edition, source, ignore=shutil.ignore_patterns("dist"))
    project, = source.glob("*.slyn")
    manifest = source / "manifest.json"
    doc = json.loads(manifest.read_bytes())
    doc["permissions"] += ["events.subscribe"] + ["assets.read", "assets.write"][:mode]
    ability = name == "jetpack"
    model_id, other = ("attachment", "body") if ability else ("body", "attachment")
    model, = source.glob(f"files/**/{model_id}.glb")
    parts, vertices, triangles = (4, 584, 500) if ability else (78, 4308, 1436)
    defines = dict(MODEL_ID=json.dumps(model_id), OTHER_ID=json.dumps(other), EXPECT_BYTES=model.stat().st_size,
                   EXPECT_PARTS=parts, EXPECT_VERTICES=vertices, EXPECT_TRIANGLES=triangles,
                   ACCESS_MODE=mode, BAD_MODEL=int(ability))
    main = source / "src/main.cpp"
    code = main.read_text(encoding="utf-8")
    marker = "int sly_mod_init() { return SLY_OK; }"
    assert code.count(marker) == 1
    main.write_text("".join(f"#define {k} {v}\n" for k, v in defines.items()) +
                    code.replace(marker, probe), encoding="utf-8")
    if mode == 2:
        private = source / "files/assets/mod"
        private.mkdir(parents=True, exist_ok=True)
        (private / "badge.png").write_bytes(png(3, 2))
        (private / "wide.png").write_bytes(png(1025, 1))
        extra = bytearray(model.read_bytes())
        if ability:
            # Keep the GLB and package headers valid, with a bad index inside the active scene.
            size, = struct.unpack_from("<I", extra, 12)
            gltf = json.loads(extra[20:20+size])
            index = gltf["meshes"][0]["primitives"][0]["indices"]
            accessor = gltf["accessors"][index]
            view = gltf["bufferViews"][accessor["bufferView"]]
            offset = 28 + size + view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
            extra[offset:offset+2] = b"\xff\xff"
        (private / "spare.glb").write_bytes(extra)
        doc["assets"] = {"badge": "png", "wide": "png", "spare": "glb"}
    manifest.write_text(json.dumps(doc))
    run(cli, "build", project)
    archive, = (source / "dist").glob("*.sly3mod")
    package = json.loads(run(cli, "library", "inspect", archive))
    mid, digest = package["Id"], package["Digest"]
    assert package["Permissions"] == doc["permissions"]
    if mode == 2 and ability:
        hidden = home / "undeclared.sly3mod"
        shutil.copyfile(archive, hidden)
        with zipfile.ZipFile(hidden, "a") as z:
            z.writestr("files/assets/mod/hidden.png", png(3, 2))
        assert "unexpected guest package entries" in run(cli, "library", "inspect", hidden, reject=True)
        changed = home / "changed.sly3mod"
        with zipfile.ZipFile(archive) as src, zipfile.ZipFile(changed, "w") as dst:
            for entry in src.infolist():
                body = src.read(entry)
                if entry.filename == "files/assets/mod/badge.png":
                    body = png(3, 3)
                dst.writestr(entry, body)
        assert json.loads(run(cli, "library", "inspect", changed))["Digest"] != digest
        run(cli, "package.install", mods, changed, digest, reject=True)
    run(cli, "package.install", mods, archive, digest)
    run(cli, "package.enable", mods, mid, digest)
    log = run(game, "--data-dir", data, "--user-dir", home, "--mods", mods, "--headless", "--fixed-dt",
              "--renderer", "opengl", "--size", "1280x720", "--mod-test-world", "--no-mod-packages",
              "--guest-library", mods, "--guest-required", mid, "--frames", "64")
    assert all(s in log for s in ("sly-runtime: active " + mid, "Asset probe passed", "sly-runtime: released " + mid))
    assert "quarantined" not in log and "Asset assertion" not in log, home
    print("PASS", edition, mid, mode, digest, flush=True)
