"""Check the distributed SDK and the actual wasm32 import contracts.

Run python tools/SlyForgeSDK/guest/tests/verify_bindings.py from any directory.
This reads source files only. verify_headers.py separately compiles the headers.
"""
import json
import operator
from pathlib import Path
import re
import unittest

GUEST = Path(__file__).resolve().parents[1]
ROOT = GUEST.parents[2]
GAME = ROOT / "Sly3-Release"
DOWNLOAD = ROOT / "downloads/slyforge-sdk"
SDK = DOWNLOAD / "samples/sdk"
PUBLIC = GUEST / "include/sly"


def text(path):
    # Git for Windows and the downloadable archive can use different newlines.
    return path.read_text(encoding="utf-8-sig")


def code(path):
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", text(path), flags=re.S)


def unique(rows):
    result = {}
    for key, value in rows:
        if key in result:
            raise AssertionError(f"Duplicate import {key}")
        result[key] = value
    return result


def c_types(params):
    # Parameter names are not part of the ABI. Keep pointer direction and type.
    return tuple(re.sub(r"\s+", "", re.sub(r"\b\w+\s*$", "", p)) for p in params.split(",") if p.strip())


def c_imports():
    pattern = (r'import_module\s*\(\s*"sly"\s*\)\s*,\s*import_name\s*\(\s*"(\w+)"\s*\)'
               r'\s*\)\s*\)\s*int\s+(\w+)\s*\(([^()]*)\)\s*;')
    for header in sorted(PUBLIC.rglob("*.h")):
        source = code(header)
        rows = re.findall(pattern, source)
        if len(rows) != len(re.findall(r"\bimport_name\s*\(", source)):
            raise AssertionError(f"Unrecognized import declaration or module in {header}")
        for name, function, args in rows:
            if name != function:
                raise AssertionError(f"{header.name} declares {function} as {name}")
            yield name, (header.relative_to(GUEST.parent).as_posix(), c_types(args))


def wire(types):
    # WAMR signatures use i for wasm32 memory offsets, I for 64-bit values.
    scalar = {"unsigned": "i", "int": "i", "uint32_t": "i", "int32_t": "i",
              "sly_handle_t": "I", "uint64_t": "I", "float": "f"}
    return "".join("i" if t.endswith("*") else scalar[t] for t in types) + ":i"


def rust_type(t):
    scalars = {"unsigned": "u32", "int": "i32", "char": "u8", "float": "f32", "void": "core::ffi::c_void",
               "sly_handle_t": "u64", "sly_vec3_t": "Vec3", "sly_gadget_state_t": "GadgetState",
               "sly_camera_view_t": "CameraView", "sly_entity_state_t": "EntityState"}
    if t.endswith("*"):
        return ("*const" if t.startswith("const") else "*mut") + scalars[t.removeprefix("const")[:-1]]
    return scalars[t]


def preflight_signature(expr, constants, flag, behavior):
    # guest_preflight.h selects a signature with a short chain of ternaries.
    # Read its actual flags and conditions instead of evaluating source as Python.
    def predicate(term):
        term = term.strip(" ()")
        if term == "!behavior":
            return not behavior
        lhs, op, rhs = term.split()
        if lhs != "flag":
            raise AssertionError(f"Unexpected preflight predicate {term}")
        return {"==": operator.eq, "!=": operator.ne, ">=": operator.ge}[op](
            flag, int(rhs) if rhs.isdigit() else constants[rhs])

    while "?" in expr:
        condition, signature, expr = re.match(r'\s*([^?]+)\?\s*"([^"]+)"\s*:(.*)', expr, re.S).groups()
        if any(all(predicate(term) for term in clause.split("&&")) for clause in condition.split("||")):
            return signature
    return expr.strip().strip('"')


