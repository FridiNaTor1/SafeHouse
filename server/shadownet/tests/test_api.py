"""ShadowNet API tests. SQLite by default; SHADOWNET_TEST_DATABASE_URL=postgresql+psycopg://... runs them on PostgreSQL
(the database is wiped for every test, so point it at a throwaway database)."""

from __future__ import annotations

import base64
import hashlib
import os
import re

import pytest
from fastapi.testclient import TestClient
from sqlalchemy import text

from shadownet import cli
from shadownet.app import cleanup, create_app
from shadownet.config import Settings
from shadownet.db import Database

KEY = "test-app-key"
H = {"X-ShadowNet-App-Key": KEY}
PW = "correct horse battery"


@pytest.fixture()
def env(tmp_path, monkeypatch):
    url = os.environ.get("SHADOWNET_TEST_DATABASE_URL") or f"sqlite:///{tmp_path / 'sn.db'}"
    s = Settings(database_url=url, app_keys=[KEY], mail_mode="log", public_base_url="https://example.test/shadownet",
                 save_max_bytes=1024)
    db = Database(url)
    if not db.sqlite:
        with db.tx() as c:
            c.execute(text("DROP SCHEMA public CASCADE"))
            c.execute(text("CREATE SCHEMA public"))
    app = create_app(s, db)
    client = TestClient(app)
    monkeypatch.setenv("SHADOWNET_DATABASE_URL", url)
    yield client, app.state.ctx
    db.engine.dispose()


def last_code(ctx, to: str) -> str:
    for m in reversed(ctx.mail.outbox):
        if m["To"] == to:
            return re.search(r"\b(\d{6})\b", m.get_content()).group(1)
    raise AssertionError("no mail to " + to)


def last_link(ctx, to: str) -> str:
    for m in reversed(ctx.mail.outbox):
        if m["To"] == to:
            return re.search(r"token=([A-Za-z0-9_-]+)", m.get_content()).group(1)
    raise AssertionError("no mail to " + to)


def register(client, tag="Sly", email="sly@example.com", country="FO", pw=PW):
    r = client.post("/v1/auth/register", headers=H, json={"thieftag": tag, "email": email, "password": pw, "country": country})
    assert r.status_code == 201, r.text
    return r.json()


def auth(tok: str) -> dict:
    return {**H, "Authorization": f"Bearer {tok}"}


def verified_user(client, ctx, tag="Sly", email="sly@example.com", country="FO"):
    out = register(client, tag, email, country)
    r = client.post("/v1/auth/verify-email", headers=auth(out["access_token"]), json={"code": last_code(ctx, email)})
    assert r.status_code == 200 and r.json()["account"]["email_verified"], r.text
    return out


def make_admin(client, ctx, tag="Boss", email="boss@example.com"):
    out = verified_user(client, ctx, tag, email)
    with ctx.db.tx() as c:
        c.execute(text("UPDATE accounts SET role = 'admin' WHERE thieftag = :t"), {"t": tag})
    return out


# ---- basics ----

def test_health_and_app_key(env):
    client, _ = env
    assert client.get("/v1/health").json()["ok"]
    r = client.get("/v1/countries")
    assert r.status_code == 401 and r.json()["error"]["code"] == "app_key_invalid"
    r = client.get("/v1/countries", headers={"X-ShadowNet-App-Key": "fork"})
    assert r.status_code == 401
    cs = client.get("/v1/countries", headers=H).json()["countries"]
    assert len(cs) == 249
    fo = next(c for c in cs if c["code"] == "FO")
    assert fo["name"] == "Faroe Islands" and fo["flag"] == "\U0001F1EB\U0001F1F4"


def test_register_validation(env):
    client, _ = env
    bad = [
        ({"thieftag": "ab"}, "invalid_thieftag"),
        ({"thieftag": "admin"}, "thieftag_reserved"),
        ({"email": "nope"}, "invalid_email"),
        ({"password": "short"}, "weak_password"),
        ({"country": "XX"}, "invalid_country"),
    ]
    for patch, code in bad:
        body = {"thieftag": "Bentley", "email": "b@example.com", "password": PW, "country": "FO", **patch}
        r = client.post("/v1/auth/register", headers=H, json=body)
        assert r.status_code == 400 and r.json()["error"]["code"] == code, (patch, r.text)
    register(client, "Bentley", "b@example.com")
    r = client.post("/v1/auth/register", headers=H, json={"thieftag": "bentley", "email": "x@example.com", "password": PW,
                                                          "country": "FO"})
    assert r.json()["error"]["code"] == "thieftag_taken"
    r = client.post("/v1/auth/register", headers=H, json={"thieftag": "Murray", "email": "B@EXAMPLE.com", "password": PW,
                                                          "country": "FO"})
    assert r.json()["error"]["code"] == "email_taken"


