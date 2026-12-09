"""The ShadowNet FastAPI application."""

from __future__ import annotations

import logging
from typing import Any

from fastapi import FastAPI, Request
from fastapi.exceptions import RequestValidationError
from fastapi.responses import JSONResponse
from sqlalchemy import text
from sqlalchemy.exc import IntegrityError
from starlette.exceptions import HTTPException as StarletteHTTPException

from . import __version__, pages, routes_admin, routes_auth, routes_boards, routes_saves, routes_trophies
from .config import Settings
from .db import Database, now
from .deps import ApiError, Ctx
from .mailer import Mailer

log = logging.getLogger("shadownet")


def err(status: int, code: str, message: str, extra: dict[str, Any] | None = None,
        headers: dict[str, str] | None = None) -> JSONResponse:
    body: dict[str, Any] = {"error": {"code": code, "message": message}}
    if extra:
        body["error"].update(extra)
    return JSONResponse(body, status_code=status, headers=headers)


def create_app(settings: Settings | None = None, db: Database | None = None) -> FastAPI:
    settings = settings or Settings.from_env()
    if settings.require_app_key and not settings.app_keys:
        raise RuntimeError("SHADOWNET_REQUIRE_APP_KEY is set but SHADOWNET_APP_KEYS is empty (deploy/set-app-key.sh)")
    db = db or Database(settings.database_url)
    db.migrate()
    app = FastAPI(title="ShadowNet", version=__version__, docs_url=None, redoc_url=None,
                  openapi_url="/v1/openapi.json")
    app.state.ctx = Ctx(settings=settings, db=db, mail=Mailer(settings))

    @app.exception_handler(ApiError)
    async def _api_error(_: Request, e: ApiError) -> JSONResponse:
        return err(e.status, e.code, e.message, e.extra, e.headers)

    @app.exception_handler(RequestValidationError)
    async def _validation(_: Request, e: RequestValidationError) -> JSONResponse:
        fields = [{"field": ".".join(str(p) for p in d.get("loc", ())[1:]), "problem": d.get("msg")} for d in e.errors()]
        return err(400, "invalid_request", "The request is malformed.", {"fields": fields})

    @app.exception_handler(StarletteHTTPException)
    async def _http(_: Request, e: StarletteHTTPException) -> JSONResponse:
        code = {404: "not_found", 405: "method_not_allowed"}.get(e.status_code, "http_error")
        return err(e.status_code, code, str(e.detail))

    @app.exception_handler(IntegrityError)
    async def _integrity(_: Request, e: IntegrityError) -> JSONResponse:
        return err(409, "conflict", "That conflicts with existing data; try again.")

    @app.exception_handler(Exception)
    async def _crash(_: Request, e: Exception) -> JSONResponse:
        log.exception("unhandled error")
        return err(500, "internal_error", "Something went wrong on the server.")

    @app.get("/v1/health")
    def health() -> dict[str, Any]:
        with db.tx() as c:
            c.execute(text("SELECT 1"))
        return {"ok": True, "service": "shadownet", "version": __version__, "time": now(),
                "app_key_required": bool(settings.app_keys)}

    for r in (routes_auth.router, routes_saves.router, routes_trophies.router, routes_boards.router, routes_admin.router,
              pages.router):
        app.include_router(r)
    return app


def cleanup(db: Database, settings: Settings) -> dict[str, int]:
    """Expired tokens / sessions / codes, old rate events, unverified accounts that never verified."""
    t = now()
    out = {}
    with db.tx() as c:
        out["tokens"] = c.execute(text("DELETE FROM tokens WHERE expires_at < :t"), {"t": t}).rowcount
        out["sessions"] = c.execute(text("DELETE FROM sessions WHERE expires_at < :t"), {"t": t}).rowcount
        out["email_tokens"] = c.execute(text("DELETE FROM email_tokens WHERE expires_at < :t"), {"t": t}).rowcount
        out["rate_events"] = c.execute(text("DELETE FROM rate_events WHERE at < :t"), {"t": t - 2 * 86400}).rowcount
        out["unverified_accounts"] = c.execute(text(
            "DELETE FROM accounts WHERE email_verified = 0 AND role = 'user' AND created_at < :t"),
            {"t": t - settings.unverified_purge_after}).rowcount
        out["bans_lifted"] = c.execute(text(
            "UPDATE accounts SET banned = 0, ban_reason = NULL, banned_until = NULL"
            " WHERE banned = 1 AND banned_until IS NOT NULL AND banned_until <= :t"), {"t": t}).rowcount
        out["audit"] = c.execute(text("DELETE FROM audit_log WHERE at < :t AND action <> 'seed_boards'"),
                                 {"t": t - 365 * 86400}).rowcount
    return out
