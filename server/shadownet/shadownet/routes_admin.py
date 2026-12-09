"""Admin tools: view accounts, ban / unban, change an account's email, moderate leaderboards. Every action is audited."""

from __future__ import annotations

import json
import re
from typing import Any

from fastapi import APIRouter, Depends, Query
from pydantic import BaseModel, Field
from sqlalchemy import text

from . import games
from .db import now
from .deps import ApiError, Auth, Ctx, account_json, admin, audit, check_email, ctx, require_app_key
from .routes_boards import BOARD_COLS, board_json, get_board

router = APIRouter(prefix="/v1/admin", dependencies=[Depends(require_app_key)])

ADMIN_COLS = ("id, thieftag, email, email_verified, country, role, created_at, updated_at, last_login_at, banned,"
              " ban_reason, banned_until")


def admin_account_json(r: Any) -> dict[str, Any]:
    d = account_json(r)
    d.update(updated_at=r.updated_at, last_login_at=r.last_login_at, banned=bool(r.banned), ban_reason=r.ban_reason,
             banned_until=r.banned_until)
    return d


@router.get("/accounts")
def accounts(q: str | None = Query(None, max_length=320), offset: int = Query(0, ge=0), limit: int = Query(50, ge=1, le=200),
             banned: bool | None = None, a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    where, params = "WHERE 1 = 1", {"lim": limit, "off": offset}
    if q:
        where += " AND (thieftag_lower LIKE :q OR email_lower LIKE :q)"
        params["q"] = "%" + q.lower().replace("\\", "").replace("%", "").replace("_", "\\_") + "%"
        where = where.replace("LIKE :q", "LIKE :q ESCAPE '\\'")
    if banned is not None:
        where += " AND banned = :b"
        params["b"] = 1 if banned else 0
    with x.db.tx() as c:
        total = c.execute(text(f"SELECT COUNT(*) FROM accounts {where}"), params).scalar()
        rows = c.execute(text(f"SELECT {ADMIN_COLS} FROM accounts {where} ORDER BY id LIMIT :lim OFFSET :off"),
                         params).all()
    return {"total": total, "accounts": [admin_account_json(r) for r in rows]}


@router.get("/accounts/{aid}")
def account(aid: int, a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        r = c.execute(text(f"SELECT {ADMIN_COLS} FROM accounts WHERE id = :id"), {"id": aid}).first()
        if not r:
            raise ApiError(404, "unknown_account", "No such account.")
        sessions = c.execute(text("SELECT id, device, created_at, last_used_at FROM sessions WHERE account_id = :a"
                                  " ORDER BY last_used_at DESC"), {"a": aid}).mappings().all()
        saves = c.execute(text("SELECT game, revision, size, summary, safehouse_version, platform, uploaded_at"
                               " FROM saves WHERE account_id = :a"), {"a": aid}).mappings().all()
        entries = c.execute(text("SELECT id, board_id, value, safehouse_version, platform, client_flags, proof_url,"
                                 " created_at FROM entries WHERE account_id = :a ORDER BY created_at DESC LIMIT 200"),
                            {"a": aid}).mappings().all()
    ents = []
    for e in entries:
        d = dict(e)
        d["client_flags"] = json.loads(d["client_flags"] or "{}")
        ents.append(d)
    return {"account": admin_account_json(r), "sessions": [dict(s) for s in sessions], "saves": [dict(s) for s in saves],
            "entries": ents}


class BanIn(BaseModel):
    reason: str = Field(max_length=300)
    days: int | None = Field(default=None, ge=1, le=36500, description="omitted: permanent")


@router.post("/accounts/{aid}/ban")
def ban(aid: int, body: BanIn, a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        r = c.execute(text("SELECT id, role FROM accounts WHERE id = :id"), {"id": aid}).first()
        if not r:
            raise ApiError(404, "unknown_account", "No such account.")
        if r.role == "admin":
            raise ApiError(409, "cannot_ban_admin", "Admins cannot be banned.")
        until = now() + body.days * 86400 if body.days else None
        c.execute(text("UPDATE accounts SET banned = 1, ban_reason = :r, banned_until = :u, updated_at = :t WHERE id = :id"),
                  {"r": body.reason, "u": until, "t": now(), "id": aid})
        c.execute(text("DELETE FROM sessions WHERE account_id = :a"), {"a": aid})  # signed out everywhere
        audit(c, a.account_id, "ban", f"account:{aid}", {"reason": body.reason, "until": until})
        r = c.execute(text(f"SELECT {ADMIN_COLS} FROM accounts WHERE id = :id"), {"id": aid}).first()
    return {"account": admin_account_json(r)}


@router.post("/accounts/{aid}/unban")
def unban(aid: int, a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        n = c.execute(text("UPDATE accounts SET banned = 0, ban_reason = NULL, banned_until = NULL, updated_at = :t"
                           " WHERE id = :id"), {"t": now(), "id": aid}).rowcount
        if not n:
            raise ApiError(404, "unknown_account", "No such account.")
        audit(c, a.account_id, "unban", f"account:{aid}")
        r = c.execute(text(f"SELECT {ADMIN_COLS} FROM accounts WHERE id = :id"), {"id": aid}).first()
    return {"account": admin_account_json(r)}


class AdminEmailIn(BaseModel):
    email: str = Field(max_length=320)
    verified: bool = True


@router.put("/accounts/{aid}/email")
def set_email(aid: int, body: AdminEmailIn, a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    email = check_email(body.email)
    with x.db.tx() as c:
        if c.execute(text("SELECT 1 FROM accounts WHERE email_lower = :e AND id <> :id"),
                     {"e": email.lower(), "id": aid}).first():
            raise ApiError(409, "email_taken", "Another account uses that address.")
        n = c.execute(text("UPDATE accounts SET email = :e, email_lower = :el, email_verified = :v, updated_at = :t"
                           " WHERE id = :id"),
                      {"e": email, "el": email.lower(), "v": 1 if body.verified else 0, "t": now(), "id": aid}).rowcount
        if not n:
            raise ApiError(404, "unknown_account", "No such account.")
        c.execute(text("DELETE FROM email_tokens WHERE account_id = :a"), {"a": aid})
        audit(c, a.account_id, "set_email", f"account:{aid}")
        r = c.execute(text(f"SELECT {ADMIN_COLS} FROM accounts WHERE id = :id"), {"id": aid}).first()
    return {"account": admin_account_json(r)}


@router.delete("/entries/{eid}", status_code=204)
def delete_entry(eid: int, a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> None:
    with x.db.tx() as c:
        r = c.execute(text("SELECT board_id, account_id, value FROM entries WHERE id = :id"), {"id": eid}).first()
        if not r:
            raise ApiError(404, "unknown_entry", "No such entry.")
        c.execute(text("DELETE FROM entries WHERE id = :id"), {"id": eid})
        audit(c, a.account_id, "delete_entry", f"entry:{eid}",
              {"board": r.board_id, "account": r.account_id, "value": r.value})


@router.delete("/boards/{bid}/entries")
def clear_board(bid: str, account_id: int | None = None, a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    """Deletes every entry of the board, or only one account's entries (?account_id=)."""
    with x.db.tx() as c:
        if not get_board(c, bid):
            raise ApiError(404, "unknown_board", "No such leaderboard.")
        if account_id is None:
            n = c.execute(text("DELETE FROM entries WHERE board_id = :b"), {"b": bid}).rowcount
        else:
            n = c.execute(text("DELETE FROM entries WHERE board_id = :b AND account_id = :a"),
                          {"b": bid, "a": account_id}).rowcount
        audit(c, a.account_id, "clear_board", f"board:{bid}", {"account": account_id, "deleted": n})
    return {"deleted": n}


@router.delete("/boards/{bid}", status_code=204)
def delete_board(bid: str, a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> None:
    """Deletes the board and all its entries. (A Hackpack stage board comes back on the next valid score; to close
    one for good, PUT it with active=false.)"""
    with x.db.tx() as c:
        if not c.execute(text("DELETE FROM boards WHERE id = :b"), {"b": bid}).rowcount:
            raise ApiError(404, "unknown_board", "No such leaderboard.")
        audit(c, a.account_id, "delete_board", f"board:{bid}")


class BoardIn(BaseModel):
    game: str
    kind: str = Field(pattern="^(speedrun|score)$")
    title: str = Field(min_length=1, max_length=80)
    min_value: int = Field(ge=0)
    max_value: int = Field(ge=0)
    active: bool = True


@router.get("/boards")
def all_boards(a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        rows = c.execute(text(f"SELECT {BOARD_COLS} FROM boards ORDER BY game, id")).all()
    return {"boards": [board_json(r) for r in rows]}


@router.put("/boards/{bid}")
def put_board(bid: str, body: BoardIn, a: Auth = Depends(admin), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    """Creates or updates a board (title, plausibility limits, active)."""
    if not re.match(r"^[a-z0-9]+(\.[A-Za-z0-9_%-]{1,40}){1,2}$", bid):
        raise ApiError(400, "invalid_board_id", "Board ids look like sly2.any or hackpack.AlterEgo.AlterEgoA.")
    if body.game not in games.GAMES:
        raise ApiError(400, "unknown_game", "Unknown game.")
    if body.min_value > body.max_value:
        raise ApiError(400, "invalid_limits", "min_value > max_value.")
    p = {"id": bid, "g": body.game, "k": body.kind, "t": body.title, "lo": body.min_value, "hi": body.max_value,
         "ac": 1 if body.active else 0, "n": now()}
    with x.db.tx() as c:
        if get_board(c, bid):
            c.execute(text("UPDATE boards SET game = :g, kind = :k, title = :t, min_value = :lo, max_value = :hi,"
                           " active = :ac WHERE id = :id"), p)
        else:
            c.execute(text("INSERT INTO boards (id, game, kind, title, min_value, max_value, active, auto_created,"
                           " created_at) VALUES (:id, :g, :k, :t, :lo, :hi, :ac, 0, :n)"), p)
        audit(c, a.account_id, "put_board", f"board:{bid}", body.model_dump())
        return {"board": board_json(get_board(c, bid))}


@router.get("/audit")
def audit_log(offset: int = Query(0, ge=0), limit: int = Query(100, ge=1, le=500), a: Auth = Depends(admin),
              x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        rows = c.execute(text("SELECT id, at, actor_id, action, target, detail FROM audit_log ORDER BY id DESC"
                              " LIMIT :l OFFSET :o"), {"l": limit, "o": offset}).mappings().all()
    return {"audit": [dict(r) for r in rows]}