def test_login_refresh_rotation_and_reuse(env):
    client, _ = env
    register(client)
    assert client.post("/v1/auth/login", headers=H, json={"login": "sly", "password": "wrong pass"}).status_code == 401
    r = client.post("/v1/auth/login", headers=H, json={"login": "SLY@example.com", "password": PW, "device": "Deck"})
    assert r.status_code == 200, r.text
    t = r.json()
    me = client.get("/v1/account", headers=auth(t["access_token"])).json()["account"]
    assert me["thieftag"] == "Sly" and me["country"] == "FO" and not me["email_verified"]
    r2 = client.post("/v1/auth/refresh", headers=H, json={"refresh_token": t["refresh_token"]})
    assert r2.status_code == 200
    t2 = r2.json()
    # the old access token died with the rotation; the new one works
    assert client.get("/v1/account", headers=auth(t["access_token"])).status_code == 401
    assert client.get("/v1/account", headers=auth(t2["access_token"])).status_code == 200
    # replaying the old refresh token ends the session
    r3 = client.post("/v1/auth/refresh", headers=H, json={"refresh_token": t["refresh_token"]})
    assert r3.json()["error"]["code"] == "refresh_reused"
    assert client.get("/v1/account", headers=auth(t2["access_token"])).status_code == 401
    assert client.post("/v1/auth/refresh", headers=H, json={"refresh_token": t2["refresh_token"]}).status_code == 401


def test_login_lockout(env):
    client, _ = env
    register(client)
    for _ in range(10):
        client.post("/v1/auth/login", headers=H, json={"login": "Sly", "password": "wrong password"})
    r = client.post("/v1/auth/login", headers=H, json={"login": "Sly", "password": PW})
    assert r.status_code == 429


def test_verify_wrong_code_counts_and_link(env):
    client, ctx = env
    out = register(client)
    code = last_code(ctx, "sly@example.com")
    wrong = "000000" if code != "000000" else "111111"
    r = client.post("/v1/auth/verify-email", headers=auth(out["access_token"]), json={"code": wrong})
    assert r.json()["error"]["attempts_left"] == 4
    r = client.post("/v1/auth/verify-email", headers=auth(out["access_token"]), json={"code": wrong})
    assert r.json()["error"]["attempts_left"] == 3
    # the link from the same mail works in a browser (no app key)
    link = last_link(ctx, "sly@example.com")
    r = client.get(f"/v1/auth/verify-email/link?token={link}")
    assert r.status_code == 200 and "verified" in r.text
    assert client.get("/v1/account", headers=auth(out["access_token"])).json()["account"]["email_verified"]
    assert client.get(f"/v1/auth/verify-email/link?token={link}").status_code == 400


def test_forgot_and_reset_with_code(env):
    client, ctx = env
    out = register(client)
    r = client.post("/v1/auth/forgot-password", headers=H, json={"email": "nobody@example.com"})
    assert r.status_code == 202  # same answer for unknown addresses
    r = client.post("/v1/auth/forgot-password", headers=H, json={"email": "Sly@Example.com"})
    assert r.status_code == 202
    code = last_code(ctx, "sly@example.com")
    r = client.post("/v1/auth/reset-password", headers=H, json={"email": "sly@example.com", "code": code, "new_password": "x"})
    assert r.json()["error"]["code"] == "weak_password"  # the code is still usable after that
    r = client.post("/v1/auth/reset-password", headers=H,
                    json={"email": "sly@example.com", "code": code, "new_password": "a brand new secret"})
    assert r.status_code == 200, r.text
    assert client.get("/v1/account", headers=auth(out["access_token"])).status_code == 401  # signed out everywhere
    assert client.post("/v1/auth/login", headers=H, json={"login": "Sly", "password": PW}).status_code == 401
    r = client.post("/v1/auth/login", headers=H, json={"login": "Sly", "password": "a brand new secret"})
    assert r.status_code == 200 and r.json()["account"]["email_verified"]


