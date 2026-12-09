"""Accounts: register, sign in, tokens, email verification, password reset, profile, export and deletion."""

from __future__ import annotations

from typing import Any

from fastapi import APIRouter, Depends, Request
from pydantic import BaseModel, Field
from sqlalchemy import text
from sqlalchemy.engine import Connection

from . import security
from .countries import COUNTRIES, flag_emoji
from .db import now
from .deps import (ApiError, Auth, Ctx, account_json, audit, ban_error, check_country, check_email, check_password,
                   check_thieftag, client_ip, ctx, current, lift_expired_ban, rate_limit, rate_record, require_app_key)

router = APIRouter(prefix="/v1", dependencies=[Depends(require_app_key)])

ACCOUNT_COLS = "id, thieftag, email, email_verified, country, role, created_at, banned, ban_reason, banned_until"


# ---- sessions and tokens ----

def new_session(c: Connection, x: Ctx, account_id: int, device: str | None) -> dict[str, Any]:
    t = now()
    sid = c.execute(text("INSERT INTO sessions (account_id, device, created_at, last_used_at, expires_at)"
                         " VALUES (:a, :d, :t, :t, :e) RETURNING id"),
                    {"a": account_id, "d": (device or "")[:64] or None, "t": t, "e": t + x.settings.refresh_ttl}).scalar()
    return issue_tokens(c, x, sid)


def issue_tokens(c: Connection, x: Ctx, sid: int) -> dict[str, Any]:
    t = now()
    access, refresh = security.new_token(), security.new_token()
    c.execute(text("INSERT INTO tokens (token_hash, session_id, kind, expires_at) VALUES (:h, :s, 'access', :e)"),
              {"h": security.token_hash(access), "s": sid, "e": t + x.settings.access_ttl})
    c.execute(text("INSERT INTO tokens (token_hash, session_id, kind, expires_at) VALUES (:h, :s, 'refresh', :e)"),
              {"h": security.token_hash(refresh), "s": sid, "e": t + x.settings.refresh_ttl})
    c.execute(text("UPDATE sessions SET last_used_at = :t, expires_at = :e WHERE id = :s"),
              {"t": t, "e": t + x.settings.refresh_ttl, "s": sid})
    return {"access_token": access, "token_type": "Bearer", "expires_in": x.settings.access_ttl,
            "refresh_token": refresh, "refresh_expires_in": x.settings.refresh_ttl}


def load_account(c: Connection, account_id: int) -> Any:
    return c.execute(text(f"SELECT {ACCOUNT_COLS} FROM accounts WHERE id = :id"), {"id": account_id}).first()


# ---- emailed codes / links ----

def make_email_token(c: Connection, x: Ctx, account_id: int, purpose: str, new_email: str | None = None) -> tuple[str, str]:
    c.execute(text("DELETE FROM email_tokens WHERE account_id = :a AND purpose = :p"), {"a": account_id, "p": purpose})
    link, code = security.new_token(), security.new_code()
    lh = security.token_hash(link)
    c.execute(text("INSERT INTO email_tokens (account_id, purpose, link_hash, code_hash, new_email, created_at,"
                   " expires_at) VALUES (:a, :p, :lh, :ch, :ne, :t, :e)"),
              {"a": account_id, "p": purpose, "lh": lh, "ch": security.code_hash(lh, code), "ne": new_email,
               "t": now(), "e": now() + x.settings.email_token_ttl})
    return link, code


def check_email_code(x: Ctx, account_id: int, purpose: str, code: str) -> Any:
    """Consumes the account's emailed code (its own transaction, so a wrong attempt is counted even on error)."""
    bad = None
    with x.db.tx() as c:
        row = c.execute(text("SELECT * FROM email_tokens WHERE account_id = :a AND purpose = :p AND expires_at > :t"),
                        {"a": account_id, "p": purpose, "t": now()}).first()
        if not row or row.attempts >= 5:
            bad = {}
        elif not security.const_eq(security.code_hash(row.link_hash, code.strip()), row.code_hash):
            c.execute(text("UPDATE email_tokens SET attempts = attempts + 1 WHERE id = :id"), {"id": row.id})
            bad = {"attempts_left": max(0, 4 - row.attempts)}
        else:
            c.execute(text("DELETE FROM email_tokens WHERE id = :id"), {"id": row.id})
    if bad is not None:
        raise ApiError(400, "code_invalid", "The code is wrong or expired; request a new one.", bad)
    return row


