"""Shared request helpers: errors, the app key check, the signed-in account, rate limits, validation."""

from __future__ import annotations

import json
import re
from dataclasses import dataclass
from typing import Any

from fastapi import Depends, Request
from sqlalchemy import text
from sqlalchemy.engine import Connection

from . import security
from .config import Settings
from .countries import COUNTRIES, flag_emoji
from .db import Database, now
from .mailer import Mailer


class ApiError(Exception):
    def __init__(self, status: int, code: str, message: str, extra: dict[str, Any] | None = None,
                 headers: dict[str, str] | None = None):
        self.status, self.code, self.message, self.extra, self.headers = status, code, message, extra or {}, headers


@dataclass
class Ctx:
    settings: Settings
    db: Database
    mail: Mailer


def ctx(request: Request) -> Ctx:
    return request.app.state.ctx


def client_ip(request: Request) -> str:
    c: Ctx = request.app.state.ctx
    if c.settings.trust_proxy:
        ip = request.headers.get("x-real-ip")
        if ip:
            return ip.strip()
    return request.client.host if request.client else "unknown"


def require_app_key(request: Request) -> None:
    keys = request.app.state.ctx.settings.app_keys
    if not keys:
        return
    got = request.headers.get("x-shadownet-app-key", "")
    if not any(security.const_eq(got, k) for k in keys):
        raise ApiError(401, "app_key_invalid", "This build is not allowed to use ShadowNet (official builds only).")


# ---- validation ----

THIEFTAG_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_.-]{2,15}$")
EMAIL_RE = re.compile(r"^[^@\s\"'<>(),;:\\]{1,64}@[A-Za-z0-9](?:[A-Za-z0-9-]{0,62}[A-Za-z0-9])?(?:\.[A-Za-z0-9](?:[A-Za-z0-9-]{0,62}[A-Za-z0-9])?)+$")
VERSION_RE = re.compile(r"^[0-9A-Za-z][0-9A-Za-z.+_-]{0,39}$")
PLATFORM_RE = re.compile(r"^[a-z0-9][a-z0-9-]{0,23}$")
RESERVED_TAGS = {"admin", "administrator", "root", "system", "shadownet", "safehouse", "moderator", "mod", "support",
                 "staff", "official", "null", "undefined", "anonymous", "deleted"}


def check_thieftag(tag: str) -> str:
    tag = tag.strip()
    if not THIEFTAG_RE.match(tag):
        raise ApiError(400, "invalid_thieftag",
                       "ThiefTag: 3-16 characters, letters, digits, '_', '.', '-', starting with a letter or digit.")
    if tag.lower() in RESERVED_TAGS:
        raise ApiError(400, "thieftag_reserved", "This ThiefTag is reserved.")
    return tag


def check_email(email: str) -> str:
    email = email.strip()
    if len(email) > 254 or not EMAIL_RE.match(email):
        raise ApiError(400, "invalid_email", "That email address does not look valid.")
    local, domain = email.rsplit("@", 1)
    return f"{local}@{domain.lower()}"


def check_password(pw: str, *others: str) -> str:
    if len(pw) < 8 or len(pw) > 256:
        raise ApiError(400, "weak_password", "Passwords need 8-256 characters.")
    if any(o and pw.lower() == o.lower() for o in others):
        raise ApiError(400, "weak_password", "The password must not be your ThiefTag or email.")
    return pw


def check_country(cc: str) -> str:
    cc = cc.strip().upper()
    if cc not in COUNTRIES:
        raise ApiError(400, "invalid_country", "Unknown country code (ISO 3166-1 alpha-2, e.g. FO).")
    return cc


def check_version(v: str) -> str:
    if not VERSION_RE.match(v or ""):
        raise ApiError(400, "invalid_version", "safehouse_version: 1-40 characters [0-9A-Za-z.+_-].")
    return v


def check_platform(p: str) -> str:
    if not PLATFORM_RE.match(p or ""):
        raise ApiError(400, "invalid_platform", "platform: lowercase id such as linux, windows, android, quest.")
    return p