def test_reset_with_browser_link(env):
    client, ctx = env
    register(client)
    client.post("/v1/auth/forgot-password", headers=H, json={"email": "sly@example.com"})
    link = last_link(ctx, "sly@example.com")
    r = client.get(f"/v1/auth/reset-password/link?token={link}")
    assert r.status_code == 200 and "<form" in r.text and "Content-Security-Policy" in r.headers
    r = client.post("/v1/auth/reset-password/link", content=f"token={link}&password=newpassword1&password2=other",
                    headers={"Content-Type": "application/x-www-form-urlencoded"})
    assert r.status_code == 400 and "differ" in r.text
    r = client.post("/v1/auth/reset-password/link", content=f"token={link}&password=newpassword1&password2=newpassword1",
                    headers={"Content-Type": "application/x-www-form-urlencoded"})
    assert r.status_code == 200 and "changed" in r.text
    assert client.post("/v1/auth/login", headers=H, json={"login": "Sly", "password": "newpassword1"}).status_code == 200
    assert client.get(f"/v1/auth/reset-password/link?token={link}").status_code == 400


def test_profile_password_email_change(env):
    client, ctx = env
    out = verified_user(client, ctx)
    a = auth(out["access_token"])
    r = client.patch("/v1/account", headers=a, json={"country": "is", "thieftag": "SlyCooper"})
    assert r.json()["account"]["country"] == "IS" and r.json()["account"]["thieftag"] == "SlyCooper"
    r = client.post("/v1/account/password", headers=a, json={"current_password": "nope nope", "new_password": "x" * 12})
    assert r.status_code == 403
    r = client.post("/v1/account/password", headers=a, json={"current_password": PW, "new_password": "another secret"})
    assert r.status_code == 200
    r = client.post("/v1/account/email", headers=a, json={"new_email": "new@example.com", "password": "another secret"})
    assert r.status_code == 202
    r = client.post("/v1/account/email/confirm", headers=a, json={"code": last_code(ctx, "new@example.com")})
    assert r.json()["account"]["email"] == "new@example.com"
    assert any(m["To"] == "sly@example.com" and "changed" in m["Subject"] for m in ctx.mail.outbox)


# ---- saves ----

def save_body(data: bytes, **kw):
    return {"data_base64": base64.b64encode(data).decode(), "sha256": hashlib.sha256(data).hexdigest(),
            "summary": "Episode 3, 47%", "progress": {"percent": 47, "episode": 3}, "safehouse_version": "0.3.153",
            "platform": "linux", "client_saved_at": 1764000000, **kw}


def test_saves(env):
    client, ctx = env
    out = register(client)
    a = auth(out["access_token"])
    r = client.put("/v1/saves/sly2", headers=a, json=save_body(b"x"))
    assert r.json()["error"]["code"] == "email_unverified"
    client.post("/v1/auth/verify-email", headers=a, json={"code": last_code(ctx, "sly@example.com")})
    assert client.get("/v1/saves/sly2", headers=a).status_code == 404
    assert client.put("/v1/saves/sly9", headers=a, json=save_body(b"x")).status_code == 404
    r = client.put("/v1/saves/sly2", headers=a, json=save_body(b"\x00save-one", replace_revision=0))
    assert r.status_code == 200 and r.json()["save"]["revision"] == 1
    # a stale client must not overwrite: it gets the cloud save's summary to show
    r = client.put("/v1/saves/sly2", headers=a, json=save_body(b"other", replace_revision=0))
    assert r.status_code == 409 and r.json()["error"]["current"]["summary"] == "Episode 3, 47%"
    r = client.put("/v1/saves/sly2", headers=a, json=save_body(b"\x00save-two", replace_revision=1, summary="Ep 4"))
    assert r.json()["save"]["revision"] == 2
    r = client.get("/v1/saves/sly2/data", headers=a)
    assert r.content == b"\x00save-two" and r.headers["X-ShadowNet-Revision"] == "2"
    meta = client.get("/v1/saves", headers=a).json()
    assert [s["game"] for s in meta["saves"]] == ["sly2"] and meta["saves"][0]["progress"]["episode"] == 3
    bad = save_body(b"abc")
    bad["sha256"] = "0" * 64
    assert client.put("/v1/saves/sly1", headers=a, json=bad).json()["error"]["code"] == "checksum_mismatch"
    assert client.put("/v1/saves/sly1", headers=a, json=save_body(b"y" * 2000)).status_code == 413
    assert client.put("/v1/saves/sly1", headers=a, json=save_body(b"y", platform="Bad Platform")).status_code == 400
    assert client.delete("/v1/saves/sly2", headers=a).status_code == 204
    assert client.get("/v1/saves/sly2", headers=a).status_code == 404


# ---- leaderboards ----

