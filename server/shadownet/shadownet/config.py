"""Service configuration from environment variables (systemd EnvironmentFile on the server).

No secret has a default: the app keys and the SMTP password come only from the environment.
"""

from __future__ import annotations

import os
from dataclasses import dataclass, field


def _int(name: str, default: int) -> int:
    v = os.environ.get(name)
    return int(v) if v not in (None, "") else default


def _bool(name: str, default: bool) -> bool:
    v = os.environ.get(name)
    if v in (None, ""):
        return default
    return v.strip().lower() in ("1", "true", "yes", "on")


def _list(name: str) -> list[str]:
    return [x.strip() for x in os.environ.get(name, "").split(",") if x.strip()]


@dataclass
class Settings:
    database_url: str = "sqlite:///shadownet-dev.db"
    # official-build app keys (comma separated, so a key can be rotated with an overlap). Empty: not required (dev).
    app_keys: list[str] = field(default_factory=list)
    require_app_key: bool = False  # production: refuse to start without app keys
    public_base_url: str = "http://localhost:8080"  # where the browser pages (verify / reset links) are reachable

    access_ttl: int = 15 * 60
    refresh_ttl: int = 30 * 24 * 3600
    email_token_ttl: int = 30 * 60
    unverified_purge_after: int = 7 * 24 * 3600

    save_max_bytes: int = 4 * 1024 * 1024
    trust_proxy: bool = False  # take the client IP from X-Real-IP (only behind our nginx)

    # mail: "smtp" sends through smtp_host (the local postfix by default), "log" keeps mail in memory (tests / dev)
    mail_mode: str = "smtp"
    mail_from: str = "ShadowNet <noreply@master.thiefrush.fo>"
    smtp_host: str = "127.0.0.1"
    smtp_port: int = 25
    smtp_user: str = ""
    smtp_password: str = ""
    smtp_starttls: bool = False
    smtp_ssl: bool = False

    @classmethod
    def from_env(cls) -> "Settings":
        s = cls()
        s.database_url = os.environ.get("SHADOWNET_DATABASE_URL", s.database_url)
        s.app_keys = _list("SHADOWNET_APP_KEYS")
        s.require_app_key = _bool("SHADOWNET_REQUIRE_APP_KEY", s.require_app_key)
        s.public_base_url = os.environ.get("SHADOWNET_PUBLIC_BASE_URL", s.public_base_url).rstrip("/")
        s.access_ttl = _int("SHADOWNET_ACCESS_TTL", s.access_ttl)
        s.refresh_ttl = _int("SHADOWNET_REFRESH_TTL", s.refresh_ttl)
        s.email_token_ttl = _int("SHADOWNET_EMAIL_TOKEN_TTL", s.email_token_ttl)
        s.save_max_bytes = _int("SHADOWNET_SAVE_MAX_BYTES", s.save_max_bytes)
        s.trust_proxy = _bool("SHADOWNET_TRUST_PROXY", s.trust_proxy)
        s.mail_mode = os.environ.get("SHADOWNET_MAIL_MODE", s.mail_mode)
        s.mail_from = os.environ.get("SHADOWNET_MAIL_FROM", s.mail_from)
        s.smtp_host = os.environ.get("SHADOWNET_SMTP_HOST", s.smtp_host)
        s.smtp_port = _int("SHADOWNET_SMTP_PORT", s.smtp_port)
        s.smtp_user = os.environ.get("SHADOWNET_SMTP_USER", s.smtp_user)
        s.smtp_password = os.environ.get("SHADOWNET_SMTP_PASSWORD", s.smtp_password)
        s.smtp_starttls = _bool("SHADOWNET_SMTP_STARTTLS", s.smtp_starttls)
        s.smtp_ssl = _bool("SHADOWNET_SMTP_SSL", s.smtp_ssl)
        return s
