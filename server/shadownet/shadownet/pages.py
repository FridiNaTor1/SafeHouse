"""The two browser pages the emails link to (no app key: they open in a web browser)."""

from __future__ import annotations

import html
from urllib.parse import parse_qs

from fastapi import APIRouter, Depends, Request
from fastapi.responses import HTMLResponse
from sqlalchemy import text

from .db import now
from .deps import ApiError, Ctx, client_ip, ctx, rate_limit
from .routes_auth import do_reset, email_token_by_link

router = APIRouter(prefix="/v1/auth")

HEADERS = {
    "Content-Security-Policy": "default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'",
    "Referrer-Policy": "no-referrer",
    "X-Content-Type-Options": "nosniff",
    "Cache-Control": "no-store",
}


def page(title: str, body: str, status: int = 200) -> HTMLResponse:
    doc = f"""<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>{html.escape(title)} - ShadowNet</title>
<style>body{{font-family:system-ui,sans-serif;background:#14121c;color:#eee;display:flex;justify-content:center;padding:48px 16px}}
main{{max-width:420px;width:100%;background:#211d2e;border-radius:12px;padding:28px}}h1{{font-size:1.3em;margin-top:0}}
input{{width:100%;box-sizing:border-box;padding:10px;margin:6px 0 14px;border-radius:6px;border:1px solid #555;background:#15131d;color:#eee}}
button{{padding:10px 18px;border:0;border-radius:6px;background:#3a7bd5;color:#fff;font-weight:600;cursor:pointer}}
.err{{color:#ff8080}}</style></head><body><main><h1>{html.escape(title)}</h1>{body}</main></body></html>"""
    return HTMLResponse(doc, status_code=status, headers=HEADERS)


@router.get("/verify-email/link", include_in_schema=False)
def verify_link(token: str = "", x: Ctx = Depends(ctx)) -> HTMLResponse:
    with x.db.tx() as c:
        row = email_token_by_link(c, "verify", token[:200])
        if row:
            c.execute(text("UPDATE accounts SET email_verified = 1, updated_at = :t WHERE id = :id"),
                      {"t": now(), "id": row.account_id})
            c.execute(text("DELETE FROM email_tokens WHERE id = :id"), {"id": row.id})
    if not row:
        return page("Link expired", "<p>This link is invalid or expired. Request a new code in SafeHouse.</p>", 400)
    return page("Email verified", "<p>Your ShadowNet email address is verified. You can return to SafeHouse.</p>")


def reset_form(token: str, error: str = "") -> str:
    err = f'<p class="err">{html.escape(error)}</p>' if error else ""
    return (f"{err}<form method=post><input type=hidden name=token value=\"{html.escape(token)}\">"
            "<label>New password<input type=password name=password minlength=8 maxlength=256 required "
            "autocomplete=new-password></label><label>Repeat it<input type=password name=password2 minlength=8 "
            "maxlength=256 required autocomplete=new-password></label><button>Set password</button></form>")


@router.get("/reset-password/link", include_in_schema=False)
def reset_link(token: str = "", x: Ctx = Depends(ctx)) -> HTMLResponse:
    with x.db.tx() as c:
        row = email_token_by_link(c, "reset", token[:200])
    if not row:
        return page("Link expired", "<p>This link is invalid or expired. Ask for a new one in SafeHouse.</p>", 400)
    return page("Choose a new password", reset_form(token))


@router.post("/reset-password/link", include_in_schema=False)
async def reset_link_post(request: Request, x: Ctx = Depends(ctx)) -> HTMLResponse:
    raw = await request.body()
    if len(raw) > 4096:
        return page("Error", "<p>Request too large.</p>", 413)
    form = {k: v[0] for k, v in parse_qs(raw.decode("utf-8", "replace")).items()}
    token = form.get("token", "")[:200]
    pw, pw2 = form.get("password", ""), form.get("password2", "")
    try:
        with x.db.tx() as c:
            rate_limit(c, f"resetpage:ip:{client_ip(request)}", 20, 3600)
        if pw != pw2:
            return page("Choose a new password", reset_form(token, "The passwords differ."), 400)
        do_reset(x, email=None, code=None, token=token, new_password=pw)
    except ApiError as e:
        if e.code == "weak_password":
            return page("Choose a new password", reset_form(token, e.message), 400)
        return page("Could not reset", f"<p>{html.escape(e.message)}</p>", e.status)
    return page("Password changed", "<p>Your ShadowNet password is changed and every device was signed out. "
                "Sign in again in SafeHouse.</p>")