def run(value, **kw):
    return {"value": value, "safehouse_version": "0.3.153", "platform": "linux", "debug_mode": False,
            "mods_active": False, **kw}


def test_speedrun_board(env):
    client, ctx = env
    a = auth(verified_user(client, ctx)["access_token"])
    b = auth(verified_user(client, ctx, "Carmelita", "c@example.com", "US")["access_token"])
    games = client.get("/v1/games", headers=H).json()["games"]
    sly2 = next(g for g in games if g["id"] == "sly2")
    assert {bd["id"] for bd in sly2["boards"]} >= {"sly2.any", "sly2.100"}
    hour = 3_600_000
    assert client.post("/v1/boards/sly2.any/entries", headers=a, json=run(2 * hour, debug_mode=True)).json()["error"]["code"] == "cheat_flags"
    assert client.post("/v1/boards/sly2.any/entries", headers=a, json=run(2 * hour, mods_active=True)).status_code == 422
    assert client.post("/v1/boards/sly2.any/entries", headers=a, json=run(60_000)).json()["error"]["code"] == "implausible"
    r = client.post("/v1/boards/sly2.any/entries", headers=a, json=run(2 * hour))
    assert r.status_code == 201 and r.json()["personal_best"]
    r = client.post("/v1/boards/sly2.any/entries", headers=a, json=run(3 * hour))
    assert not r.json()["personal_best"] and r.json()["best"]["value"] == 2 * hour
    client.post("/v1/boards/sly2.any/entries", headers=b, json=run(int(1.5 * hour), platform="windows",
                                                                    proof_url="https://youtu.be/x"))
    r = client.get("/v1/boards/sly2.any", headers=H).json()
    assert r["total"] == 2
    assert [(e["rank"], e["thieftag"], e["value"]) for e in r["entries"]] == [(1, "Carmelita", int(1.5 * hour)), (2, "Sly", 2 * hour)]
    assert r["entries"][1]["safehouse_version"] == "0.3.153" and r["entries"][0]["country"] == "US"
    assert client.get("/v1/boards/sly2.any?platform=linux", headers=H).json()["total"] == 1
    me = client.get("/v1/boards/sly2.any/me", headers=a).json()
    assert me["best"]["rank"] == 2
    assert client.post("/v1/boards/sly2.nope/entries", headers=a, json=run(2 * hour)).status_code == 404


def test_hackpack_boards(env):
    client, ctx = env
    a = auth(verified_user(client, ctx)["access_token"])
    r = client.post("/v1/boards/hackpack.AlterEgo.AlterEgoA/entries", headers=a, json=run(12345))
    assert r.status_code == 201 and r.json()["board"]["kind"] == "score"
    client.post("/v1/boards/hackpack.AlterEgo.AlterEgoA/entries", headers=a, json=run(99999))
    top = client.get("/v1/boards/hackpack.AlterEgo.AlterEgoA", headers=H).json()
    assert top["entries"][0]["value"] == 99999 and top["total"] == 1
    assert client.post("/v1/boards/hackpack.AlterEgo.AlterEgoA/entries", headers=a, json=run(10**9)).status_code == 422
    assert client.post("/v1/boards/hackpack.Pong.Stage1/entries", headers=a, json=run(5)).status_code == 404
    for i in range(30):
        client.post(f"/v1/boards/hackpack.SparkRunner.S{i}/entries", headers=a, json=run(5))
    n = len([b for b in client.get("/v1/boards?game=hackpack", headers=H).json()["boards"] if ".SparkRunner." in b["id"]])
    assert n == 24


