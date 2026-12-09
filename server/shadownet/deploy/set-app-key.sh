#!/bin/sh
# Sets the official-build app key(s) from stdin, as root (never as an argument: no shell history / process list).
#   ... | sudo sh deploy/set-app-key.sh          replace all keys with the one on stdin
#   ... | sudo sh deploy/set-app-key.sh --add    add a key (rotation: old and new builds both work until removal)
set -eu
env=/etc/shadownet/shadownet.env
IFS= read -r key
case "$key" in *[!A-Za-z0-9_-]*|"") echo "the key must be URL-safe base64 characters" >&2; exit 2;; esac
old=$(sed -n 's/^SHADOWNET_APP_KEYS=//p' "$env")
if [ "${1:-}" = "--add" ] && [ -n "$old" ]; then new="$old,$key"; else new="$key"; fi
tmp=$(mktemp /etc/shadownet/.env.XXXXXX)
grep -v '^SHADOWNET_APP_KEYS=' "$env" > "$tmp" || true
printf 'SHADOWNET_APP_KEYS=%s\n' "$new" >> "$tmp"
chown root:shadownet "$tmp"
chmod 640 "$tmp"
mv "$tmp" "$env"
systemctl restart shadownet.service 2>/dev/null || true
echo "app keys set ($(printf '%s\n' "$new" | tr ',' '\n' | wc -l) active)"
