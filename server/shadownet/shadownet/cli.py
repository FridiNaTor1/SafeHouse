"""Server-side maintenance commands.

  python -m shadownet.cli migrate
  python -m shadownet.cli cleanup
  python -m shadownet.cli create-admin --thieftag NAME --email ADDR --country FO
      the password comes from the SHADOWNET_ADMIN_PASSWORD environment variable or, if unset, from stdin
      (never from the command line, so it does not land in the shell history or the process list)
  python -m shadownet.cli set-role --thieftag NAME --role admin|user
"""

from __future__ import annotations

import argparse
import json
import os
import sys

from sqlalchemy import text

from . import security
from .app import cleanup
from .config import Settings
from .db import Database, now
from .deps import audit, check_country, check_email, check_password, THIEFTAG_RE


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="shadownet.cli")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("migrate")
    sub.add_parser("cleanup")
    ca = sub.add_parser("create-admin")
    ca.add_argument("--thieftag", required=True)
    ca.add_argument("--email", required=True)
    ca.add_argument("--country", required=True)
    sr = sub.add_parser("set-role")
    sr.add_argument("--thieftag", required=True)
    sr.add_argument("--role", choices=("admin", "user"), required=True)
    args = p.parse_args(argv)

    settings = Settings.from_env()
    db = Database(settings.database_url)
    db.migrate()
    if args.cmd == "migrate":
        print("schema up to date")
    elif args.cmd == "cleanup":
        print(json.dumps(cleanup(db, settings)))
    elif args.cmd == "create-admin":
        tag = args.thieftag.strip()
        if not THIEFTAG_RE.match(tag):
            print("invalid ThiefTag", file=sys.stderr)
            return 2
        email, cc = check_email(args.email), check_country(args.country)
        pw = os.environ.get("SHADOWNET_ADMIN_PASSWORD")
        if pw is None:
            pw = sys.stdin.readline().rstrip("\n")
        check_password(pw, tag, email)
        h = security.hash_password(pw)
        with db.tx() as c:
            if c.execute(text("SELECT 1 FROM accounts WHERE thieftag_lower = :t OR email_lower = :e"),
                         {"t": tag.lower(), "e": email.lower()}).first():
                print("an account with that ThiefTag or email exists (use set-role)", file=sys.stderr)
                return 1
            aid = c.execute(text("INSERT INTO accounts (thieftag, thieftag_lower, email, email_lower, password_hash,"
                                 " country, role, email_verified, created_at, updated_at) VALUES (:t, :tl, :e, :el, :p,"
                                 " :c, 'admin', 1, :n, :n) RETURNING id"),
                            {"t": tag, "tl": tag.lower(), "e": email, "el": email.lower(), "p": h, "c": cc,
                             "n": now()}).scalar()
            audit(c, None, "create_admin", f"account:{aid}")
        print(f"admin account {tag} created (id {aid})")
    elif args.cmd == "set-role":
        with db.tx() as c:
            n = c.execute(text("UPDATE accounts SET role = :r WHERE thieftag_lower = :t"),
                          {"r": args.role, "t": args.thieftag.lower()}).rowcount
            audit(c, None, "set_role", f"thieftag:{args.thieftag}", {"role": args.role})
        print("updated" if n else "no such account")
        return 0 if n else 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