def test_admin(env):
    client, ctx = env
    user = verified_user(client, ctx)
    u = auth(user["access_token"])
    boss = auth(make_admin(client, ctx)["access_token"])
    assert client.get("/v1/admin/accounts", headers=u).status_code == 403
    client.post("/v1/boards/sly1.any/entries", headers=u, json=run(3_600_000))
    accts = client.get("/v1/admin/accounts?q=sly", headers=boss).json()
    assert accts["total"] == 1
    uid = accts["accounts"][0]["id"]
    detail = client.get(f"/v1/admin/accounts/{uid}", headers=boss).json()
    assert detail["entries"][0]["board_id"] == "sly1.any"
    eid = detail["entries"][0]["id"]
    r = client.post(f"/v1/admin/accounts/{uid}/ban", headers=boss, json={"reason": "cheating", "days": 7})
    assert r.json()["account"]["banned"]
    assert client.get("/v1/account", headers=u).status_code == 401  # signed out
    r = client.post("/v1/auth/login", headers=H, json={"login": "Sly", "password": PW})
    assert r.status_code == 403 and r.json()["error"]["reason"] == "cheating"
    assert client.get("/v1/boards/sly1.any", headers=H).json()["total"] == 0  # hidden while banned
    client.post(f"/v1/admin/accounts/{uid}/unban", headers=boss)
    assert client.get("/v1/boards/sly1.any", headers=H).json()["total"] == 1
    assert client.delete(f"/v1/admin/entries/{eid}", headers=boss).status_code == 204
    assert client.get("/v1/boards/sly1.any", headers=H).json()["total"] == 0
    r = client.put(f"/v1/admin/accounts/{uid}/email", headers=boss, json={"email": "fixed@example.com"})
    assert r.json()["account"]["email"] == "fixed@example.com"
    r = client.put("/v1/admin/boards/sly2.glitchless", headers=boss,
                   json={"game": "sly2", "kind": "speedrun", "title": "Glitchless", "min_value": 3_600_000,
                         "max_value": 360_000_000})
    assert r.status_code == 200
    assert client.put("/v1/admin/boards/sly2.any", headers=boss,
                      json={"game": "sly2", "kind": "speedrun", "title": "Any%", "min_value": 7_200_000,
                            "max_value": 360_000_000}).status_code == 200
    u2 = auth(client.post("/v1/auth/login", headers=H, json={"login": "Sly", "password": PW}).json()["access_token"])
    assert client.post("/v1/boards/sly2.any/entries", headers=u2, json=run(3_600_000)).status_code == 422
    assert client.delete("/v1/admin/boards/sly2.glitchless", headers=boss).status_code == 204
    assert client.get("/v1/boards/sly2.glitchless", headers=H).status_code == 404
    bossid = client.get("/v1/account", headers=boss).json()["account"]["id"]
    assert client.post(f"/v1/admin/accounts/{bossid}/ban", headers=boss, json={"reason": "x"}).status_code == 409
    actions = [e["action"] for e in client.get("/v1/admin/audit", headers=boss).json()["audit"]]
    assert {"ban", "unban", "delete_entry", "set_email", "put_board", "delete_board"} <= set(actions)


def test_delete_account_and_export(env):
    client, ctx = env
    out = verified_user(client, ctx)
    a = auth(out["access_token"])
    client.put("/v1/saves/sly3", headers=a, json=save_body(b"data"))
    client.post("/v1/boards/sly3.any/entries", headers=a, json=run(7_200_000))
    ex = client.get("/v1/account/export", headers=a).json()
    assert ex["account"]["thieftag"] == "Sly" and "password_hash" not in ex["account"]
    assert ex["saves"][0]["game"] == "sly3" and ex["leaderboard_entries"][0]["board_id"] == "sly3.any"
    assert client.post("/v1/account/delete", headers=a, json={"password": "wrong one"}).status_code == 403
    assert client.post("/v1/account/delete", headers=a, json={"password": PW}).status_code == 204
    with ctx.db.tx() as c:
        for t in ("accounts", "saves", "entries", "sessions"):
            assert c.execute(text(f"SELECT COUNT(*) FROM {t}")).scalar() == 0, t


def test_cleanup_and_cli(env, monkeypatch, capsys):
    client, ctx = env
    register(client, "Old", "old@example.com")
    with ctx.db.tx() as c:
        c.execute(text("UPDATE accounts SET created_at = 0"))
    assert cleanup(ctx.db, ctx.settings)["unverified_accounts"] == 1
    monkeypatch.setenv("SHADOWNET_ADMIN_PASSWORD", "an admin password")
    assert cli.main(["create-admin", "--thieftag", "Admin1", "--email", "a@example.com", "--country", "FO"]) == 0
    assert "a@example.com" not in capsys.readouterr().out
    r = client.post("/v1/auth/login", headers=H, json={"login": "Admin1", "password": "an admin password"})
    acct = r.json()["account"]
    assert acct["role"] == "admin" and acct["email_verified"] and acct["country"] == "FO"
    with ctx.db.tx() as c:
        h = c.execute(text("SELECT password_hash FROM accounts WHERE thieftag = 'Admin1'")).scalar()
    assert h.startswith("$argon2id$")
    assert cli.main(["create-admin", "--thieftag", "Admin1", "--email", "a@example.com", "--country", "FO"]) == 1


# ---- trophies ----

def trophy_body(*pairs, platform="linux"):
    return {"trophies": [{"id": i, "unlocked_at": t} for i, t in pairs], "safehouse_version": "0.3.153",
            "platform": platform}


