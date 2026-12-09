# RuffLabs Source Code

Board firmware and touchscreen GUI. Part of the [Ruff-Labs](https://github.com/Ruff-Labs) GitHub
org; the website that shows race results is a separate repo there.

| Folder      | What it is                                              | Builds on            |
|-------------|---------------------------------------------------------|----------------------|
| `firmware/` | Sensors, light tree, remote, timer, race DB (`firmware`, `remote_test`; `tree_test` and `radio_monitor` also build on a Mac) | BeaglePlay only (needs libgpiod v2) |
| `gui/`      | Qt 6 / QML touchscreen app                              | Mac, Windows, board  |
| `common/`   | Shared headers (`protocol.h`)                           | everywhere           |
| `nano/`     | Arduino Nano sketches: sensor node, base station, light tree node, radio range test | PlatformIO |
| `scripts/`  | `setup.sh`, `build.sh`, `update.sh` for the board        | board                |
| `systemd/`  | Services that start firmware + GUI on boot              | board                |
| `tests/`    | Unit tests for the firmware logic (fake hardware)       | Mac, Linux           |

Everything builds from the **top-level** `CMakeLists.txt`. On Mac/Windows CMake prints
`libgpiodcxx not found, skipping firmware and remote_test`. That's expected: the GUI,
`radio_monitor` and `tree_test` still get built. The Nano sketches build separately with PlatformIO (below).

---


BEAGLE BOARD CRED CHANGE LATER FOR NOW ITS
user_name = debian
user_pass = rufflab

## Running the GUI on a Mac

Requires Qt **6.5 or newer** and CMake.

```bash
# one time
xcode-select --install          # compiler, if you don't have it
brew install qt cmake

# build (from the repo root)
cmake -B build -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build --parallel

# run
open build/gui/race_gui.app
# or, to see console output / QML errors:
./build/gui/race_gui.app/Contents/MacOS/race_gui
```

After changing code or QML, just run `cmake --build build --parallel` again (QML is compiled into
the app through `resources.qrc`, so you need to rebuild after QML changes too).

## Running the unit tests (Mac / Linux)

`tests/` checks the Timer, the race state machine and the CSV/Supabase code on a laptop: the
light tree, sensors and remote are faked, and races run on a simulated clock (the whole suite
takes well under a second). Same build as above, then:

```bash
cmake --build build --target unit_tests --parallel
ctest --test-dir build --output-on-failure     # or ./build/tests/unit_tests [name filter]
```

Run them before pushing firmware changes. They're skipped on Windows (the database code is
POSIX-only) and not built on the board (`scripts/build.sh` turns them off).

## Running the GUI on Windows

Requires Qt **6.5 or newer** with the MSVC compiler.

1. Install **Visual Studio 2022** (Community is fine) with the *Desktop development with C++*
   workload.
