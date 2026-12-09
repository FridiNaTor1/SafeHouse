#!/usr/bin/env python3
"""Live check of the ShadowNet client library (shadownet/) against the real server, with one throwaway account.

Not part of ctest: it needs an official build (cane-shadownet-tests configured with SHADOWNET_APP_KEY), the network,
and the server's SSH access to read this account's verification mails (the server's mail is not deliverable yet: a
mail to an address at the server's own host name waits in its postfix queue, where this script reads the code and
then deletes that one message). Everything the script creates is deleted at the end (the account with its save and
leaderboard entries).

    scripts/test-shadownet-live.py build/hp/bin/cane-shadownet-tests --ssh-config SSH_CONFIG [--keep-dir D]
"""
import argparse
import json
import os
import random
import re
import shutil
import string
import subprocess
import sys
import tempfile
import time

parser = argparse.ArgumentParser()
parser.add_argument("cli")
parser.add_argument("--ssh-config", required=True)
parser.add_argument("--host", default="shadownet")
parser.add_argument("--keep-dir")
parser.add_argument("--leave-account", action="store_true", help="do not delete the account (UI screenshots)")
args = parser.parse_args()

work = args.keep_dir or tempfile.mkdtemp(prefix="shadownet-live-")
os.makedirs(work, exist_ok=True)
session_dir = os.path.join(work, "session")
env = dict(os.environ, SAFEHOUSE_SHADOWNET_DIR=session_dir)
failures = []


def cli(*a, session=None):
    e = dict(env, SAFEHOUSE_SHADOWNET_DIR=session or session_dir)
    out = subprocess.run([args.cli, "--cli", *a], env=e, capture_output=True, text=True, timeout=60)
    line = out.stdout.strip().splitlines()[-1] if out.stdout.strip() else "{}"
    try:
        return json.loads(line)
    except json.JSONDecodeError:
        return {"raw": line}


def check(name, cond, detail=""):
    print(("ok   " if cond else "FAIL ") + name + ("" if cond else f"  {detail}"))
    if not cond:
        failures.append(name)


def ssh(cmd):
    return subprocess.run(["ssh", "-F", args.ssh_config, args.host, cmd], capture_output=True, text=True, timeout=60).stdout


def mail_code(address, subject_hint=None, tries=20):
    """The 6-digit code of the newest queued mail to `address` (then that message is deleted from the queue)."""
    for _ in range(tries):
        time.sleep(3)
        queue = ssh("sudo -n postqueue -j")
        for line in queue.splitlines():
            try:
                item = json.loads(line)
            except json.JSONDecodeError:
                continue
            if not any(r.get("address", "").lower() == address.lower() for r in item.get("recipients", [])):
                continue
            qid = item["queue_id"]
            if not re.fullmatch(r"[0-9A-Za-z]+", qid):
                continue
            body = ssh(f"sudo -n postcat -bq {qid}")
            m = re.search(r"\b(\d{6})\b", body)
            ssh(f"sudo -n postsuper -d {qid}")
            if m:
                return m.group(1)
    return None


suffix = "".join(random.choice(string.ascii_lowercase + string.digits) for _ in range(6))
tag = "SnTest" + suffix
email = f"sn-test-{suffix}@master.thiefrush.fo"
password = "Pw-" + "".join(random.choice(string.ascii_letters + string.digits) for _ in range(14))
password2 = password + "x2"
print(f"test account {tag} <{email}> in {work}")