def email_token_by_link(c: Connection, purpose: str, link: str) -> Any:
    row = c.execute(text("SELECT * FROM email_tokens WHERE link_hash = :h AND purpose = :p AND expires_at > :t"),
                    {"h": security.token_hash(link), "p": purpose, "t": now()}).first()
    return row


def mins(x: Ctx) -> int:
    return x.settings.email_token_ttl // 60


def send_verify(x: Ctx, email: str, tag: str, link: str, code: str) -> None:
    x.mail.send(email, f"ShadowNet: your verification code {code}",
                f"Hi {tag},\n\nyour ShadowNet verification code is: {code}\n\n"
                f"Enter it in SafeHouse, or open this link:\n{x.settings.public_base_url}/v1/auth/verify-email/link?token={link}\n\n"
                f"The code expires in {mins(x)} minutes. If you did not create a ShadowNet account, ignore this mail.\n")


def send_reset(x: Ctx, email: str, tag: str, link: str, code: str) -> None:
    x.mail.send(email, f"ShadowNet: password reset code {code}",
                f"Hi {tag},\n\nsomeone (hopefully you) asked to reset your ShadowNet password.\n\n"
                f"Your reset code: {code}\n\nEnter it in SafeHouse, or open this link to choose a new password:\n"
                f"{x.settings.public_base_url}/v1/auth/reset-password/link?token={link}\n\n"
                f"The code expires in {mins(x)} minutes. If you did not ask for this, ignore this mail; "
                "your password stays the same.\n")


# ---- register / sign in ----

class RegisterIn(BaseModel):
    thieftag: str = Field(max_length=64)
    email: str = Field(max_length=320)
    password: str = Field(max_length=1024)
    country: str = Field(max_length=8)
    device: str | None = Field(default=None, max_length=64)


@router.post("/auth/register", status_code=201)
def register(body: RegisterIn, request: Request, x: Ctx = Depends(ctx)) -> dict[str, Any]:
    tag = check_thieftag(body.thieftag)
    email = check_email(body.email)
    pw = check_password(body.password, tag, email)
    cc = check_country(body.country)
    with x.db.tx() as c:
        rate_limit(c, f"register:ip:{client_ip(request)}", 5, 3600)
    pw_hash = security.hash_password(pw)  # outside the transaction: ~0.1 s of CPU
    with x.db.tx() as c:
        if c.execute(text("SELECT 1 FROM accounts WHERE thieftag_lower = :t"), {"t": tag.lower()}).first():
            raise ApiError(409, "thieftag_taken", "That ThiefTag is taken.")
        if c.execute(text("SELECT 1 FROM accounts WHERE email_lower = :e"), {"e": email.lower()}).first():
            raise ApiError(409, "email_taken", "An account with that email exists (forgot your password?).")
        t = now()
        aid = c.execute(text("INSERT INTO accounts (thieftag, thieftag_lower, email, email_lower, password_hash, country,"
                             " role, email_verified, created_at, updated_at) VALUES (:t, :tl, :e, :el, :p, :c, 'user', 0,"
                             " :n, :n) RETURNING id"),
                        {"t": tag, "tl": tag.lower(), "e": email, "el": email.lower(), "p": pw_hash, "c": cc,
                         "n": t}).scalar()
        link, code = make_email_token(c, x, aid, "verify")
        out = new_session(c, x, aid, body.device)
        out["account"] = account_json(load_account(c, aid))
    send_verify(x, email, tag, link, code)
    return out


class LoginIn(BaseModel):
    login: str = Field(max_length=320, description="ThiefTag or email")
    password: str = Field(max_length=1024)
    device: str | None = Field(default=None, max_length=64)


@router.post("/auth/login")
def login(body: LoginIn, request: Request, x: Ctx = Depends(ctx)) -> dict[str, Any]:
    ident = body.login.strip().lower()
    with x.db.tx() as c:
        rate_limit(c, f"login:ip:{client_ip(request)}", 30, 900)
        row = c.execute(text("SELECT id, password_hash FROM accounts WHERE thieftag_lower = :i OR email_lower = :i"),
                        {"i": ident}).first()
        if row:
            rate_limit(c, f"loginfail:acct:{row.id}", 10, 900, record=False)
    ok = security.verify_password(row.password_hash if row else None, body.password)
    if not ok:
        if row:
            rate_record(x.db, f"loginfail:acct:{row.id}")
        raise ApiError(401, "invalid_credentials", "Wrong ThiefTag/email or password.")
    with x.db.tx() as c:
        acct = load_account(c, row.id)
        if lift_expired_ban(c, acct):
            raise ban_error(acct)
        if security.needs_rehash(row.password_hash):
            c.execute(text("UPDATE accounts SET password_hash = :p WHERE id = :id"),
                      {"p": security.hash_password(body.password), "id": row.id})
        c.execute(text("UPDATE accounts SET last_login_at = :t WHERE id = :id"), {"t": now(), "id": row.id})
        out = new_session(c, x, row.id, body.device)
        out["account"] = account_json(load_account(c, row.id))
    return out