2. Install Qt with the [Qt Online Installer](https://www.qt.io/download-qt-installer). Under
   *Qt → 6.x.x*, select **MSVC 2022 64-bit**. Also select *Developer and Designer Tools → CMake*
   and *Qt Creator*.

**Easiest: Qt Creator.** *File → Open File or Project* → choose the **repo-root**
`CMakeLists.txt`. Don't use `gui/CMakeLists.txt`, because it depends on `common/` from the root.
Pick the *Desktop Qt 6.x.x MSVC2022 64bit* kit, then press the green ▶ Run button.

**Command line**: open *x64 Native Tools Command Prompt for VS 2022* and run these from the repo root
(change `6.8.0` to whatever version you installed):

```bat
cmake -B build -DCMAKE_PREFIX_PATH=C:\Qt\6.8.0\msvc2022_64
cmake --build build --config Release

:: Qt's DLLs have to be findable when the exe runs
set PATH=C:\Qt\6.8.0\msvc2022_64\bin;%PATH%
build\gui\Release\gui.exe
```

If the window never appears, run it from the prompt and read the QML error it prints.

---

## Running on the board (BeaglePlay or Raspberry Pi 5)

Requires **Debian 13 (trixie) or newer** on the board. The code uses the libgpiod v2 C++ API and
Qt ≥ 6.5, and older Debian images don't have them. `setup.sh` stops early if the OS is too old.

### Raspberry Pi 5 instead of the BeaglePlay

The same scripts work on a Pi 5. The differences:

- **OS:** flash **Raspberry Pi OS Lite (64-bit), trixie** with Raspberry Pi Imager, and set the
  username, Wi-Fi and SSH there. Use Lite: a desktop takes the screen and the GUI can't draw.
  `ssh <your-user>@<board-ip>` instead of `debian@`; the services run as whoever runs `setup.sh`.
- **GPIO:** the 40-pin header is `gpiochip0`, and line numbers are BCM GPIO numbers (GPIO17 =
  line 17, check with `gpioinfo`). `setup.sh` fills in `gpiochip0` on a Pi 5.
- **HAT+:** a HAT+ uses GPIO0/1 (ID EEPROM) and whatever pins its own job needs. Check its pinout
  before picking `RUFF_REMOTE_LINES`. The remote receiver must be 3.3 V, same as on the BeaglePlay.
- **Judge remote pins:** for now there's no hardware remote: the GUI's Remote screen does
  READY/START/STOP/RESET/ABORT. When one is connected, these are the pins to use. `setup.sh` writes
  them commented out in `/etc/ruff/firmware.env`; uncomment them to turn the remote on:

  | Button | GPIO | Header pin |
  |---|---|---|
  | READY | GPIO5 | 29 |
  | START | GPIO6 | 31 |
  | STOP | GPIO13 | 33 |
  | RESET | GPIO19 | 35 |
  | ABORT | GPIO26 | 37 |
  | GND | — | 39 |

  **Wired buttons:** connect each button between its pin and GND, with `RUFF_REMOTE_ACTIVE_LOW=1`
  (the default). The firmware turns on the Pi's internal pull-ups, so no resistors are needed.
  **RF receiver:** power it from 3.3 V (pin 1) and GND, wire its outputs D0–D4 to the same pins,
  use momentary (not latching) mode, and set `RUFF_REMOTE_ACTIVE_LOW=0` if its outputs go high
  when a button is pressed. These pins are clear of the wired-sensor pins (GPIO7–12).
  Check them against your HAT's pinout. `setup.sh` only writes `firmware.env` if it doesn't exist
  yet, so on a board that's already set up, add the three `RUFF_REMOTE_*` lines by hand.
  Then `sudo systemctl restart firmware`.
- **Screen:** the Pi 5 has two display cards; `install-services.sh` finds the one with the screen
  and writes `/etc/ruff/gui.env`. Plug the screen in before running `setup.sh`, or re-run
  `./scripts/update.sh` after plugging it in.
- **Power:** use the official 27 W (5 V 5 A) supply. With a weaker one the Pi limits USB current.

> Clone the repo anywhere (e.g. `~/RuffFirmware`). `setup.sh` and `update.sh` point the systemd
> services at wherever it is. If you move the clone, re-run `./scripts/update.sh` from the new spot.

### First-time setup

```bash
ssh debian@<board-ip>
git clone https://github.com/Ruff-Labs/<this-repo>.git ~/RuffFirmware
cd ~/RuffFirmware
./scripts/setup.sh
```

`setup.sh` does everything once:
1. `apt install`s the compiler, CMake, libgpiod, libcurl, and Qt/QML packages
2. creates `/etc/ruff/firmware.env` (Supabase and sensor radio settings, see below) and the udev
   rule that names the radio base station `/dev/ruff-radio`
3. builds into `build/` (`scripts/build.sh`)
4. installs `systemd/*.service` and starts **firmware** and **gui**, which also start on every boot
   (the GUI comes up right away; it doesn't wait for WiFi or the firmware)

### Wi-Fi from the touchscreen

Settings → Wi-Fi: type the network name + password (an on-screen keyboard comes up) and tap
Connect. The firmware joins it with `nmcli`, so the board image needs **NetworkManager**: check
once with `nmcli -v`. If it's missing, the Settings screen says so. A static IP / gateway / DNS
is optional (blank = automatic). NetworkManager remembers the network for the next boot.

Settings → Restart restarts the firmware and GUI services (a few seconds), for when something's stuck.

### Radio: sensor node and light tree (Nano Every + nRF24)

Neither the sensors nor the light tree are wired to the BeaglePlay. The sensors connect to a
**sensor node** (a Nano Every with an nRF24L01+ PA/LNA radio, on battery), and the tree's two
74HC595 boards to a **tree node** (the same). Both talk to a **base station** (a regular Arduino
Nano + radio) on USB to the BeaglePlay.

```
sensor node --2.4 GHz--> base station <--USB--> BeaglePlay  (/dev/ruff-radio)
tree node  <--2.4 GHz--> base station
```

The BeaglePlay runs the race and the start sequence. Every light change is one radio packet with
the state of both boards, latched at once (so both greens come on at the same instant). The tree
reports what it's showing every 200 ms, and the BeaglePlay resends if it missed one. Which light is
on which 595 output is in `nano/include/tree_lights.h`, shared by both ends.

**Wiring, the same on every Nano:** radio on SPI (D11 MOSI, D12 MISO, D13 SCK), CE on D9 and
CSN on D10. On the sensor node, IRQ also goes to D8. Power the PA/LNA module from the socket adapter
board's own 3.3 V regulator, not the Nano's 3V3 pin: it draws over 100 mA when sending, and a
module that resets or loses packets is almost always under-powered.

**Sensor node inputs** (0-5 V only; a 12 V sensor output needs an optocoupler or a divider):

| Pin | Lane 1  | Pin | Lane 2  |
|-----|---------|-----|---------|
| D2  | BACK    | D5  | BACK    |
| D3  | FORWARD | D6  | FORWARD |
| D4  | ALIGN   | D7  | ALIGN   |

Active-high by default; change `ACTIVE_HIGH` / `INPUT_MODE` in `nano/src/sensor_node/main.cpp` to
match the sensors. Lane 2 is off in `LANE_ENABLED` (`firmware/src/sensors/SensorEvents.hpp`) until
it's wired.

**Tree node wiring:** D4 board A data, D7 board B data, D5 clock (both), D6 latch (both), plus the
radio as above.

**Flashing** ([PlatformIO](https://platformio.org/install/cli), on a laptop, one Nano on USB at a time):

```bash
cd nano
pio run -e sensor_node  -t upload    # the Nano in the sensor unit
pio run -e tree_node    -t upload    # the Nano in the light tree
pio run -e base_station -t upload    # the Nano that plugs into the BeaglePlay
pio device monitor                   # typed commands (sensor/tree node): status, help, ...
```

**Test builds.** The sensor and tree nodes each have three builds of the same sketch. Flash a
test build for the bench, then flash the regular one again:

| Node | Regular (race) | Nano test: radio off | Pi full-system test: radio on |
|---|---|---|---|
| Sensors | `sensor_node` | `sensor_node_test`: prints every sensor edge the moment it happens, with nothing else powered | `sensor_node_system`: sends to the Pi like a race and prints every edge plus radio stats every 2 s. Run `radio_monitor` (or the firmware) on the Pi |
| Tree | `tree_node` | `tree_node_test`: only your typed commands switch the lights, so the Pi can't undo them | `tree_node_system`: the Pi switches the lights and the Nano prints every light packet plus radio stats every 2 s. Run `tree_test` (or the firmware) on the Pi |

Typed commands, every build: tree `on/off <n>`, `all on/off`, `test`, `groups`, `reds`, `blues`,
`yellows`, `greens`, `whites`, `align`, `list`, `status`; sensors `status`, `help`.

`base_station_test`: readable text instead of binary frames, with the commands `lights <a> <b>`,
`ping`, `status`, so a laptop stands in for the Pi.

Testing the radio with only a laptop: flash `base_station_test` on the base and keep it on USB,
power the tree node, then type `lights 63 0` (all of board A on) and `lights 0 0`. A mask is
0-63, bit n = 595 output Qn. **Don't plug a test build of the base station into the BeaglePlay.**

**Range test first.** Flash `pio run -e radio_test -t upload` on both Nanos. Jumper D2 to GND on
the far one and run it on battery. Watch the near one with `pio device monitor` while you walk the
far one round the ring. Losses of a few % are fine (the node resends, so nothing is lost, only
late), but if losses are steady or there are more than ~3 retries per packet, move the base station
or raise the antennas.

**Checking the link on the board:**

```bash
sudo systemctl stop firmware
./build/firmware/radio_monitor       # every sensor change and pass, + a status line every 2 s
./build/firmware/tree_test           # each light on for 0.6 s, its name printed, + whether the tree acked
./build/firmware/tree_test seq       # a mock start: ready, blue, yellow, yellow, both greens
sudo systemctl start firmware
```

`ONLINE` needs the base station plugged in, the sensor node on, and about 3 s for the clocks to
sync. When the link is down, the GUI shows **Sensors offline** and a heat can't start. If it drops
during a heat, the heat goes on: the node keeps every edge and resends it with its original time,
so the passes appear late but timed correctly.

**Accuracy.** The node timestamps each edge itself. The BeaglePlay tracks the node's and the base
station's clocks (offset and drift: the Nano Every has no crystal), so a sensor time is accurate to
well under 1 ms in the simulations, and splits within one lane are exact. There is a small fixed
delay on the USB link (about 0.3-1 ms). To measure it, wire one push button to both a sensor node
input and a spare BeaglePlay GPIO, press it ~100 times, and compare the times. Put the average
difference (BeaglePlay minus radio, in microseconds) in `RUFF_RADIO_OFFSET_US` in
`/etc/ruff/firmware.env`.

`RUFF_SENSORS=gpio` in `/etc/ruff/firmware.env` switches back to sensors wired straight to the
BeaglePlay (pins in `firmware/src/sensors/GpioSensors.cpp`).

### Supabase upload (optional)

Without this, races are only saved to `data/UFLI_races.csv`. To turn on uploading:

```bash
sudo nano /etc/ruff/firmware.env      # fill in SUPABASE_URL, SUPABASE_KEY (anon key), BOARD_ID
sudo systemctl restart firmware
```

Step by step, from a new Supabase project to the first upload: [docs/supabase-setup.md](docs/supabase-setup.md).
The table itself: [docs/supabase-schema.md](docs/supabase-schema.md).

### Watching / driving the board from a laptop GUI

The firmware and GUI talk over UDP (`common/include/common/protocol.h`): status to the GUI on
port 5555, commands to the firmware on 5556. On the board both sides use 127.0.0.1. To use a
GUI on a laptop instead:

```bash
# on the board: also send status to the laptop
echo "GUI_HOST=<laptop-ip>" | sudo tee -a /etc/ruff/firmware.env && sudo systemctl restart firmware
# on the laptop: send commands to the board
RUFF_BOARD_HOST=<board-ip> ./build/gui/race_gui.app/Contents/MacOS/race_gui
```

Build the GUI and firmware from the same commit: the GUI ignores status packets from a
different protocol version (and logs it once).

### Updating the board after pushing changes

```bash
cd ~/RuffFirmware
./scripts/update.sh      # git pull, rebuild, reinstall service files, restart both
```

`update.sh` doesn't install packages. If a pull adds one to `setup.sh` (like the on-screen
keyboard, `qml6-module-qtquick-virtualkeyboard qt6-virtualkeyboard-plugin`), install it by hand
or re-run `./scripts/setup.sh`. The same goes for the `/dev/ruff-radio` udev rule: re-running
`setup.sh` adds it (it leaves an existing `/etc/ruff/firmware.env` alone; without `RUFF_SENSORS`
in it the firmware uses the radio).

To rebuild local edits without pulling, run `./scripts/build.sh && sudo systemctl restart firmware gui`.

### Checking on it

```bash
systemctl status firmware gui         # running? crashed?
journalctl -u firmware -f             # live firmware log (Ctrl+C to quit)
journalctl -u gui -f                  # live GUI log
sudo systemctl restart firmware       # or: stop / start
```

Both services restart on their own if they crash.

### Running things by hand (debugging)

Stop the service first, otherwise two copies fight over the GPIO pins and the display:

```bash
sudo systemctl stop firmware gui

# firmware: needs sudo for /dev/gpiochip*; load the Supabase env if you want uploads
sudo bash -c 'set -a; source /etc/ruff/firmware.env; set +a; ./build/firmware/firmware'

# light tree check over the radio: each light on for 0.6 s, its name printed (`seq` for a mock start)
./build/firmware/tree_test

# judge remote: every press printed (exactly one line per press); --lights also drives the tree
sudo ./build/firmware/remote_test
sudo ./build/firmware/remote_test --lights

# GUI straight on the screen (no desktop)
QT_QPA_PLATFORM=eglfs ./build/gui/gui
#   blank/black screen? try:  QT_QPA_PLATFORM=linuxfb ./build/gui/gui

sudo systemctl start firmware gui     # put things back when done
```

---

## Race data
Races are saved to `data/UFLI_races.csv` on the board (backup) and uploaded to Supabase.
See [docs/supabase-schema.md](docs/supabase-schema.md) for the table and board config.
