#!/usr/bin/env bash
# One-time board setup: install deps, build, install + start the services.
# Runs on the BeaglePlay or a Raspberry Pi 5 (Raspberry Pi OS Lite, 64-bit).
# Needs Debian 13 (trixie) or newer: the code uses the libgpiod v2 C++ API and Qt >= 6.5.
set -euo pipefail
cd "$(dirname "$0")/.."

IS_PI5=0
if grep -qa "Raspberry Pi 5" /proc/device-tree/model 2>/dev/null; then
    IS_PI5=1
    echo "Board: Raspberry Pi 5"
fi

# Bookworm and older have libgpiod v1 and Qt 6.4: stop now instead of failing halfway through the build
. /etc/os-release
if [ "${VERSION_ID:-99}" -lt 13 ] 2>/dev/null; then
    echo "This needs Debian 13 (trixie) or newer, this board has ${PRETTY_NAME:-an unknown OS}." >&2
    echo "Flash a trixie-based image (on a Pi: Raspberry Pi OS Lite 64-bit, trixie)." >&2
    exit 1
fi

# GPIO defaults for /etc/ruff/firmware.env. On the Pi 5 the 40-pin header is gpiochip0 and the
# line number is the BCM GPIO number (GPIO17 = line 17).
if [ "$IS_PI5" = 1 ]; then
    GPIO_CHIP=gpiochip0
else
    GPIO_CHIP=gpiochip2
fi

sudo apt update
sudo apt install -y \
    build-essential cmake git pkg-config \
    libgpiod-dev gpiod \
    libcurl4-openssl-dev \
    qt6-base-dev qt6-declarative-dev qt6-qpa-plugins \
    qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
    qml6-module-qtquick-templates qml6-module-qtqml-workerscript \
    qml6-module-qtquick-virtualkeyboard qt6-virtualkeyboard-plugin

# Supabase settings (optional; without this file the firmware saves to CSV only)
if [ ! -f /etc/ruff/firmware.env ]; then
    sudo mkdir -p /etc/ruff
    sudo tee /etc/ruff/firmware.env >/dev/null <<ENV
# Fill these in, then: sudo systemctl restart firmware
SUPABASE_URL=
SUPABASE_KEY=
BOARD_ID=
# Optional: also send race status to a GUI running on a laptop (its IPv4 address)
GUI_HOST=
# Sensors: radio (sensor node via the base station on USB) or gpio (wired to this board's pins)
RUFF_SENSORS=radio
# GPIO chip for RUFF_SENSORS=gpio (line numbers are LANE_PINS in GpioSensors.cpp)
RUFF_GPIO_CHIP=$GPIO_CHIP
RUFF_RADIO_DEV=/dev/ruff-radio
# Microseconds added to every radio sensor time, from the accuracy test in the README
RUFF_RADIO_OFFSET_US=0
# Judge remote: GPIO chip and lines from \`gpioinfo\` (ready,start,stop,reset,abort).
# Off for now: the GUI's Remote screen is the remote. To turn on the hardware remote, uncomment
# these three lines. Pi 5: GPIO5,6,13,19,26 = header pins 29,31,33,35,37, GND on pin 39.
# ACTIVE_LOW: 1 = pressed pulls the line to GND (wired buttons), 0 = pressed drives it to 3.3 V
# (most RF receivers). On a Pi 5, keep off GPIO0/1 (a HAT+'s ID EEPROM) and any pins your HAT uses.
#RUFF_REMOTE_CHIP=$GPIO_CHIP
#RUFF_REMOTE_LINES=5,6,13,19,26
#RUFF_REMOTE_ACTIVE_LOW=1
ENV
    sudo chmod 600 /etc/ruff/firmware.env
    echo "Edit /etc/ruff/firmware.env to enable Supabase upload"
fi

# The base station (an Arduino Nano Every on USB) always appears as /dev/ruff-radio,
# whatever ttyUSB number it gets. Plug in only the base station: the sensor and tree nodes run
# on their own power and talk to it by radio.
# The last line is the Nano Every; the FTDI and CH340 lines are for a regular Nano. A clone's CH340 ID is shared by other USB-serial
# adapters, so don't leave another one plugged into the board.
sudo tee /etc/udev/rules.d/99-ruff-radio.rules >/dev/null <<'UDEV'
SUBSYSTEM=="tty", ATTRS{idVendor}=="0403", ATTRS{idProduct}=="6001", SYMLINK+="ruff-radio"
SUBSYSTEM=="tty", ATTRS{idVendor}=="1a86", ATTRS{idProduct}=="7523", SYMLINK+="ruff-radio"
SUBSYSTEM=="tty", ATTRS{idVendor}=="2341", ATTRS{idProduct}=="0058", SYMLINK+="ruff-radio"
UDEV
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=tty

# Build before enabling the services, otherwise they start with no binaries
./scripts/build.sh

# Install the unit files pointed at this repo and user
./scripts/install-services.sh

# A desktop session holds the screen, and the GUI then can't draw on it (it runs without one)
if [ "$IS_PI5" = 1 ] && systemctl is-enabled --quiet display-manager 2>/dev/null; then
    echo "WARNING: a desktop is set to start at boot and will take the screen from the GUI."
    echo "         Use Raspberry Pi OS Lite, or turn the desktop off with:"
    echo "           sudo systemctl set-default multi-user.target && sudo reboot"
fi

sudo systemctl enable --now firmware gui
