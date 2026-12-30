"""Preview a bounded postColor graph over a local Windows development session."""
import argparse
import ctypes
import json
import os
from pathlib import Path
import struct
import time

# A cool tint. Replace this object or pass --graph with a JSON graph file.
EXAMPLE = {"stage": "postColor", "nodes": [
    {"op": "scene"}, {"op": "rgb", "value": [0.55, 0.8, 1.0]},
    {"op": "multiply", "a": 0, "b": 1}
], "output": 2}


def discovery(pid):
    # The temporary discovery record requires FILE_SHARE_DELETE on Windows.
    path = Path(os.environ["LOCALAPPDATA"]) / "SlyForge" / "Sessions" / f"{pid}.json"
    win = ctypes.WinDLL("kernel32", use_last_error=True)
    win.CreateFileW.restype = ctypes.c_void_p
    file = ctypes.c_void_p(win.CreateFileW(str(path), 0x80000000, 7, None, 3, 0, None))
    if file.value == ctypes.c_void_p(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        buf, size = ctypes.create_string_buffer(1024), ctypes.c_ulong()
        if not win.ReadFile(file, buf, len(buf), ctypes.byref(size), None):
            raise ctypes.WinError(ctypes.get_last_error())
        record = json.loads(buf.raw[:size.value])
    finally:
        win.CloseHandle(file)
    prefix = f"SlyForge-{pid}-"
    suffix = record["pipe"].removeprefix(prefix)
    if (record.get("pid") != pid or not record["pipe"].startswith(prefix)
            or len(suffix) != 32 or any(ch not in "0123456789abcdef" for ch in suffix)):
        raise ValueError("Invalid local session record")
    return record


def rpc(pipe, method, **params):
    body = json.dumps({"jsonrpc": "2.0", "id": 1, "method": method, "params": params},
                      allow_nan=False).encode("utf-8")
    if len(body) > 65536:
        raise ValueError("Request exceeds 64 KiB")
    frame = struct.pack("<I", len(body)) + body
    if pipe.write(frame) != len(frame):
        raise OSError("Incomplete request")

    def read_exact(count):
        result = bytearray()
        while len(result) < count:
            chunk = pipe.read(count - len(result))
            if not chunk:
                raise EOFError("Session closed")
            result.extend(chunk)
        return result

    size, = struct.unpack("<I", read_exact(4))
    if not 0 < size <= 65536:
        raise ValueError("Invalid reply size")
    response = json.loads(read_exact(size))
    if response.get("id") != 1 or response.get("jsonrpc") != "2.0":
        raise ValueError("Mismatched reply")
    if "error" in response:
        raise RuntimeError(response["error"])
    return response["result"]


def preview(pid, backend, graph, seconds):
    record = discovery(pid)
    with open(r"\\.\pipe" + "\\" + record["pipe"], "r+b", buffering=0) as pipe:
        rpc(pipe, "session.hello", token=record["token"], shader=True)
        world = rpc(pipe, "world.getCurrent")["world"]
        validation = rpc(pipe, "shader.validate", backend=backend, graph=graph)
        if not validation["valid"]:
            raise ValueError(validation)
        applied = rpc(pipe, "shader.installPass", world=world, backend=backend, graph=graph)
        print(f"Installed on {applied['backend']} at frame {applied['frame']}", flush=True)
        try:
            time.sleep(seconds)
        finally:
            released = rpc(pipe, "shader.releasePass", world=world, **{"pass": applied["pass"]})
        print(f"Released at frame {released['frame']}", flush=True)
        return applied, released


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pid", type=int)
    parser.add_argument("--backend", choices=("opengl", "vulkan"), required=True)
    parser.add_argument("--graph", type=Path)
    parser.add_argument("--seconds", type=float, default=1.5)
    args = parser.parse_args()
    if not 0 < args.seconds <= 2:
        parser.error("--seconds must be positive and at most 2 for the pipe idle timeout")
    graph = json.loads(args.graph.read_text(encoding="utf-8")) if args.graph else EXAMPLE
    preview(args.pid, args.backend, graph, args.seconds)
