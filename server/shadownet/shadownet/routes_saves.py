"""Cross-Saves: one cloud save per game per account."""

from __future__ import annotations

import base64
import binascii
import hashlib
import json
from typing import Any

from fastapi import APIRouter, Depends, Response
from pydantic import BaseModel, Field
from sqlalchemy import text

from . import games
from .db import now
from .deps import (ApiError, Auth, Ctx, check_platform, check_version, ctx, current, rate_limit, require_app_key,
                   small_json, verified)

router = APIRouter(prefix="/v1/saves", dependencies=[Depends(require_app_key)])

META_COLS = ("game, revision, size, sha256, summary, progress, safehouse_version, platform, client_saved_at,"
             " uploaded_at")


def game_or_404(game: str) -> str:
    if game not in games.GAMES:
        raise ApiError(404, "unknown_game", f"Unknown game; one of {', '.join(games.GAMES)}.")
    return game


def meta_json(row: Any) -> dict[str, Any]:
    return {
        "game": row.game,
        "revision": row.revision,
        "size": row.size,
        "sha256": row.sha256,
        "summary": row.summary,
        "progress": json.loads(row.progress),
        "safehouse_version": row.safehouse_version,
        "platform": row.platform,
        "client_saved_at": row.client_saved_at,
        "uploaded_at": row.uploaded_at,
    }


@router.get("")
def list_saves(a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        rows = c.execute(text(f"SELECT {META_COLS} FROM saves WHERE account_id = :a ORDER BY game"),
                         {"a": a.account_id}).all()
    return {"saves": [meta_json(r) for r in rows], "max_bytes": x.settings.save_max_bytes}


@router.get("/{game}")
def get_save_meta(game: str, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    game_or_404(game)
    with x.db.tx() as c:
        row = c.execute(text(f"SELECT {META_COLS} FROM saves WHERE account_id = :a AND game = :g"),
                        {"a": a.account_id, "g": game}).first()
    if not row:
        raise ApiError(404, "no_save", "No cloud save for this game.")
    return {"save": meta_json(row)}


@router.get("/{game}/data")
def get_save_data(game: str, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> Response:
    game_or_404(game)
    with x.db.tx() as c:
        row = c.execute(text("SELECT data, revision, sha256 FROM saves WHERE account_id = :a AND game = :g"),
                        {"a": a.account_id, "g": game}).first()
    if not row:
        raise ApiError(404, "no_save", "No cloud save for this game.")
    return Response(bytes(row.data), media_type="application/octet-stream",
                    headers={"X-ShadowNet-Revision": str(row.revision), "X-ShadowNet-SHA256": row.sha256,
                             "Cache-Control": "no-store"})


class SaveIn(BaseModel):
    data_base64: str
    sha256: str = Field(min_length=64, max_length=64)
    summary: str = Field(max_length=200, description="One line shown before download/overwrite")
    progress: dict[str, Any] = Field(default_factory=dict, description="Game-specific progress fields (<= 4 KiB JSON)")
    safehouse_version: str
    platform: str
    client_saved_at: int | None = None
    replace_revision: int | None = Field(default=None, description="0: only if there is no cloud save; n: only if "
                                         "the cloud save is still revision n; omitted: overwrite unconditionally")


@router.put("/{game}")
def put_save(game: str, body: SaveIn, a: Auth = Depends(verified), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    game_or_404(game)
    if len(body.data_base64) > (x.settings.save_max_bytes * 4) // 3 + 8:
        raise ApiError(413, "save_too_large", f"Saves are limited to {x.settings.save_max_bytes} bytes.")
    try:
        data = base64.b64decode(body.data_base64, validate=True)
    except (binascii.Error, ValueError):
        raise ApiError(400, "invalid_data", "data_base64 is not valid base64.") from None
    if not data or len(data) > x.settings.save_max_bytes:
        raise ApiError(413, "save_too_large", f"Saves are 1..{x.settings.save_max_bytes} bytes.")
    digest = hashlib.sha256(data).hexdigest()
    if digest != body.sha256.lower():
        raise ApiError(400, "checksum_mismatch", "sha256 does not match the data.")
    summary = body.summary.strip()
    progress = small_json(body.progress, 4096, "progress")
    version, platform = check_version(body.safehouse_version), check_platform(body.platform)
    t = now()
    with x.db.tx() as c:
        rate_limit(c, f"saveput:acct:{a.account_id}", 60, 3600)
        cur = c.execute(text(f"SELECT {META_COLS} FROM saves WHERE account_id = :a AND game = :g"),
                        {"a": a.account_id, "g": game}).first()
        have = cur.revision if cur else 0
        if body.replace_revision is not None and body.replace_revision != have:
            conflict = ApiError(409, "save_conflict", "The cloud save changed; show it to the player before replacing.",
                                {"current": meta_json(cur) if cur else None})
        else:
            conflict = None
            params = {"a": a.account_id, "g": game, "r": have + 1, "d": data, "s": len(data), "h": digest,
                      "su": summary, "p": progress, "v": version, "pl": platform, "cs": body.client_saved_at, "t": t}
            if cur:
                params["old"] = have
                n = c.execute(text("UPDATE saves SET revision = :r, data = :d, size = :s, sha256 = :h, summary = :su,"
                               " progress = :p, safehouse_version = :v, platform = :pl, client_saved_at = :cs,"
                               " uploaded_at = :t WHERE account_id = :a AND game = :g AND revision = :old"), params).rowcount
                if n != 1:
                    raise ApiError(409, "save_conflict", "The cloud save changed during the upload; try again.")
            else:
                c.execute(text("INSERT INTO saves (account_id, game, revision, data, size, sha256, summary, progress,"
                               " safehouse_version, platform, client_saved_at, uploaded_at) VALUES (:a, :g, :r, :d,"
                               " :s, :h, :su, :p, :v, :pl, :cs, :t)"), params)
            row = c.execute(text(f"SELECT {META_COLS} FROM saves WHERE account_id = :a AND game = :g"),
                            {"a": a.account_id, "g": game}).first()
    if conflict:
        raise conflict
    return {"save": meta_json(row)}


@router.delete("/{game}", status_code=204)
def delete_save(game: str, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> None:
    game_or_404(game)
    with x.db.tx() as c:
        c.execute(text("DELETE FROM saves WHERE account_id = :a AND game = :g"), {"a": a.account_id, "g": game})