class Bindings(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.public = unique(c_imports())
        cls.signatures = {name: wire(args) for name, (_, args) in cls.public.items()}

    def test_public_mirrors(self):
        def files(root):
            return {p.relative_to(root) for p in root.rglob("*") if p.is_file()}

        paths = files(GUEST / "include")
        # The downloadable samples omit exactly the three full-kit voyage headers.
        # Keep this contract aligned with scripts/slyforge/site/test_export_sdk.py.
        voyage = {Path("sly/atlas.h"), Path("sly/plot.h"), Path("sly/ship.h")}
        self.assertTrue(voyage <= paths)
        copies = files(SDK / "include")
        self.assertEqual(paths - voyage, copies)
        for path in sorted(copies):
            self.assertEqual(text(GUEST / "include" / path), text(SDK / "include" / path), str(path))
        for path in ("API-CATALOG.json", "Runtime-API.md"):
            self.assertEqual(text(DOWNLOAD / "guide" / path), text(SDK / path), path)
        for project in (DOWNLOAD / "samples").glob("*/*/include/behavior.h"):
            self.assertEqual(text(PUBLIC / "behavior.h"), text(project), str(project))

    def test_catalog(self):
        # Exports, local helpers, planned features and development RPCs are not imports.
        def imports():
            for row in json.loads(text(DOWNLOAD / "guide/API-CATALOG.json")):
                if row.get("type") == "import" and row.get("status") != "planned":
                    decl = re.fullmatch(r"int\s+(\w+)\s*\(([^()]*)\)", row["signature"])
                    self.assertIsNotNone(decl, row["signature"])
                    self.assertEqual(decl[1], row["name"])
                    yield row["name"], (row["source"], c_types(decl[2]))

        self.assertTrue(self.public)
        self.assertEqual(self.public, unique(imports()))

    def test_rust(self):
        # Rust mirrors sdk.h. behavior.h and ui.h expose separate C++ contracts.
        expected = {name: tuple(map(rust_type, args)) for name, (path, args) in self.public.items()
                    if path == "guest/include/sly/sdk.h"}
        source = code(PUBLIC / "sdk.rs")
        blocks = re.findall(r'#\[link\(wasm_import_module\s*=\s*"sly"\)\]\s*unsafe\s+extern\s+"C"\s*\{([^}]*)}', source)
        self.assertTrue(blocks)
        declarations = r'(?:#\[link_name\s*=\s*"(\w+)"\]\s*)?fn\s+(\w+)\s*\(([^()]*)\)\s*->\s*i32\s*;'
        rows = re.findall(declarations, "\n".join(blocks))
        self.assertEqual(len(rows), sum(len(re.findall(r"\bfn\s+", b)) for b in blocks))
        def rust_types(params):
            return tuple(re.sub(r"\s+", "", arg.split(":",1)[1]) for arg in params.split(",") if arg.strip())

        self.assertEqual(expected, unique((alias or name, rust_types(args)) for alias, name, args in rows))

    def test_native_host(self):
        source = code(GAME / "runtime/guest.cpp")
        self.assertRegex(source, r'wasm_runtime_register_natives\(\s*"sly"\s*,\s*symbols\s*,')
        table = re.search(r"NativeSymbol\s+symbols\[Count\]\s*\{(.*?)\};", source, re.S)[1]
        rows = re.findall(r'\{\s*"(\w+)"\s*,\s*reinterpret_cast<void\*>\((\w+)\)\s*,\s*"\((\w*)\)(\w)"', table)
        self.assertEqual(len(rows), len(re.findall(r'\{\s*"', table)))
        self.assertEqual(self.signatures, unique((name, args + ":" + ret) for name, _, args, ret in rows))
        for name, fn, _, _ in rows:
            body = re.search(rf"\bint32_t\s+{fn}\s*\(([^()]*)\)\s*\{{", source)
            self.assertIsNotNone(body, fn)
            params = c_types(body[1])
            self.assertEqual(params[0], "wasm_exec_env_t", fn)
            self.assertEqual(self.signatures[name], wire(params[1:]), fn)

    def test_preflight(self):
        header = GUEST / "include-host/guest_preflight.h"
        self.assertIn(header.relative_to(ROOT).as_posix(), code(GAME / "guest_preflight.h"))
        source = code(header)
        self.assertRegex(source, r's\.name\(\)\s*==\s*"sly"')
        # Match the allowlist only, not diagnostics or the export section.
        flags = re.search(r"const unsigned flag\s*=\s*([^;]+);", source)[1]
        entries = unique(re.findall(r'name\s*==\s*"(\w+)"\s*\?\s*(\w+)', flags))
        self.assertEqual(set(entries), set(self.public))
        # Bits 1 and 2 have different meanings in the two ABI branches.
        branch = re.search(r"\bbehavior\s*\?\s*\(([^()]*)\)", flags)[1]
        frame_names = set(re.findall(r'name\s*==\s*"(\w+)"', branch))
        self.assertEqual(frame_names, {k for k, (p, _) in self.public.items() if p.endswith("/behavior.h")})
        constants = {key: int(n) << int(shift or 0) for key, n, shift in
                     re.findall(r"(\w+Import)\s*=\s*(\d+)u?(?:\s*<<\s*(\d+))?", source)}
        expr = re.search(r"const auto sig\s*=\s*([^;]+);", source)[1]
        self.assertRegex(source, r"require\(types\[type\]\s*==\s*sig\s*,")
        used = {}
        for name, token in entries.items():
            flag = int(token) if token.isdigit() else constants[token]
            behavior = name in frame_names
            self.assertTrue(flag > 0 and not flag & (flag - 1), name)
            self.assertNotIn((behavior, flag), used, name)
            used[behavior, flag] = name
            self.assertEqual(self.signatures[name].replace("I", "l"),
                             preflight_signature(expr, constants, flag, behavior), name)


if __name__ == "__main__":
    unittest.main(verbosity=2)
