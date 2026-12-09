"""Leaderboards: speedrun boards for every game and Bentley's Hackpack's per-stage score boards."""

from __future__ import annotations

import json
import re
from typing import Any

from fastapi import APIRouter, Depends, Query
from pydantic import BaseModel, Field
from sqlalchemy import text
from sqlalchemy.engine import Connection

from . import games
from .countries import flag_emoji
from .db import now
from .deps import (ApiError, Auth, Ctx, audit, check_platform, check_version, ctx, rate_limit, require_app_key, small_json,
                   verified)

router = APIRouter(prefix="/v1", dependencies=[Depends(require_app_key)])

HACKPACK_RE = re.compile(r"^hackpack\.(" + "|".join(games.HACKPACK_ARCADES) + r")\.([A-Za-z0-9_]{1,40})$")
BOARD_COLS = "id, game, kind, title, min_value, max_value, active, auto_created, created_at"


def board_json(row: Any) -> dict[str, Any]:
    return {
        "id": row.id,
        "game": row.game,
        "kind": row.kind,  # speedrun: value = milliseconds, lower is better; score: higher is better
        "title": row.title,
        "order": "asc" if row.kind == "speedrun" else "desc",
        "min_value": row.min_value,
        "max_value": row.max_value,
        "active": bool(row.active),
    }


def get_board(c: Connection, bid: str) -> Any:
    return c.execute(text(f"SELECT {BOARD_COLS} FROM boards WHERE id = :id"), {"id": bid}).first()