class RefreshIn(BaseModel):
    refresh_token: str = Field(max_length=200)


@router.post("/auth/refresh")
def refresh(body: RefreshIn, x: Ctx = Depends(ctx)) -> dict[str, Any]:
    h = security.token_hash(body.refresh_token)
    with x.db.tx() as c:
        row = c.execute(text("SELECT k.session_id, k.used, k.expires_at, s.account_id FROM tokens k"
                             " JOIN sessions s ON s.id = k.session_id WHERE k.token_hash = :h AND k.kind = 'refresh'"),
                        {"h": h}).first()
        if not row or row.expires_at <= now():
            raise ApiError(401, "refresh_invalid", "Sign in again.")
        if row.used:
            # a rotated refresh token came back: someone copied it; end the whole session
            c.execute(text("DELETE FROM sessions WHERE id = :s"), {"s": row.session_id})
            audit(c, row.account_id, "refresh_reuse", f"session:{row.session_id}")
            reused = True
        else:
            reused = False
            acct = load_account(c, row.account_id)
            if lift_expired_ban(c, acct):
                raise ban_error(acct)
            c.execute(text("UPDATE tokens SET used = 1 WHERE token_hash = :h"), {"h": h})
            c.execute(text("DELETE FROM tokens WHERE session_id = :s AND kind = 'access'"), {"s": row.session_id})
            out = issue_tokens(c, x, row.session_id)
            out["account"] = account_json(acct)
    if reused:
        raise ApiError(401, "refresh_reused", "This session was ended for safety; sign in again.")
    return out