r = cli("register", tag, email, password, "FO")
check("register", r.get("ok") and r["value"]["account"]["thieftag"] == tag and not r["value"]["account"]["email_verified"], r)
check("no tokens returned", "access_token" not in json.dumps(r))
st = os.stat(os.path.join(session_dir, "session.json"))
check("session file 0600", (st.st_mode & 0o777) == 0o600, oct(st.st_mode))
check("session dir 0700", (os.stat(session_dir).st_mode & 0o777) == 0o700)
try:
    code = mail_code(email)
    check("verification mail in the queue", code is not None)
    r = cli("upload", "hackpack", args.cli, "x", "0")
    check("upload refused before verification", not r.get("ok") and r.get("code") == "email_unverified", r)
    r = cli("verify", "000000" if code != "000000" else "111111")
    check("wrong code refused", not r.get("ok") and r.get("code") == "code_invalid", r)
    r = cli("verify", code or "")
    check("verify", r.get("ok") and r["value"]["account"]["email_verified"], r)

    # Cross-Saves: first upload (no cloud save: revision 0), conflict on a stale revision, download + checksum
    save = os.path.join(work, "save.bin")
    with open(save, "wb") as f:
        f.write(os.urandom(5000))
    r = cli("meta", "hackpack")
    check("no cloud save yet", not r.get("ok") and r.get("code") == "no_save", r)
    r = cli("upload", "hackpack", save, "Test save 5%", "0")
    check("upload", r.get("ok") and r["value"]["save"]["revision"] == 1, r)
    r = cli("upload", "hackpack", save, "stale", "0")
    check("stale upload conflicts", not r.get("ok") and r.get("code") == "save_conflict" and r["data"]["current"]["revision"] == 1, r)
    r = cli("upload", "hackpack", save, "Test save 6%", "1")
    check("upload over revision 1", r.get("ok") and r["value"]["save"]["revision"] == 2, r)
    out = os.path.join(work, "down.bin")
    r = cli("download", "hackpack", out)
    check("download", r.get("ok") and r["value"]["revision"] == 2 and open(out, "rb").read() == open(save, "rb").read(), r)
    r = cli("saves")
    check("saves list", r.get("ok") and [s["game"] for s in r["value"]["saves"]] == ["hackpack"], r)

    # Token refresh: forget the access token, then 4 processes at once -> one refresh, everyone signed in
    cli("expire")
    procs = [subprocess.Popen([args.cli, "--cli", "account"], env=env, stdout=subprocess.PIPE, text=True) for _ in range(4)]
    results = [json.loads(p.communicate(timeout=60)[0].strip().splitlines()[-1]) for p in procs]
    check("parallel refresh", all(x.get("ok") for x in results), results)
    r = cli("account")
    check("still signed in after refresh", r.get("ok"), r)

    # Leaderboards: a stage score, a speedrun, cheat flags refused, filters
    board = "hackpack.SparkRunner.SparkRunnerA"   # (a real stage: a stage board is created by its first score)
    r = cli("submit", board, "12345")
    check("submit stage score", r.get("ok") and r["value"]["personal_best"], r)
    r = cli("submit", board, "500", "debug")
    check("debug mode refused", not r.get("ok") and r.get("code") == "cheat_flags", r)
    r = cli("submit", board, "500", "mods")
    check("mods refused", not r.get("ok") and r.get("code") == "cheat_flags", r)
    r = cli("board", board)
    check("board read", r.get("ok") and r["value"]["entries"][0]["thieftag"] == tag, r)
    r = cli("board", board, "windows")
    check("platform filter", r.get("ok") and r["value"]["total"] == 0, r)
    r = cli("me", board)
    check("my best", r.get("ok") and r["value"]["best"]["value"] == 12345, r)
    r = cli("submit", "sly2.any", "60000")
    check("implausible speedrun refused", not r.get("ok") and r.get("code") == "implausible", r)
    r = cli("games")
    check("games", r.get("ok") and any(g["id"] == "sly1" for g in r["value"]["games"]), r)
    r = cli("countries")
    check("countries incl. the Faroe Islands", r.get("ok") and any(c["code"] == "FO" for c in r["value"]["countries"]), r)

    # Passwords: change, sign in again; forgotten password with the mailed code
    r = cli("password", password, password2)
    check("change password", r.get("ok"), r)
    r = cli("logout")
    check("logout", r.get("ok") and not os.path.exists(os.path.join(session_dir, "session.json")), r)
    r = cli("account")
    check("signed out", not r.get("ok") and r.get("code") == "signed_out", r)
    r = cli("login", tag, password)
    check("old password refused", not r.get("ok") and r.get("code") == "invalid_credentials", r)
    r = cli("forgot", email)
    check("forgot password", r.get("ok"), r)
    code = mail_code(email)
    r = cli("reset", email, code or "", password)
    check("reset password", r.get("ok") and r["value"].get("reset"), r)
    r = cli("login", email, password)
    check("login after reset", r.get("ok"), r)
finally:
    if args.leave_account:
        print(f"account left in place: {tag}")
    else:
        r = cli("delete", password)
        if not r.get("ok"):
            r = cli("login", tag, password2)
            r = cli("delete", password2)
        check("delete account", r.get("ok"), r)
        r = cli("login", tag, password)
        check("account gone", not r.get("ok") and r.get("code") == "invalid_credentials", r)
        if not args.keep_dir:
            shutil.rmtree(work, ignore_errors=True)

print("FAILED: " + ", ".join(failures) if failures else "all live checks passed")
sys.exit(1 if failures else 0)
