#!/bin/sh
# Send-only mail for ShadowNet, as root: postfix listening on loopback only + OpenDKIM signing for $DOMAIN.
# Prints the DNS records the domain owner must add (SPF, DKIM, DMARC) and the reverse DNS to set at the host.
#   sudo DOMAIN=master.thiefrush.fo sh deploy/mail-setup.sh
set -eu
DOMAIN=${DOMAIN:-master.thiefrush.fo}
SELECTOR=${SELECTOR:-shadownet}

export DEBIAN_FRONTEND=noninteractive
echo "postfix postfix/mailname string $DOMAIN" | debconf-set-selections
echo "postfix postfix/main_mailer_type select Internet Site" | debconf-set-selections
apt-get install -y -q postfix opendkim opendkim-tools

# postfix: nothing reachable from outside, IPv4 only (one reverse DNS entry to maintain), opportunistic TLS out
postconf -e "myhostname = $DOMAIN" "myorigin = $DOMAIN" "mydestination = localhost" \
    "inet_interfaces = loopback-only" "inet_protocols = ipv4" "mynetworks = 127.0.0.0/8" \
    "smtp_tls_security_level = may" "smtp_tls_loglevel = 1" \
    "milter_default_action = accept" "milter_protocol = 6" \
    "smtpd_milters = inet:127.0.0.1:8891" "non_smtpd_milters = inet:127.0.0.1:8891"

# OpenDKIM
keydir=/etc/opendkim/keys/$DOMAIN
install -d -o opendkim -g opendkim -m 750 /etc/opendkim /etc/opendkim/keys "$keydir"
if [ ! -f "$keydir/$SELECTOR.private" ]; then
    opendkim-genkey -b 2048 -h sha256 -d "$DOMAIN" -s "$SELECTOR" -D "$keydir"
    chown opendkim:opendkim "$keydir/$SELECTOR.private" "$keydir/$SELECTOR.txt"
    chmod 600 "$keydir/$SELECTOR.private"
fi
cat > /etc/opendkim.conf <<CONF
# ShadowNet: sign mail from $DOMAIN (deploy/mail-setup.sh)
Syslog                  yes
UMask                   007
Mode                    s
Canonicalization        relaxed/simple
Domain                  $DOMAIN
Selector                $SELECTOR
KeyFile                 $keydir/$SELECTOR.private
Socket                  inet:8891@127.0.0.1
PidFile                 /run/opendkim/opendkim.pid
UserID                  opendkim
OversignHeaders         From
TrustAnchorFile         /usr/share/dns/root.key
CONF
systemctl enable -q opendkim postfix
systemctl restart opendkim
systemctl restart postfix

ip4=$(curl -4 -fsS https://ifconfig.me 2>/dev/null || hostname -I | awk '{print $1}')
dkim=$(grep -o '"[^"]*"' "$keydir/$SELECTOR.txt" | tr -d '"\n')
cat <<MSG

=== DNS records to add (zone thiefrush.fo) ===
$DOMAIN.                 TXT  "v=spf1 ip4:$ip4 -all"
$SELECTOR._domainkey.$DOMAIN.  TXT  "$dkim"
_dmarc.$DOMAIN.          TXT  "v=DMARC1; p=quarantine; adkim=s; aspf=s"
=== reverse DNS (PTR) at the VPS provider ===
$ip4  ->  $DOMAIN
MSG