@router.post("/auth/logout", status_code=204)
def logout(a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> None:
    with x.db.tx() as c:
        c.execute(text("DELETE FROM sessions WHERE id = :s"), {"s": a.session_id})


@router.post("/auth/logout-all", status_code=204)
def logout_all(a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> None:
    with x.db.tx() as c:
        c.execute(text("DELETE FROM sessions WHERE account_id = :a"), {"a": a.account_id})


# ---- email verification ----

class CodeIn(BaseModel):
    code: str = Field(max_length=16)


@router.post("/auth/verify-email")
def verify_email(body: CodeIn, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    check_email_code(x, a.account_id, "verify", body.code)
    with x.db.tx() as c:
        c.execute(text("UPDATE accounts SET email_verified = 1, updated_at = :t WHERE id = :id"),
                  {"t": now(), "id": a.account_id})
        return {"account": account_json(load_account(c, a.account_id))}


@router.post("/auth/resend-verification", status_code=202)
def resend_verification(a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    if a.email_verified:
        raise ApiError(409, "already_verified", "The email address is already verified.")
    with x.db.tx() as c:
        rate_limit(c, f"verifymail:acct:{a.account_id}", 3, 3600)
        link, code = make_email_token(c, x, a.account_id, "verify")
    send_verify(x, a.email, a.thieftag, link, code)
    return {"sent": True}


# ---- forgotten password ----

class ForgotIn(BaseModel):
    email: str = Field(max_length=320)


@router.post("/auth/forgot-password", status_code=202)
def forgot_password(body: ForgotIn, request: Request, x: Ctx = Depends(ctx)) -> dict[str, Any]:
    email = body.email.strip().lower()
    with x.db.tx() as c:
        rate_limit(c, f"forgot:ip:{client_ip(request)}", 10, 3600)
        row = c.execute(text("SELECT id, thieftag, email, banned FROM accounts WHERE email_lower = :e"), {"e": email}).first()
        send = None
        if row and not row.banned:
            try:
                rate_limit(c, f"forgot:acct:{row.id}", 3, 3600)
                send = (row.email, row.thieftag, *make_email_token(c, x, row.id, "reset"))
            except ApiError:
                send = None  # silently: the answer must not reveal whether the address has an account
    if send:
        send_reset(x, *send)
    return {"sent": True, "message": "If an account uses that address, a reset code is on its way."}


class ResetIn(BaseModel):
    email: str | None = Field(default=None, max_length=320)
    code: str | None = Field(default=None, max_length=16)
    token: str | None = Field(default=None, max_length=200)
    new_password: str = Field(max_length=1024)


def do_reset(x: Ctx, *, email: str | None, code: str | None, token: str | None, new_password: str) -> None:
    """Every check that can fail on the password runs before the emailed code / link is used up."""
    check_password(new_password)
    if not token and (not email or not code):
        raise ApiError(400, "invalid_request", "Send email + code, or token.")
    with x.db.tx() as c:
        if token:
            row = email_token_by_link(c, "reset", token)
            aid = row.account_id if row else None
        else:
            aid = c.execute(text("SELECT id FROM accounts WHERE email_lower = :e"), {"e": email.strip().lower()}).scalar()
        acct = c.execute(text("SELECT thieftag, email FROM accounts WHERE id = :id"), {"id": aid}).first() if aid else None
    if not acct:
        raise ApiError(400, "code_invalid", "The code or link is wrong or expired; request a new one.")
    check_password(new_password, acct.thieftag, acct.email)
    pw_hash = security.hash_password(new_password)
    if token:
        with x.db.tx() as c:
            if not c.execute(text("DELETE FROM email_tokens WHERE link_hash = :h AND purpose = 'reset'"),
                             {"h": security.token_hash(token)}).rowcount:
                raise ApiError(400, "code_invalid", "The code or link is wrong or expired; request a new one.")
    else:
        check_email_code(x, aid, "reset", code or "")
    with x.db.tx() as c:
        # the mail arrived, so the address is proven too; every session ends
        c.execute(text("UPDATE accounts SET password_hash = :p, email_verified = 1, updated_at = :t WHERE id = :id"),
                  {"p": pw_hash, "t": now(), "id": aid})
        c.execute(text("DELETE FROM sessions WHERE account_id = :a"), {"a": aid})
        audit(c, aid, "password_reset", f"account:{aid}")


@router.post("/auth/reset-password")
def reset_password(body: ResetIn, x: Ctx = Depends(ctx)) -> dict[str, Any]:
    do_reset(x, email=body.email, code=body.code, token=body.token, new_password=body.new_password)
    return {"reset": True}


# ---- the account ----

@router.get("/account")
def me(a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        return {"account": account_json(load_account(c, a.account_id))}


class AccountPatch(BaseModel):
    country: str | None = Field(default=None, max_length=8)
    thieftag: str | None = Field(default=None, max_length=64)


@router.patch("/account")
def patch_me(body: AccountPatch, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    with x.db.tx() as c:
        if body.country is not None:
            c.execute(text("UPDATE accounts SET country = :c, updated_at = :t WHERE id = :id"),
                      {"c": check_country(body.country), "t": now(), "id": a.account_id})
        if body.thieftag is not None and body.thieftag.strip() != a.thieftag:
            tag = check_thieftag(body.thieftag)
            if tag.lower() != a.thieftag.lower():
                if c.execute(text("SELECT 1 FROM accounts WHERE thieftag_lower = :t"), {"t": tag.lower()}).first():
                    raise ApiError(409, "thieftag_taken", "That ThiefTag is taken.")
                rate_limit(c, f"rename:acct:{a.account_id}", 3, 86400)
            c.execute(text("UPDATE accounts SET thieftag = :t, thieftag_lower = :tl, updated_at = :n WHERE id = :id"),
                      {"t": tag, "tl": tag.lower(), "n": now(), "id": a.account_id})
        return {"account": account_json(load_account(c, a.account_id))}


class PasswordChangeIn(BaseModel):
    current_password: str = Field(max_length=1024)
    new_password: str = Field(max_length=1024)


def require_password(x: Ctx, a: Auth, pw: str) -> None:
    with x.db.tx() as c:
        rate_limit(c, f"loginfail:acct:{a.account_id}", 10, 900, record=False)
        stored = c.execute(text("SELECT password_hash FROM accounts WHERE id = :id"), {"id": a.account_id}).scalar()
    if not security.verify_password(stored, pw):
        rate_record(x.db, f"loginfail:acct:{a.account_id}")
        raise ApiError(403, "wrong_password", "The password is wrong.")


@router.post("/account/password")
def change_password(body: PasswordChangeIn, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    require_password(x, a, body.current_password)
    pw_hash = security.hash_password(check_password(body.new_password, a.thieftag, a.email))
    with x.db.tx() as c:
        c.execute(text("UPDATE accounts SET password_hash = :p, updated_at = :t WHERE id = :id"),
                  {"p": pw_hash, "t": now(), "id": a.account_id})
        c.execute(text("DELETE FROM sessions WHERE account_id = :a AND id <> :s"), {"a": a.account_id, "s": a.session_id})
    return {"changed": True}


class EmailChangeIn(BaseModel):
    new_email: str = Field(max_length=320)
    password: str = Field(max_length=1024)


@router.post("/account/email", status_code=202)
def change_email(body: EmailChangeIn, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    email = check_email(body.new_email)
    require_password(x, a, body.password)
    with x.db.tx() as c:
        rate_limit(c, f"emailchange:acct:{a.account_id}", 3, 3600)
        if c.execute(text("SELECT 1 FROM accounts WHERE email_lower = :e"), {"e": email.lower()}).first():
            raise ApiError(409, "email_taken", "Another account uses that address.")
        link, code = make_email_token(c, x, a.account_id, "email_change", email)
    x.mail.send(email, f"ShadowNet: confirm your new address ({code})",
                f"Hi {a.thieftag},\n\nyour code to confirm this address for ShadowNet: {code}\n\n"
                f"Enter it in SafeHouse. It expires in {mins(x)} minutes.\n")
    return {"sent": True}


@router.post("/account/email/confirm")
def confirm_email_change(body: CodeIn, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    row = check_email_code(x, a.account_id, "email_change", body.code)
    with x.db.tx() as c:
        if c.execute(text("SELECT 1 FROM accounts WHERE email_lower = :e AND id <> :id"),
                     {"e": row.new_email.lower(), "id": a.account_id}).first():
            raise ApiError(409, "email_taken", "Another account uses that address.")
        c.execute(text("UPDATE accounts SET email = :e, email_lower = :el, email_verified = 1, updated_at = :t"
                       " WHERE id = :id"),
                  {"e": row.new_email, "el": row.new_email.lower(), "t": now(), "id": a.account_id})
        out = {"account": account_json(load_account(c, a.account_id))}
    x.mail.send(a.email, "ShadowNet: your email address was changed",
                f"Hi {a.thieftag},\n\nthe email address of your ShadowNet account was changed to another address.\n"
                "If this was not you, reset your password from SafeHouse or contact the SafeHouse team.\n")
    return out


class DeleteIn(BaseModel):
    password: str = Field(max_length=1024)


@router.post("/account/delete", status_code=204)
def delete_me(body: DeleteIn, a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> None:
    """Deletes the account and everything stored for it (saves, leaderboard entries, sessions)."""
    require_password(x, a, body.password)
    if a.role == "admin":
        with x.db.tx() as c:
            n = c.execute(text("SELECT COUNT(*) FROM accounts WHERE role = 'admin'")).scalar()
        if n <= 1:
            raise ApiError(409, "last_admin", "The last admin account cannot be deleted.")
    with x.db.tx() as c:
        c.execute(text("DELETE FROM accounts WHERE id = :id"), {"id": a.account_id})
        audit(c, None, "account_deleted_by_owner", f"account:{a.account_id}")


@router.get("/account/export")
def export_me(a: Auth = Depends(current), x: Ctx = Depends(ctx)) -> dict[str, Any]:
    """Everything ShadowNet stores about the account, except the save files' bytes (GET /v1/saves/{game}/data)."""
    with x.db.tx() as c:
        acct = c.execute(text("SELECT * FROM accounts WHERE id = :id"), {"id": a.account_id}).mappings().first()
        sessions = c.execute(text("SELECT id, device, created_at, last_used_at, expires_at FROM sessions"
                                  " WHERE account_id = :a"), {"a": a.account_id}).mappings().all()
        saves = c.execute(text("SELECT game, revision, size, sha256, summary, progress, safehouse_version, platform,"
                               " client_saved_at, uploaded_at FROM saves WHERE account_id = :a"),
                          {"a": a.account_id}).mappings().all()
        entries = c.execute(text("SELECT id, board_id, value, safehouse_version, platform, debug_mode, mods_active,"
                                 " client_flags, proof_url, created_at FROM entries WHERE account_id = :a"),
                            {"a": a.account_id}).mappings().all()
        trophies = c.execute(text("SELECT game, trophy_id, unlocked_at, platform, safehouse_version, synced_at"
                                  " FROM trophies WHERE account_id = :a ORDER BY game, trophy_id"),
                             {"a": a.account_id}).mappings().all()
    acct = {k: v for k, v in dict(acct).items() if k not in ("password_hash", "thieftag_lower", "email_lower")}
    return {"account": acct, "sessions": [dict(s) for s in sessions], "saves": [dict(s) for s in saves],
            "leaderboard_entries": [dict(e) for e in entries], "trophies": [dict(t) for t in trophies]}


# ---- reference data ----

@router.get("/countries")
def countries() -> dict[str, Any]:
    return {"countries": [{"code": k, "name": v, "flag": flag_emoji(k)} for k, v in COUNTRIES.items()]}
