"""Replay two released behavior.2 archives independently and together in isolated Test Worlds."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest().upper()


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("host", "cli", "data", "ability", "vehicle", "evidence"):
        parser.add_argument(key, type=lambda s: Path(s).resolve(strict=True))
    args = parser.parse_args()
    root = Path(tempfile.mkdtemp(prefix="pair-", dir=args.evidence))
    print(root, flush=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("SLY2", "SLY3"))}
    env.update(SDL_AUDIODRIVER="dummy", SLY2N_GADGETPRINT="1", TEMP=str(root), TMP=str(root))

    def run(folder, name, *cmd):
        p = subprocess.run(cmd, env=env, cwd=folder, timeout=180, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
        (folder / (name + ".log")).write_bytes(p.stdout)
        check(p.returncode == 0, (folder, name, p.returncode, p.stdout[-500:]))
        return p.stdout.decode("utf-8-sig", errors="replace")

    roles = {"ability": args.ability, "vehicle": args.vehicle}
    initial = {str(f): digest(f) for f in (args.host, args.cli, *roles.values())}
    mods = {}
    for role, archive in roles.items():
        info = json.loads(run(root, role, args.cli, "library", "inspect", archive))
        check(re.fullmatch("[0-9a-fA-F]{64}", info["Digest"]) and info["Abi"] == "behavior.2", info)
        with zipfile.ZipFile(archive) as z:
            manifest = json.loads(z.read("mod.json"))
            runtime = manifest["runtime"]
            check(runtime["behavior"] == role and runtime["entrypoint"] == "binaries/main.wasm", runtime)
            module = z.read(runtime["entrypoint"])
            check(module.startswith(b"\0asm\x01\0\0\0"), role)
            mods[role] = dict(id=info["Id"], approval=info["Digest"], key=runtime["key"], size=len(module),
                              wasm=hashlib.sha256(module).hexdigest())
    results = {}
    for case, enabled in (("none", ()), ("both", tuple(roles)), ("ability", ("ability",)),
                          ("vehicle", ("vehicle",))):
        folder = root / case
        library = folder / "Mods"
        library.mkdir(parents=True)
        for role in enabled:
            sha = mods[role]["approval"]
            run(folder, "install-" + role, args.cli, "library", "install", library, roles[role], sha)
            run(folder, "enable-" + role, args.cli, "library", "enable", library, mods[role]["id"], sha)
        log = run(folder, "game", args.host, "--data-dir", args.data, "--user-dir", folder, "--mods", library,
                  "--headless", "--fixed-dt", "--renderer", "opengl", "--size", "1280x720",
                  "--screenshot", folder / "world.png", "--mod-test-world", "--no-mod-packages",
                  *(["--guest-library", library] if enabled else []),
                  "--frames", "501", "--press", "L1@66+43,L3@460+3,R3@460+3,CROSS@470+2")
        check("501 frames: update" in log and not any(word in log for word in
              ("quarantined", "guest rejected", "guest shutdown failed")), case)
        counts = {}
        for role, info in mods.items():
            action = ("jetpack: start " if role == "ability" else "vehicle spawn: ") + info["key"]
            if role == "vehicle":
                action += " parked oid="
            for marker in ("active " + info["id"] + " ", action, "released " + info["id"]):
                check((marker in log) == (role in enabled), (case, marker))
            count = re.search(rf"sly-runtime: {role}: (\d+) behavior frame responses", log)
            counts[role] = int(count[1]) if count else 0
            check((counts[role] > 0) == (role in enabled), (case, counts))
        check(all(digest(Path(path)) == sha for path, sha in initial.items()), "Input changed")
        print("PASS", case, counts, flush=True)
        results[case] = counts
    (root / "verified.json").write_text(json.dumps(dict(inputs=initial, mods=mods, cases=results),
                                                  indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
