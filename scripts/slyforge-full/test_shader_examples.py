"""Offline Studio sample regression. Set SLYFORGE_LAB to also compare the static site.

Run with Python 3.11+ from a full checkout. No compiler, installer or guest is launched.
"""
import base64
import importlib.util
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch
import zipfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SAMPLES = ROOT / "downloads/slyforge-sdk/samples/shader-studio"
STARTER = json.loads((ROOT / "tools/SlyForgeSDK/shaders/starter.json").read_bytes())
EXAMPLES = {
    "Studio Look.slyn": ("shader-engine.sly3mod", 1),
    "Luna Notte.slyn": ("Luna-Notte.sly3mod", 1),
    "Luna Notte v2.slyn": ("Luna-Notte-v2.sly3mod", 2),
    "Cinematic v2.slyn": ("Cinematic-v2.sly3mod", 2),
    "Studio Look v2.slyn": ("Studio-Look-v2.sly3mod", 2),
}


VENICE = {
    "Venice Adaptive.slyn": ("Venice-Adaptive.sly3mod", 1),
    "Venice Weather.slyn": ("Venice-Weather.sly3mod", 2),
}


def entries(path):
    with zipfile.ZipFile(path) as archive:
        return {name: archive.read(name) for name in archive.namelist()}


def write(path, files):
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, body in files.items():
            archive.writestr(name, body)


def leb(n):
    return bytes([n]) if n < 128 else bytes([128 | (n & 127)]) + leb(n >> 7)


def module(project, version):
    stages = {name[4:]: body.decode("utf-8-sig") for name, body in entries(project).items()
              if name.startswith("src/") and name != "src/main.cpp"}
    data = json.dumps({"studio-look": stages}, sort_keys=True, separators=(",", ":"), ensure_ascii=False)
    payload = b"\x12slyforge.shaders." + str(version).encode() + data.encode()
    return base64.b64decode(STARTER["module"]) + b"\0" + leb(len(payload)) + payload


