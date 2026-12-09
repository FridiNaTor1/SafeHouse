# ShadowNet server

SafeHouse's optional online service (accounts, Cross-Saves, leaderboards, trophies). Python 3 (FastAPI + uvicorn), PostgreSQL,
behind nginx with Let's Encrypt HTTPS. The client API is in [API.md](API.md).

Production: `https://master.thiefrush.fo/shadownet` (Ubuntu 26.04 VPS).

## Layout

- `shadownet/` the service: `app.py` (app + cleanup), `routes_*.py` (API), `pages.py` (the two browser pages emails
  link to), `db.py` (schema + migrations; portable SQL, SQLite for tests), `security.py` (argon2id, tokens),
  `mailer.py`, `games.py` (games, default boards, plausibility limits), `cli.py` (maintenance commands).
- `tests/` pytest suite (`SHADOWNET_TEST_DATABASE_URL` runs it against PostgreSQL).
- `deploy/` server scripts and units. **No secrets in this directory or anywhere in git**: the server's
  `/etc/shadownet/shadownet.env` (root:shadownet 0640) holds the app key and any SMTP credentials.

## Local tests

```sh
python3 -m venv build/venv && build/venv/bin/pip install -r server/shadownet/requirements-dev.txt
cd server/shadownet && ../../build/venv/bin/python -m pytest -q
```

## Server operations

| Task | Command |
|---|---|
| First setup (packages, user, DB, nginx, HTTPS, ufw 80/443) | `sudo DOMAIN=master.thiefrush.fo sh deploy/server-setup.sh` |
| Mail (postfix loopback-only + OpenDKIM), prints DNS records | `sudo DOMAIN=master.thiefrush.fo sh deploy/mail-setup.sh` |
| App key (stdin only) | `sudo sh deploy/set-app-key.sh < keyfile` (`--add` to rotate with overlap) |
| Deploy / update from a checkout | `SHADOWNET_SSH="ssh USER@HOST" server/shadownet/deploy/deploy.sh` |
| Create an admin (password from `SHADOWNET_ADMIN_PASSWORD` or stdin) | `python -m shadownet.cli create-admin --thieftag T --email E --country FO` |
| Promote / demote | `python -m shadownet.cli set-role --thieftag T --role admin` |
| Logs | `journalctl -u shadownet`, `/var/log/nginx/shadownet.access.log` (no query strings) |
| Backups | daily `pg_dump` at 03:30 UTC to `/var/backups/shadownet` (14 kept); restore with `pg_restore --clean --if-exists -d shadownet <file>` |
| Cleanup | hourly `shadownet-cleanup.timer` (expired tokens/codes, never-verified accounts after 7 days, ended bans) |

CLI commands run as the service user with its environment:
`sudo runuser -u shadownet -- sh -c 'set -a; . /etc/shadownet/shadownet.env; set +a; cd /opt/shadownet/app && /opt/shadownet/venv/bin/python -m shadownet.cli ...'`

The SMTP settings in the env file can point at a relay provider instead of the local postfix
(`SHADOWNET_SMTP_HOST/PORT/USER/PASSWORD`, `SHADOWNET_SMTP_STARTTLS=1`).

certbot edits `/etc/nginx/sites-available/shadownet` on the server (TLS lines + redirect); `server-setup.sh` does not
overwrite an existing site file.
