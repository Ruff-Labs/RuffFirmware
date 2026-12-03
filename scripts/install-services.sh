#!/usr/bin/env bash
# Install systemd/*.service for this board, then reload systemd. Called by setup.sh and update.sh.
# Works on the BeaglePlay and the Raspberry Pi 5: the unit files say /home/debian/project and
# User=debian as placeholders, which become this repo's path and the user running the script.
set -euo pipefail
cd "$(dirname "$0")/.."

REPO="$(pwd)"
RUN_USER="${SUDO_USER:-$(id -un)}"
RUN_GROUP="$(id -gn "$RUN_USER")"

for f in systemd/*.service; do
    sed -e "s|/home/debian/project|$REPO|g" \
        -e "s|^User=debian$|User=$RUN_USER|" \
        -e "s|^Group=debian$|Group=$RUN_GROUP|" \
        "$f" | sudo tee "/etc/systemd/system/$(basename "$f")" >/dev/null
done

# The GUI draws straight to the screen (eglfs). Boards with more than one DRM card (the Pi 5 has
# the 3D GPU and the display controller as separate cards) need to be told which one has the
# screen, or Qt picks the GPU and shows nothing. Find the card that has display connectors and
# use its /dev/dri/by-path name, which stays the same even if the card numbers swap at boot.
sudo mkdir -p /etc/ruff
KMS_DEV=""
for card in /sys/class/drm/card[0-9]*; do
    name="$(basename "$card")"
    [[ "$name" == *-* ]] && continue                       # a connector, not a card
    compgen -G "/sys/class/drm/$name-*" >/dev/null || continue   # no connectors: GPU only
    KMS_DEV="/dev/dri/$name"
    for link in /dev/dri/by-path/*-card; do
        [ -e "$link" ] && [ "$(readlink -f "$link")" = "$KMS_DEV" ] && KMS_DEV="$link" && break
    done
    break
done
if [ -n "$KMS_DEV" ]; then
    echo "{ \"device\": \"$KMS_DEV\" }" | sudo tee /etc/ruff/eglfs-kms.json >/dev/null
    echo "QT_QPA_EGLFS_KMS_CONFIG=/etc/ruff/eglfs-kms.json" | sudo tee /etc/ruff/gui.env >/dev/null
    echo "GUI display: $KMS_DEV"
else
    sudo rm -f /etc/ruff/gui.env
    echo "GUI display: no display card found, Qt will pick one (is the screen plugged in?)"
fi

sudo systemctl daemon-reload