def small_json(obj: Any, limit: int, what: str) -> str:
    s = json.dumps(obj if obj is not None else {}, separators=(",", ":"), ensure_ascii=False)
    if len(s.encode()) > limit:
        raise ApiError(400, "too_large", f"{what} is larger than {limit} bytes.")
    return s


# ---- rate limits ----

def rate_limit(c: Connection, key: str, limit: int, window: int, record: bool = True) -> None:
    t = now()
    n = c.execute(text("SELECT COUNT(*) FROM rate_events WHERE key = :k AND at > :t"), {"k": key, "t": t - window}).scalar()
    if n >= limit:
        raise ApiError(429, "rate_limited", "Too many requests, try again later.", headers={"Retry-After": str(window)})
    if record:
        c.execute(text("INSERT INTO rate_events (key, at) VALUES (:k, :t)"), {"k": key, "t": t})


def rate_record(db: Database, key: str) -> None:
    with db.tx() as c:
        c.execute(text("INSERT INTO rate_events (key, at) VALUES (:k, :t)"), {"k": key, "t": now()})


# ---- the signed-in account ----

@dataclass
class Auth:
    account_id: int
    session_id: int
    thieftag: str
    email: str
    role: str
    email_verified: bool


def _bearer(request: Request) -> str:
    h = request.headers.get("authorization", "")
    if not h.lower().startswith("bearer "):
        raise ApiError(401, "unauthorized", "Sign in first (missing bearer token).")
    return h[7:].strip()


def ban_error(row: Any) -> ApiError:
    return ApiError(403, "banned", "This account is banned.",
                    {"reason": row.ban_reason, "banned_until": row.banned_until})


def lift_expired_ban(c: Connection, row: Any) -> bool:
    """True when the account is (still) banned."""
    if not row.banned:
        return False
    if row.banned_until and row.banned_until <= now():
        c.execute(text("UPDATE accounts SET banned = 0, ban_reason = NULL, banned_until = NULL WHERE id = :id"),
                  {"id": row.id})
        return False
    return True


def current(request: Request) -> Auth:
    require_app_key(request)
    tok = _bearer(request)
    c_: Ctx = request.app.state.ctx
    t = now()
    with c_.db.tx() as c:
        row = c.execute(text(
            "SELECT a.id, a.thieftag, a.email, a.role, a.email_verified, a.banned, a.ban_reason, a.banned_until,"
            " s.id AS sid, s.last_used_at FROM tokens k JOIN sessions s ON s.id = k.session_id"
            " JOIN accounts a ON a.id = s.account_id"
            " WHERE k.token_hash = :h AND k.kind = 'access' AND k.expires_at > :t"),
            {"h": security.token_hash(tok), "t": t}).first()
        if not row:
            raise ApiError(401, "token_invalid", "The access token is invalid or expired; refresh it.")
        if lift_expired_ban(c, row):
            raise ban_error(row)
        if t - row.last_used_at > 300:
            c.execute(text("UPDATE sessions SET last_used_at = :t WHERE id = :id"), {"t": t, "id": row.sid})
    return Auth(row.id, row.sid, row.thieftag, row.email, row.role, bool(row.email_verified))


def verified(a: Auth = Depends(current)) -> Auth:
    if not a.email_verified:
        raise ApiError(403, "email_unverified", "Verify your email address first.")
    return a


def admin(a: Auth = Depends(current)) -> Auth:
    if a.role != "admin":
        raise ApiError(403, "forbidden", "Admins only.")
    return a


def audit(c: Connection, actor: int | None, action: str, target: str | None = None, detail: Any = None) -> None:
    c.execute(text("INSERT INTO audit_log (at, actor_id, action, target, detail) VALUES (:t, :a, :ac, :tg, :d)"),
              {"t": now(), "a": actor, "ac": action, "tg": target,
               "d": json.dumps(detail, separators=(",", ":")) if detail is not None else None})


def account_json(row: Any) -> dict[str, Any]:
    return {
        "id": row.id,
        "thieftag": row.thieftag,
        "email": row.email,
        "email_verified": bool(row.email_verified),
        "country": row.country,
        "country_name": COUNTRIES.get(row.country, row.country),
        "flag": flag_emoji(row.country),
        "role": row.role,
        "created_at": row.created_at,
    }