class ShaderExamples(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        work = Path(temp.name)
        # Import only the packaging logic. Do not initialize the CI workbench.
        wb = SimpleNamespace(ROOT=ROOT, TEMP=work, WORK=work, run=Mock(side_effect=self.command), note=Mock())
        spec = importlib.util.spec_from_file_location("assemble", HERE / "assemble.py")
        self.app = importlib.util.module_from_spec(spec)
        with patch.dict(sys.modules, {"workbench": wb}), patch.dict(os.environ, {"GITHUB_SHA": "fixture"}), \
                patch.object(sys, "path", [str(HERE), *sys.path]):
            spec.loader.exec_module(self.app)
        self.root = work / "sdk"
        self.sample = self.root / "samples/shader-studio"
        shutil.copytree(SAMPLES, self.sample)
        self.glsl = work / "glsl"
        for name, text in STARTER["project"].items():
            if name != "mod.json":
                path = self.glsl / "source" / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(text.encode())
        old = self.glsl / "Studio Look.slyn"
        shutil.copyfile(SAMPLES / old.name, old)
        write(self.glsl / "shader-engine.sly3mod",
              {"mod.json": STARTER["manifest"], "binaries/main.wasm": module(old, 1)})
        (self.app.STUDIO / "Packages").mkdir(parents=True)

    def command(self, cli, verb, path, *args, capture):
        self.assertTrue(capture)
        self.assertEqual(cli, self.app.PORTABLE / "SlyForge.Portable.exe")
        if verb == "inspect":
            self.assertEqual(args, ("--region", "both"))
            meta = json.loads(entries(path)["mod.json"])
            return {**meta, "capabilities": {"inspection": "validated-package"}}
        self.assertEqual(verb, "build")
        name, version = (EXAMPLES | VENICE)[path.name]
        self.assertEqual(args, ("--snapshot", "--region", "both", "-o", self.app.WORK / "shader-rebuilt" / name))
        if path.name in VENICE:
            project = entries(path)
            meta = json.loads(project["mod.json"])
            manifest = {**json.loads(project["manifest.json"]), "format": "safehouse-mod", "format_version": 3,
                        **{k: meta[k] for k in ("name", "author", "description", "game", "regions")}}
        else:
            manifest = json.loads(entries(SAMPLES / name)["mod.json"])
        write(args[-1], {"mod.json": json.dumps(manifest, sort_keys=True), "binaries/main.wasm": module(path, version)})
        return {**manifest, "runtimeTested": False}

    def test_venice_projects_match_across_checkouts(self):
        source = ROOT / "tools/SlyForgeSDK/shaders"
        spec = importlib.util.spec_from_file_location("build_venice", source / "build_venice.py")
        generator = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(generator)
        checkout = self.root / "shaders"
        checkout.mkdir()
        generator.HERE = checkout
        for newline in (b"\n", b"\r\n"):
            for name in ("pipeline.json", "venice-weather.glsl", "venice-adaptive.frag"):
                data = (source / name).read_bytes().replace(b"\r\n", b"\n")
                (checkout / name).write_bytes(data.replace(b"\n", newline))
            for name in VENICE:
                project = self.root / name
                data = generator.project(self.sample, project.stem)
                if project.exists():
                    self.assertEqual(project.read_bytes(), data, name)
                project.write_bytes(data)

    def test_inventory(self):
        self.assertEqual(self.app.SHADERS, EXAMPLES)
        self.app.add_examples()
        staged = self.app.WORK / "staged"
        shutil.copytree(self.app.STUDIO, staged)
        self.app.check_packages(staged, self.app.PORTABLE / "SlyForge.Portable.exe")
        # Five universal gameplay examples plus Astra and all shader alternatives.
        self.assertEqual(self.app.VENICE, VENICE)
        expected = 6 + len(EXAMPLES) + len(VENICE)
        self.assertEqual(self.app.wb.run.call_count, len(EXAMPLES) + len(VENICE) - 1 + expected)
        for project, (package, version) in VENICE.items():
            snapshot = staged / "Samples/shader-studio" / project
            output = staged / "Packages" / package
            self.assertEqual(entries(output)["binaries/main.wasm"], module(snapshot, version))
            src = entries(snapshot)
            if version == 2:
                p = json.loads(src["src/pipeline.json"])
                self.assertIn(b"// SlyForge: scene-weather 1", src["src/post.frag"])
                self.assertEqual(p["params"]["airLayer"], 1)
                self.assertIn("lib/weather.glsl", p["libraries"])
            else:
                self.assertNotIn("src/pipeline.json", src)
        self.assertEqual(len(list((staged / "Samples").rglob("*.slyn"))), expected)
        for project, (package, version) in EXAMPLES.items():
            snapshot = staged / "Samples/shader-studio" / project
            output = staged / "Packages" / package
            self.assertEqual(snapshot.read_bytes(), (SAMPLES / project).read_bytes())
            self.assertEqual(entries(output)["binaries/main.wasm"], module(snapshot, version))
            if version == 2 or project == "Luna Notte.slyn":
                self.assertEqual(output.read_bytes(), (SAMPLES / package).read_bytes())
        (staged / "Packages/private.sly3mod").touch()
        with self.assertRaisesRegex(ValueError, "inventory"):
            self.app.check_packages(staged, self.app.PORTABLE / "SlyForge.Portable.exe")

    @unittest.skipUnless(os.getenv("SLYFORGE_LAB"), "optional local static site")
    def test_lab(self):
        self.app.add_shader_example(self.root)
        lab = Path(os.environ["SLYFORGE_LAB"])
        for project, (package, _) in EXAMPLES.items():
            snapshot = self.app.STUDIO / "Samples/shader-studio" / project
            output = self.app.STUDIO / "Packages" / package
            self.assertEqual(snapshot.read_bytes(), (lab / project).read_bytes())
            other = entries(lab / package)
            self.assertEqual(set(other), {"mod.json", "binaries/main.wasm"})
            self.assertEqual(entries(output)["binaries/main.wasm"], other["binaries/main.wasm"])
            self.assertEqual(json.loads(entries(output)["mod.json"]), json.loads(other["mod.json"]))

    def test_bundled_shader_drift(self):
        for name in ("dist/shader-engine.sly3mod", "profiles/venice-weather/post.frag",
                     "profiles/venice-adaptive/post.frag"):
            with self.subTest(name=name):
                path = self.sample / name
                original = path.read_bytes()
                path.write_bytes(original + b"\n")
                with self.assertRaisesRegex(ValueError, "changed shader sample"):
                    self.app.add_shader_example(self.root)
                path.write_bytes(original)
        (self.sample / "profiles/venice-weather/extra.glsl").write_text("extra")
        with self.assertRaisesRegex(ValueError, "inventory"):
            self.app.add_shader_example(self.root)

    def test_reject_drift(self):
        project = self.sample / "Cinematic v2.slyn"
        mod = self.sample / "Cinematic-v2.sly3mod"
        wasm = entries(mod)["binaries/main.wasm"]
        for file, key, bad in [
            (project, "src/main.cpp", b"unreviewed guest"),
            (project, "src/pipeline.json", b'{"version":2.0,"passes":["look"]}'),
            (project, "src/post.frag", b"changed"),
            (project, "src/common.glsl", b"/" * 16385),
            (project, "src/extra.glsl", b"extra"),
            (mod, "binaries/main.wasm", wasm.replace(b"shaders.2", b"shaders.1")),
            (mod, "binaries/main.wasm", b"\xff" + wasm[1:]),
            (mod, "binaries/other.wasm", wasm),
            (mod, "mod.json", entries(self.sample / "Luna-Notte-v2.sly3mod")["mod.json"]),
            (mod, "mod.json", b'{"id":"other","id":"shader-engine"}'),
            (project, "manifest.json", json.dumps({**json.loads(entries(project)["manifest.json"]),
                                                   "permissions": ["runtime.basic", "world.write"]})),
        ]:
            with self.subTest(file=file.name, key=key):
                write(file, {**entries(file), key: bad})
                with self.assertRaises(ValueError):
                    self.app.add_shader_example(self.root)
                self.assertFalse((self.app.STUDIO / "Samples/shader-studio").exists())
                shutil.copyfile(SAMPLES / file.name, file)

    def test_reject_extra_sample(self):
        (self.sample / "unreviewed.sly3mod").touch()
        with self.assertRaisesRegex(ValueError, "inventory"):
            self.app.add_shader_example(self.root)
        self.app.wb.run.assert_not_called()


if __name__ == "__main__":
    unittest.main()
