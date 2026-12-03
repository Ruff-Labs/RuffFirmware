#!/usr/bin/env bash
# Pull latest code, rebuild, reinstall service files, restart.
set -euo pipefail
cd "$(dirname "$0")/.."
git pull --ff-only
./scripts/build.sh

# Reinstall the unit files (picks up changes), pointed at this repo and user
./scripts/install-services.sh
sudo systemctl restart firmware gui
