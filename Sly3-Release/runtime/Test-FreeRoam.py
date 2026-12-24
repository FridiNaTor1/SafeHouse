"""Compare stock Venice and SDK free roam with the same extracted game files."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("data", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    root = args.output.resolve()
    root.mkdir(exist_ok=False, parents=True)
    exe = args.runtime.resolve(strict=True)
    data = args.data.resolve(strict=True)
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith(("SLY3_", "SLY2N_", "SLY2_"))}
    env.update(SDL_AUDIODRIVER="dummy", SLY3_CMTICK="30", SLY2N_HZPRINT="30")

    def run(name, options, expected=0):
        proc = subprocess.run([exe, *options], env=env, cwd=exe.parent, timeout=180,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        path = root / (name + ".log")
        path.write_bytes(proc.stdout)
        if proc.returncode != expected:
            raise RuntimeError(f"{name} exited with {proc.returncode}, expected {expected}. See {path}")
        return proc.stdout.decode("utf8", errors="replace")

    if "slyforge-mod-free-roam/1" not in run("capability", ["--mod-free-roam-support"]):
        raise RuntimeError("Missing free roam support")
    with tempfile.TemporaryDirectory(dir=root) as folder:
        profile = ["--user-dir", folder]
        for name, options in [
            ("no-profile", ["--world", "3"]),
            ("canal", ["--world", "4", *profile]),
            ("task", ["--world", "3:2064", *profile]),
            ("floor", ["--world", "3", "--mod-test-world", *profile]),
            ("save", ["--world", "3", "--save", "missing", *profile]),
            ("rc", ["--world", "3", "--vehicle-appearance-playtest", *profile])
        ]:
            log = run(name, ["--mod-free-roam", "--headless", "--frames", "1", *options], 2)
            if "--mod-free-roam requires" not in log:
                raise RuntimeError(f"{name} failed for the wrong reason")

    for name in ("stock", "roam"):
        profile = root / name
        mods = profile / "Mods"
        mods.mkdir(parents=True)
        image = root / (name + ".png")
        flags = ["--mod-free-roam"] if name == "roam" else []
        log = run(name, ["--data-dir", data, "--user-dir", profile, "--mods", mods,
                         "--no-mod-packages", "--world", "3", *flags, "--headless",
                         "--fixed-dt", "--renderer", "opengl", "--size", "960x540",
                         "--frames", "360", "--press", "LX=255@60+40,CROSS@135+5",
                         "--screenshot", image])
        if "world 3 v_ext loaded" not in log or not image.is_file():
            raise RuntimeError(f"Missing level or capture for {name}")
        if name == "stock":
            if "mod free roam:" in log or "cpp 10 focus -1" not in log:
                raise RuntimeError("Normal level start lost its original camera")
            continue
        required = ("mod free roam: v_ext ready", "focus 24", "hz 90 ", "hz 150 ")
        if any(s not in log for s in required) or "cpp 10 focus -1" in log:
            raise RuntimeError("Free roam did not keep the player camera")
        if not re.search(r"hz 90 .*hp 40 state 1 .*floor 1 .*vel (?!0\.00 0\.00 )", log):
            raise RuntimeError("Walking on solid ground failed")
        if not re.search(r"hz 150 .*hp 40 .*floor -1 .*jump 1 ", log):
            raise RuntimeError("Jump failed")
        saves = profile / "Saves"
        metadata = {saves / ".safehouse-profile", saves / ".safehouse-profile.lock"}
        if any(p.is_file() and p not in metadata for p in saves.rglob("*")):
            raise RuntimeError("Free roam wrote a file other than profile metadata under Saves")
    print("PASS: isolated startup, stock intro, camera, walking, jump and no campaign save writes")


if __name__ == "__main__":
    main()