def test_trophies_union_merge(env):
    client, ctx = env
    out = register(client)   # (signed in is enough: no verified email needed for trophies)
    a = auth(out["access_token"])
    assert client.get("/v1/trophies/hackpack", headers=H).status_code == 401
    r = client.get("/v1/trophies/hackpack", headers=a)
    assert r.status_code == 200 and r.json() == {"game": "hackpack", "count": 15, "trophies": []}
    t0 = 1_790_000_000
    # device 1 uploads two trophies
    r = client.put("/v1/trophies/hackpack", headers=a, json=trophy_body((3, t0 + 50), (14, t0 + 100)))
    assert r.status_code == 200, r.text
    assert [(x["id"], x["unlocked_at"]) for x in r.json()["trophies"]] == [(3, t0 + 50), (14, t0 + 100)]
    # device 2 (offline for a while) earned 3 earlier and 7 too: union, earliest time kept, nothing lost
    r = client.put("/v1/trophies/hackpack", headers=a,
                   json=trophy_body((3, t0 + 10), (7, t0 + 20), (7, t0 + 5), platform="windows"))
    got = {x["id"]: x for x in r.json()["trophies"]}
    assert {i: x["unlocked_at"] for i, x in got.items()} == {3: t0 + 10, 7: t0 + 5, 14: t0 + 100}
    assert got[3]["platform"] == "windows" and got[14]["platform"] == "linux"
    # a later time never replaces an earlier one; an empty upload changes nothing (and still answers the set)
    client.put("/v1/trophies/hackpack", headers=a, json=trophy_body((3, t0 + 999)))
    r = client.put("/v1/trophies/hackpack", headers=a, json=trophy_body())
    assert {x["id"]: x["unlocked_at"] for x in r.json()["trophies"]} == {3: t0 + 10, 7: t0 + 5, 14: t0 + 100}
    # the games are separate; GET /v1/trophies lists every trophy game
    client.put("/v1/trophies/sly4", headers=a, json=trophy_body((0, t0 + 1)))
    all_ = client.get("/v1/trophies", headers=a).json()["games"]
    assert [(g["game"], g["count"], len(g["trophies"])) for g in all_] == [("hackpack", 15, 3), ("sly4", 50, 1)]
    # /v1/games advertises the set sizes
    gl = {g["id"]: g for g in client.get("/v1/games", headers=H).json()["games"]}
    assert gl["hackpack"]["trophies"] == 15 and gl["sly4"]["trophies"] == 50 and "trophies" not in gl["sly2"]
    # another account sees none of it
    other = auth(register(client, "Bentley", "bentley@example.com")["access_token"])
    assert client.get("/v1/trophies/hackpack", headers=other).json()["trophies"] == []


def test_trophies_validation(env):
    client, ctx = env
    a = auth(register(client)["access_token"])
    t0 = 1_790_000_000
    assert client.put("/v1/trophies/sly2", headers=a, json=trophy_body((1, t0))).json()["error"]["code"] == "unknown_game"
    r = client.put("/v1/trophies/hackpack", headers=a, json=trophy_body((15, t0)))
    assert r.status_code == 400 and r.json()["error"]["fields"][0]["field"] == "trophies.0.id"
    assert client.put("/v1/trophies/hackpack", headers=a, json=trophy_body((-1, t0))).status_code == 400
    assert client.put("/v1/trophies/hackpack", headers=a, json=trophy_body((1, t0), platform="Bad Platform")).status_code == 400
    # an implausible clock (before 2026 / days in the future) is stored as the upload time
    r = client.put("/v1/trophies/sly4", headers=a, json=trophy_body((1, 1000), (2, 4_000_000_000)))
    times = [x["unlocked_at"] for x in r.json()["trophies"]]
    assert all(abs(tm - int(__import__("time").time())) < 60 for tm in times)


def test_trophies_export_and_delete(env):
    client, ctx = env
    a = auth(register(client)["access_token"])
    client.put("/v1/trophies/hackpack", headers=a, json=trophy_body((2, 1_790_000_000)))
    ex = client.get("/v1/account/export", headers=a).json()
    assert ex["trophies"][0]["game"] == "hackpack" and ex["trophies"][0]["trophy_id"] == 2
    assert client.post("/v1/account/delete", headers=a, json={"password": PW}).status_code == 204
    with ctx.db.tx() as c:
        assert c.execute(text("SELECT COUNT(*) FROM trophies")).scalar() == 0
