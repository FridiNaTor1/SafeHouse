"""Trophies: the account's earned trophies per game (Bentley's Hackpack, Sly 4).

The set only grows: a PUT is merged into what the server has (union by trophy id, the earliest unlock time kept), so
clients on several devices can upload in any order, repeat an upload after a lost answer, or upload while another
device does, and no earned trophy is ever lost. Trophies are cosmetic: Debug mode and mods do not matter here (unlike
leaderboard entries), and a signed-in account is enough (no verified email needed).
"""

from __future__ import annotations

from typing import Any

from fastapi import APIRouter, Depends
from pydantic import BaseModel, Field
from sqlalchemy import text
from sqlalchemy.engine import Connection

from . import games
from .db import now
from .deps import ApiError, Auth, Ctx, check_platform, check_version, ctx, current, rate_limit, require_app_key

router = APIRouter(prefix="/v1/trophies", dependencies=[Depends(require_app_key)])


def trophy_game_or_404(game: str) -> int:
    if game not in games.TROPHY_GAMES:
        raise ApiError(404, "unknown_game", f"No trophies for that game; one of {', '.join(games.TROPHY_GAMES)}.")
    return games.TROPHY_GAMES[game]


def game_json(c: Connection, account_id: int, game: str) -> dict[str, Any]:
    rows = c.execute(text("SELECT trophy_id, unlocked_at, platform FROM trophies WHERE account_id = :a AND game = :g"
                          " ORDER BY trophy_id"), {"a": account_id, "g": game}).all()
    return {"game": game, "count": games.TROPHY_GAMES[game],
            "trophies": [{"id": r.trophy_id, "unlocked_at": r.unlocked_at, "platform": r.platform} for r in rows]}


@router.get("")
def list_trophies(a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    """Every game's set (the launcher's Trophies tab)."""
    with x.db.tx() as c:
        return {"games": [game_json(c, a.account_id, g) for g in games.TROPHY_GAMES]}


@router.get("/{game}")
def get_trophies(game: str, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    trophy_game_or_404(game)
    with x.db.tx() as c:
        return game_json(c, a.account_id, game)


class TrophyIn(BaseModel):
    id: int = Field(ge=0, le=255)
    unlocked_at: int = Field(description="UNIX seconds of the unlock on the client")


class TrophiesIn(BaseModel):
    trophies: list[TrophyIn] = Field(max_length=256)
    safehouse_version: str
    platform: str


@router.put("/{game}")
def put_trophies(game: str, body: TrophiesIn, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    """Merges the client's set into the account's (union; per trophy the earlier time) and returns the merged set."""
    count = trophy_game_or_404(game)
    version, platform = check_version(body.safehouse_version), check_platform(body.platform)
    t = now()
    fields = [{"field": f"trophies.{i}.id", "problem": f"not a trophy id of {game} (0..{count - 1})"}
              for i, tr in enumerate(body.trophies) if tr.id >= count]
    if fields:
        raise ApiError(400, "invalid_request", "Unknown trophy id.", {"fields": fields})
    # per id the earliest time the client sent; a time before SafeHouse existed or in the future becomes "now" (a
    # clock that was wrong when the trophy was earned must not make it look older than any real one)
    incoming: dict[int, int] = {}
    for tr in body.trophies:
        at = tr.unlocked_at if games.TROPHY_MIN_TIME <= tr.unlocked_at <= t + 86400 else t
        at = min(at, t)
        incoming[tr.id] = min(at, incoming.get(tr.id, at))
    with x.db.tx() as c:
        rate_limit(c, f"trophyput:acct:{a.account_id}", 240, 3600)
        have = {r.trophy_id: r.unlocked_at for r in c.execute(
            text("SELECT trophy_id, unlocked_at FROM trophies WHERE account_id = :a AND game = :g"),
            {"a": a.account_id, "g": game}).all()}
        for tid, at in sorted(incoming.items()):
            p = {"a": a.account_id, "g": game, "i": tid, "at": at, "pl": platform, "v": version, "t": t}
            if tid not in have:
                # (a concurrent PUT may insert the same row first: then the update below takes the earlier time)
                n = c.execute(text("INSERT INTO trophies (account_id, game, trophy_id, unlocked_at, platform,"
                                   " safehouse_version, synced_at) SELECT :a, :g, :i, :at, :pl, :v, :t WHERE NOT EXISTS"
                                   " (SELECT 1 FROM trophies WHERE account_id = :a AND game = :g AND trophy_id = :i)"),
                              p).rowcount
                if n == 1:
                    continue
            c.execute(text("UPDATE trophies SET unlocked_at = :at, platform = :pl, safehouse_version = :v, synced_at = :t"
                           " WHERE account_id = :a AND game = :g AND trophy_id = :i AND unlocked_at > :at"), p)
        return game_json(c, a.account_id, game)
