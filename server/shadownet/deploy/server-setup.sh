#!/bin/sh
# One-time (idempotent) server preparation, as root: packages, the service user, PostgreSQL, nginx, HTTPS, firewall.
# Touches nothing else on the machine (the existing services keep running; ufw only gets 80/443 added).
#   sudo DOMAIN=master.thiefrush.fo sh deploy/server-setup.sh
set -eu
DOMAIN=${DOMAIN:-master.thiefrush.fo}
here=$(cd "$(dirname "$0")" && pwd)

export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q nginx postgresql python3-venv certbot python3-certbot-nginx curl

id shadownet >/dev/null 2>&1 || useradd --system --home-dir /opt/shadownet --no-create-home --shell /usr/sbin/nologin shadownet
install -d -o root -g root -m 755 /opt/shadownet
install -d -o root -g shadownet -m 750 /etc/shadownet
install -d -o postgres -g postgres -m 700 /var/backups/shadownet

# PostgreSQL: role + database, peer authentication over the local socket (no password exists at all)
cd /
runuser -u postgres -- psql -tAc "SELECT 1 FROM pg_roles WHERE rolname = 'shadownet'" | grep -q 1 ||
    runuser -u postgres -- createuser shadownet
runuser -u postgres -- psql -tAc "SELECT 1 FROM pg_database WHERE datname = 'shadownet'" | grep -q 1 ||
    runuser -u postgres -- createdb -O shadownet -E UTF8 shadownet

env=/etc/shadownet/shadownet.env
if [ ! -f "$env" ]; then
    umask 027
    cat > "$env" <<CONF
# ShadowNet configuration (root:shadownet 0640). Secrets live only here, never in git.
SHADOWNET_DATABASE_URL=postgresql+psycopg://shadownet@/shadownet?host=/var/run/postgresql
SHADOWNET_PUBLIC_BASE_URL=https://$DOMAIN/shadownet
SHADOWNET_TRUST_PROXY=1
SHADOWNET_REQUIRE_APP_KEY=1
# SHADOWNET_APP_KEYS is written by deploy/set-app-key.sh
SHADOWNET_MAIL_MODE=smtp
SHADOWNET_MAIL_FROM="ShadowNet <noreply@$DOMAIN>"
# local postfix (deploy/mail-setup.sh); for a relay provider set host/port/user/password and STARTTLS=1
SHADOWNET_SMTP_HOST=127.0.0.1
SHADOWNET_SMTP_PORT=25
SHADOWNET_SMTP_STARTTLS=0
CONF
    chown root:shadownet "$env"
    chmod 640 "$env"
fi

# nginx
install -m 644 "$here/nginx-ratelimit.conf" /etc/nginx/conf.d/shadownet-ratelimit.conf
install -m 644 "$here/nginx-proxy.conf" /etc/nginx/shadownet-proxy.conf
if [ ! -f /etc/nginx/sites-available/shadownet ]; then
    sed "s/master\.thiefrush\.fo/$DOMAIN/" "$here/nginx-site.conf" > /etc/nginx/sites-available/shadownet
fi
ln -sf /etc/nginx/sites-available/shadownet /etc/nginx/sites-enabled/shadownet
# the distribution's placeholder site would answer for every name; nothing else is served here
[ -L /etc/nginx/sites-enabled/default ] && rm -f /etc/nginx/sites-enabled/default
nginx -t
systemctl enable --now nginx
systemctl reload nginx

if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
    ufw allow 80/tcp comment 'ShadowNet HTTP (ACME + redirect)'
    ufw allow 443/tcp comment 'ShadowNet HTTPS'
fi

# HTTPS (Let's Encrypt). No email registered: expiry notices are not needed, certbot.timer renews automatically.
if [ ! -d "/etc/letsencrypt/live/$DOMAIN" ]; then
    certbot --nginx -d "$DOMAIN" --non-interactive --agree-tos --register-unsafely-without-email --redirect
fi
systemctl enable --now certbot.timer 2>/dev/null || true
echo "server-setup done"