@router.get("/games")
def list_games(x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        rows = c.execute(text(f"SELECT {BOARD_COLS} FROM boards WHERE active = 1 ORDER BY game, id")).all()
    out = []
    for gid, name in games.GAMES.items():
        g: dict[str, Any] = {"id": gid, "name": name, "boards": [board_json(r) for r in rows if r.game == gid]}
        if gid == "hackpack":
            g["arcades"] = [{"id": k, "name": v} for k, v in games.HACKPACK_ARCADES.items()]
        if gid in games.TROPHY_GAMES:
            g["trophies"] = games.TROPHY_GAMES[gid]
        out.append(g)
    return {"games": out, "platforms": list(games.PLATFORMS), "save_max_bytes": x.settings.save_max_bytes}


@router.get("/boards")
def list_boards(game: str | None = None, x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        if game:
            rows = c.execute(text(f"SELECT {BOARD_COLS} FROM boards WHERE active = 1 AND game = :g ORDER BY id"),
                             {"g": game}).all()
        else:
            rows = c.execute(text(f"SELECT {BOARD_COLS} FROM boards WHERE active = 1 ORDER BY game, id")).all()
    return {"boards": [board_json(r) for r in rows]}


def ranked_sql(board: Any, extra_where: str) -> str:
    """Each account's best entry on the board (ties: the earlier run wins), ranked."""
    order = "ASC" if board.kind == "speedrun" else "DESC"
    return (
        "SELECT * FROM ("
        f" SELECT b.*, RANK() OVER (ORDER BY b.value {order}) AS rnk FROM ("
        "  SELECT e.id, e.account_id, e.value, e.safehouse_version, e.platform, e.proof_url, e.created_at,"
        "   a.thieftag, a.country,"
        f"   ROW_NUMBER() OVER (PARTITION BY e.account_id ORDER BY e.value {order}, e.created_at ASC, e.id ASC) AS rn"
        "  FROM entries e JOIN accounts a ON a.id = e.account_id"
        f"  WHERE e.board_id = :bid AND a.banned = 0 {extra_where}"
        " ) b WHERE b.rn = 1"
        f") r"
    )


def entry_json(r: Any) -> dict[str, Any]:
    return {
        "rank": r.rnk,
        "entry_id": r.id,
        "thieftag": r.thieftag,
        "country": r.country,
        "flag": flag_emoji(r.country),
        "value": r.value,
        "safehouse_version": r.safehouse_version,
        "platform": r.platform,
        "proof_url": r.proof_url,
        "created_at": r.created_at,
    }


def filters(platform: str | None, version: str | None) -> tuple[str, dict[str, Any]]:
    where, params = "", {}
    if platform:
        where += " AND e.platform = :pf"
        params["pf"] = platform
    if version:
        where += " AND e.safehouse_version = :ver"
        params["ver"] = version
    return where, params


@router.get("/boards/{bid}")
def board_entries(bid: str, offset: int = Query(0, ge=0, le=100000), limit: int = Query(50, ge=1, le=100),
                  platform: str | None = Query(None, max_length=24), version: str | None = Query(None, max_length=40),
                  x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        board = get_board(c, bid)
        if not board or not board.active:
            raise ApiError(404, "unknown_board", "No such leaderboard.")
        where, params = filters(platform, version)
        params["bid"] = bid
        sql = ranked_sql(board, where)
        total = c.execute(text(f"SELECT COUNT(*) FROM ({sql}) t"), params).scalar()
        rows = c.execute(text(f"{sql} ORDER BY r.rnk, r.created_at, r.id LIMIT :lim OFFSET :off"),
                         {**params, "lim": limit, "off": offset}).all()
    return {"board": board_json(board), "total": total, "offset": offset, "entries": [entry_json(r) for r in rows]}


@router.get("/boards/{bid}/me")
def board_me(bid: str, a: Auth = Depends(verified), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        board = get_board(c, bid)
        if not board or not board.active:
            raise ApiError(404, "unknown_board", "No such leaderboard.")
        row = c.execute(text(f"{ranked_sql(board, '')} WHERE r.account_id = :me"), {"bid": bid, "me": a.account_id}).first()
    return {"board": board_json(board), "best": entry_json(row) if row else None}


class EntryIn(BaseModel):
    value: int = Field(description="speedrun: time in milliseconds; score: points")
    safehouse_version: str
    platform: str
    debug_mode: bool
    mods_active: bool
    mods: list[str] = Field(default_factory=list, max_length=64)
    proof_url: str | None = Field(default=None, max_length=300)
    details: dict[str, Any] = Field(default_factory=dict, description="Optional client facts (<= 2 KiB JSON), e.g. splits")


def create_hackpack_board(c: Connection, bid: str) -> Any:
    m = HACKPACK_RE.match(bid)
    if not m:
        return None
    arcade, stage = m.group(1), m.group(2)
    n = c.execute(text("SELECT COUNT(*) FROM boards WHERE id LIKE :p"), {"p": f"hackpack.{arcade}.%"}).scalar()
    if n >= games.HACKPACK_MAX_STAGES_PER_ARCADE:
        return None
    c.execute(text("INSERT INTO boards (id, game, kind, title, min_value, max_value, active, auto_created, created_at)"
                   " VALUES (:id, 'hackpack', 'score', :t, 0, :mx, 1, 1, :n)"),
              {"id": bid, "t": f"{games.HACKPACK_ARCADES[arcade]}: {stage}", "mx": games.HACKPACK_DEFAULT_MAX_SCORE,
               "n": now()})
    return get_board(c, bid)


@router.post("/boards/{bid}/entries", status_code=201)
def submit(bid: str, body: EntryIn, a: Auth = Depends(verified), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    if body.debug_mode or body.mods_active or body.mods:
        raise ApiError(422, "cheat_flags", "Runs with Debug mode or mods active cannot be submitted.")
    version, platform = check_version(body.safehouse_version), check_platform(body.platform)
    if body.proof_url and not re.match(r"^https://[^\s<>\"']+$", body.proof_url):
        raise ApiError(400, "invalid_proof_url", "proof_url must be an https:// link.")
    flags = small_json({"mods": body.mods, "details": body.details}, 2048, "details")
    with x.db.tx() as c:
        rate_limit(c, f"submit:acct:{a.account_id}", 120, 3600)
        board = get_board(c, bid) or create_hackpack_board(c, bid)
    if not board or not board.active:
        raise ApiError(404, "unknown_board", "No such leaderboard.")
    if not board.min_value <= body.value <= board.max_value:
        with x.db.tx() as c:
            audit(c, a.account_id, "implausible_submission", f"board:{bid}", {"value": body.value})
        raise ApiError(422, "implausible", "This result is outside what the board accepts.")
    with x.db.tx() as c:
        before = c.execute(text(f"{ranked_sql(board, '')} WHERE r.account_id = :me"),
                           {"bid": bid, "me": a.account_id}).first()
        eid = c.execute(text("INSERT INTO entries (board_id, account_id, value, safehouse_version, platform, debug_mode,"
                             " mods_active, client_flags, proof_url, created_at) VALUES (:b, :a, :v, :ver, :pf, 0, 0,"
                             " :fl, :pu, :t) RETURNING id"),
                        {"b": bid, "a": a.account_id, "v": body.value, "ver": version, "pf": platform, "fl": flags,
                         "pu": body.proof_url, "t": now()}).scalar()
        best = c.execute(text(f"{ranked_sql(board, '')} WHERE r.account_id = :me"),
                         {"bid": bid, "me": a.account_id}).first()
    return {"entry_id": eid, "personal_best": best.id == eid, "previous_best": before.value if before else None,
            "best": entry_json(best), "board": board_json(board)}


def flags_json(s: str) -> Any:
    try:
        return json.loads(s)
    except ValueError:
        return {}
