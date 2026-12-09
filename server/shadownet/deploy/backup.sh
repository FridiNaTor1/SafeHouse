#!/bin/sh
# Daily custom-format dump of the shadownet database; keeps the newest 14. Runs as postgres.
# Restore: pg_restore --clean --if-exists -d shadownet /var/backups/shadownet/shadownet-<stamp>.dump
set -eu
dir=/var/backups/shadownet
umask 077
stamp=$(date -u +%Y%m%dT%H%M%SZ)
pg_dump -Fc -d shadownet -f "$dir/shadownet-$stamp.dump.part"
mv "$dir/shadownet-$stamp.dump.part" "$dir/shadownet-$stamp.dump"
ls -1t "$dir"/shadownet-*.dump | tail -n +15 | while read -r f; do rm -f -- "$f"; done
