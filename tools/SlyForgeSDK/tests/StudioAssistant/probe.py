"""Offline assertions for the actual WinExe and/or standalone .NET test fixture.
Python 3.11+. Does not build anything or start an AI app.
"""
import argparse
import json
from pathlib import Path
import queue
import re
import subprocess
import threading
import tomllib

LEGACY = ("2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05")
VERSION = "2026-07-28"
MOCK = "Offline-Client\n\u202eunknown"
DEAD = "2147483647-" + "0" * 32
NAMES = ["get_context", "plan_changes", "proposal_status", "search_sdk", "read_sdk", "search_assets", "list_editors", "list_controls", "get_logic", "get_level_budget", "get_rig", "validate_plan", "propose_steps", "get_activity"]


def meta(version=VERSION):
    return {"io.modelcontextprotocol/protocolVersion": version,
            "io.modelcontextprotocol/clientInfo": {"name": MOCK, "version": "1.1"},
            "io.modelcontextprotocol/clientCapabilities": {}}


class Peer:
    def __init__(self, path, *args):
        self.p = subprocess.Popen([str(path), *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        self.q = queue.Queue()
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.p.stdout:
            self.q.put(line)
        self.q.put(None)

    def send(self, raw):
        if not isinstance(raw, bytes):
            raw = (raw if isinstance(raw, str) else json.dumps(raw, ensure_ascii=False)).encode()
        self.p.stdin.write(raw + b"\n")
        self.p.stdin.flush()

    def recv(self, timeout=9):
        line = self.q.get(timeout=timeout)
        assert line is not None, "Premature EOF"
        assert b"private-mock-text" not in line
        return json.loads(line.decode("utf-8"))

    def quiet(self, timeout=.16):
        try:
            frame = self.q.get(timeout=timeout)
        except queue.Empty:
            return
        raise AssertionError(f"Unexpected frame {frame!r}")

    def rpc(self, i, method, params=None):
        rpc = {"jsonrpc": "2.0", "method": method}
        if i is not None:
            rpc["id"] = i
        if params is not None:
            rpc["params"] = params
        self.send(rpc)

    def call(self, i, name, args=None, modern=False):
        params = {"name": name, "arguments": {} if args is None else args}
        if modern:
            params["_meta"] = meta()
        self.rpc(i, "tools/call", params)

    def expect(self, i, error=None):
        packet = self.recv()
        assert packet["jsonrpc"] == "2.0" and packet["id"] == i, packet
        if error is not None:
            assert packet["error"]["code"] == error, packet
            return packet["error"]
        assert "error" not in packet, packet
        return packet["result"]

    def content(self, i, failed=False, modern=False):
        reply = self.expect(i)
        if modern:
            assert reply["resultType"] == "complete", reply
        assert reply["isError"] == failed, reply
        assert len(reply["content"]) == 1 and reply["content"][0]["type"] == "text"
        text = reply["content"][0]["text"]
        return text if failed else json.loads(text)

    def init(self, version=LEGACY[0]):
        self.rpc(0, "initialize", {"protocolVersion": version, "capabilities": {},
                                   "clientInfo": {"name": MOCK, "version": "1.1"}})
        init = self.expect(0)
        assert init["protocolVersion"] == (version if version in LEGACY else LEGACY[0]), init
        assert init["capabilities"] == {"tools": {}}
        self.rpc(None, "notifications/initialized")

    def __enter__(self):
        return self

    def __exit__(self, exc_type, *_):
        try:
            if self.p.poll() is None:
                self.p.stdin.close()
                self.p.wait(timeout=6)
            if exc_type is None:
                assert self.p.returncode == 0, self.p.returncode
                assert not self.p.stderr.read(), "Unexpected stderr"
        finally:
            if self.p.poll() is None:
                self.p.kill()
                self.p.wait(timeout=3)


def stdio(exe):
    for bad in ["..", r"\\other\pipe\endpoint", "1-" + "0" * 31, "1-" + "a" * 32 + "/x"]:
        p = subprocess.run([exe, "--studio-mcp", bad], input=b"", capture_output=True, timeout=8)
        assert p.returncode == 2 and not p.stdout, (bad, p.returncode)
    for version in (*LEGACY, "2100-01-01"):
        with Peer(exe, "--studio-mcp", DEAD) as client:
            client.rpc(1, "tools/list")
            client.expect(1, -32602)
            client.init(version)
            client.rpc("lijst 🍋", "tools/list", {})
            check_tools(client.expect("lijst 🍋")["tools"])
    with Peer(exe, "--studio-mcp", DEAD) as c:
        c.send(b"\xff")
        c.expect(None, -32700)
        c.send(b"{" * (256 * 1024 + 1))
        c.expect(None, -32600)
        c.send('{"jsonrpc":"2.0","id":1,"id":2,"method":"ping"}')
        c.expect(None, -32700)
        c.rpc(1, "server/discover", {"_meta": meta("2100-01-01")})
        assert VERSION in c.expect(1, -32022)["data"]["supported"]
        c.rpc(2, "server/discover", {"_meta": meta()})
        d = c.expect(2)
        assert d["resultType"] == "complete" and VERSION in d["supportedVersions"]
        c.rpc(3, "tools/list", {"_meta": meta()})
        check_tools(c.expect(3)["tools"])
        c.rpc(4, "tools/list")
        c.expect(4, -32602)
        c.init()
        c.rpc(5, "resources/list")
        c.expect(5, -32601)
        c.call(6, "apply_changes")
        c.expect(6, -32602)
        for i, (name, args) in enumerate([
            ("search_sdk", {"query": "x", "limit": 99}), ("read_sdk", {"id": "test", "offset": -1}),
            ("list_controls", {"query": "y" * 122}), ("get_activity", {"id":"../../file"}),
            ("propose_steps", {"revision": "x", "summary": "x", "steps": ["exit"]}),
            ("get_level_budget", {"id": 1}), ("get_rig", {"id": 1}), ("validate_plan", {"plan": {}}), ("validate_plan", {"plan":{"x":1}, "apply":True}),
            ("get_context", {"path": "x"}), ("plan_changes", {}), ("plan_changes", {"plan": {}}),
            ("plan_changes", {"plan": {"a": 1}, "apply": True}),
            ("proposal_status", {"id": "../unknown"}), ("proposal_status", {"id": "a" * 97}),
            ("plan_changes", {"plan": {"oversize": "j" * 196608}}),
        ], 7):
            c.call(i, name, args)
            assert "Invalid arguments" in c.content(i, failed=True)
        c.call(21, "get_context")
        assert "unavailable" in c.content(21, failed=True)
        c.rpc(22, "ping")
        assert c.expect(22) == {}
    print("PASS stdio versions, discovery, limits, framing, tool schemas, errors, no active editor")


def check_tools(tools):
    assert [t["name"] for t in tools] == NAMES
    assert [t["annotations"]["readOnlyHint"] for t in tools] == [name not in ("plan_changes", "propose_steps") for name in NAMES]
    for tool in tools:
        assert tool["inputSchema"]["additionalProperties"] is False
        assert tool["annotations"]["openWorldHint"] is False


def config(cfg, exe):
    endpoint = cfg["Endpoint"]
    assert re.fullmatch(r"[1-9]\d*-[\da-f]{32}", endpoint)
    server = json.loads(cfg["DesktopJson"])["mcpServers"]["slyforge"]
    assert server == tomllib.loads(cfg["CodexToml"])["mcp_servers"]["slyforge"]
    assert Path(server["command"]).samefile(exe) and server["args"] == ["--studio-mcp", endpoint]
    assert cfg["CommandLine"] == f'"{server["command"]}" --studio-mcp {endpoint}'
    def unquote(key, prefix):
        command = cfg[key]
        assert command.startswith(prefix + "'") and command.endswith("'")
        return command[len(prefix)+1:-1].replace("''", "'")
    assert server == json.loads(unquote("ClaudePowerShell", "claude --mcp-config "))["mcpServers"]["slyforge"]
    assert server == tomllib.loads(unquote("CodexPowerShell", "codex -c "))["mcp_servers"]["slyforge"]
    return endpoint


def join(studio, client, tool, modern=False):
    peer = studio.recv()["join"]
    assert peer["BridgePid"] == client.p.pid and peer["Tool"] == tool
    assert peer["SingleRequest"] == modern and "\n" not in peer["ClientName"] and "\u202e" not in peer["ClientName"]


def fixture(exe, studio_exe):
    with Peer(exe, "--mock-studio") as host:
        endpoint = config(host.recv(), exe)
        if studio_exe:
            # Even a genuine Studio from another image path must not attach.
            with Peer(studio_exe, "--studio-mcp", endpoint) as wrong:
                wrong.init()
                wrong.call(1, "get_context")
                wrong.content(1, failed=True)
                host.quiet()
        with Peer(exe, "--studio-mcp", endpoint) as c:
            c.init()
            c.rpc(1, "tools/list")
            check_tools(c.expect(1)["tools"])
            host.quiet()
            c.call(2, "get_context")
            join(host, c, "get_context")
            c.quiet()
            host.send("DENY")
            assert "declined" in c.content(2, failed=True)
            host.quiet()
            c.call(3, "get_context")
            join(host, c, "get_context")
            c.rpc(4, "ping")
            c.expect(4)
            c.call(5, "plan_changes", {"plan": {"n": 1}})
            assert "pending" in c.content(5, failed=True)
            c.rpc(None, "notifications/cancelled", {"requestId": 3})
            assert host.recv() == {"cancelled": True}
            c.quiet()
            c.call(6, "get_context")
            join(host, c, "get_context")
            host.send("ALLOW")
            assert host.recv() == {"called": "get_context"}
            assert c.content(6)["shared"] == "voorbeeld 🍋\ntweede regel"
            c.call(7, "plan_changes", {"plan": {"n": 1}})
            assert host.recv() == {"called": "plan_changes"}
            assert c.content(7) == {"id": "a-42", "status": "pending"}
            c.call(8, "proposal_status", {"id": "a-42"})
            assert host.recv() == {"called": "proposal_status"}
            assert c.content(8) == {"status": "pending"}
            c.call(9, "plan_changes", {"plan": {"bad": True}})
            assert host.recv() == {"called": "plan_changes"}
            assert "Rejected" in c.content(9, failed=True)
            c.call(10, "plan_changes", {"plan": {"unexpected": True}})
            assert host.recv() == {"called": "plan_changes"}
            c.content(10, failed=True)
        with Peer(exe, "--studio-mcp", endpoint) as c:
            for i in [11, 12]:
                c.call(i, "get_context", modern=True)
                join(host, c, "get_context", modern=True)
                host.send("ALLOW")
                assert host.recv() == {"called": "get_context"}
                assert c.content(i, modern=True)["shared"].startswith("voorbeeld")
            c.init()
            c.call(13, "get_context")
            join(host, c, "get_context")
            host.send("ALLOW")
            assert host.recv() == {"called": "get_context"}
            c.content(13)
            host.send("STOP")
            assert host.recv() == {"stopped": True}
            c.call(14, "get_context")
            c.content(14, failed=True)
    with Peer(exe, "--mock-studio") as host:
        assert config(host.recv(), exe) != endpoint
        with Peer(exe, "--studio-mcp", endpoint) as old:
            old.init()
            old.call(1, "get_context")
            old.content(1, failed=True)
            host.quiet()
        host.send("STOP")
        assert host.recv() == {"stopped": True}
    print("PASS fixture: config, denial, cancel, queue, consent, review, privacy, reconnect, revocation, stale endpoint")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", type=Path, help="published SlySdk.exe (negative and handshake tests only)")
    parser.add_argument("--fixture", type=Path, help="standalone McpFixture.exe (positive/negative IPC tests)")
    args = parser.parse_args()
    if not __debug__:
        parser.error("Assertions required")
    if not args.exe and not args.fixture:
        # Source-only invariant independent of the .NET build.
        source = (Path(__file__).parent.parents[1] / "native" / "SlySdk.Native" / "StudioMcpStdio.cs").read_text(encoding="utf-8")
        check_tools(json.loads(source.split('const string Tools = """')[1].split('"""')[0])["tools"])
        print("PASS static tool declarations only")
    if args.exe:
        stdio(args.exe.resolve())
    if args.fixture:
        stdio(args.fixture.resolve())
        fixture(args.fixture.resolve(), args.exe.resolve() if args.exe else None)
