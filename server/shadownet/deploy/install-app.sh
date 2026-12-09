#!/bin/sh
# Installs / updates the ShadowNet code from an unpacked source directory, as root (deploy.sh calls it).
#   sudo sh deploy/install-app.sh /path/to/unpacked/server/shadownet
set -eu
src=$(cd "$1" && pwd)
base=/opt/shadownet

[ -x "$base/venv/bin/python" ] || python3 -m venv "$base/venv"
"$base/venv/bin/pip" install -q --disable-pip-version-check -r "$src/requirements.txt"

rm -rf "$base/app.new"
mkdir -p "$base/app.new"
cp -R "$src/shadownet" "$src/deploy" "$src/requirements.txt" "$base/app.new/"
[ -f "$src/API.md" ] && cp "$src/API.md" "$base/app.new/"
chown -R root:root "$base/app.new"
chmod -R u=rwX,go=rX "$base/app.new"
"$base/venv/bin/python" -m compileall -q "$base/app.new/shadownet"
rm -rf "$base/app.old"
[ -d "$base/app" ] && mv "$base/app" "$base/app.old"
mv "$base/app.new" "$base/app"

for u in shadownet.service shadownet-cleanup.service shadownet-cleanup.timer shadownet-backup.service shadownet-backup.timer; do
    install -m 644 "$base/app/deploy/$u" "/etc/systemd/system/$u"
done
systemctl daemon-reload

# schema migrations, as the service user with the service's environment
cd /
runuser -u shadownet -- sh -c "set -a; . /etc/shadownet/shadownet.env; set +a; cd $base/app && $base/venv/bin/python -m shadownet.cli migrate"

systemctl enable -q shadownet.service shadownet-cleanup.timer shadownet-backup.timer
systemctl start shadownet-cleanup.timer shadownet-backup.timer
systemctl restart shadownet.service
for i in 1 2 3 4 5 6 7 8 9 10; do
    if curl -fsS http://127.0.0.1:8787/v1/health; then echo; echo "install-app done"; exit 0; fi
    sleep 1
done
journalctl -u shadownet -n 50 --no-pager
exit 1
