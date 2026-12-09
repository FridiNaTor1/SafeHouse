#!/bin/sh
# Deploys this checkout's server/shadownet to the server and restarts the service (run on a dev machine).
#   SHADOWNET_SSH="ssh -F /path/to/ssh_config shadownet" server/shadownet/deploy/deploy.sh
# The SSH user needs sudo on the server. No secret is sent: the server keeps its own /etc/shadownet/shadownet.env.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
SSH=${SHADOWNET_SSH:?set SHADOWNET_SSH to the ssh command for the server, e.g. SHADOWNET_SSH="ssh USER@HOST"}
tar -C "$root" --exclude=__pycache__ --exclude=.pytest_cache -czf - shadownet deploy requirements.txt API.md |
    $SSH 'set -e; d=$(mktemp -d); trap "rm -rf $d" EXIT; tar -C "$d" -xzf -; sudo sh "$d/deploy/install-app.sh" "$d"'
