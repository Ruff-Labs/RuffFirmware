# Nano Every firmware

One PlatformIO project for every Arduino Nano in the system. All of them are Nano Everys except
the base station, which is a regular Nano (ATmega328P). Each board has its own
environment in `platformio.ini`, and each environment builds only its own folder under `src/`.

| Environment    | Board                               | Source              |
|----------------|-------------------------------------|---------------------|
| `sensor_node`  | Nano in the sensor unit             | `src/sensor_node/`  |
| `base_station` | Regular Nano on USB to the BeaglePlay | `src/base_station/` |
| `tree_node`    | Nano driving the light tree         | `src/tree_node/`    |
| `radio_test`   | Two Nanos, for a range test         | `src/radio_test/`   |

`sensor_node_test`, `base_station_test` and `tree_node_test` build the same sketches with extra
printouts for the bench (see [Test builds](#test-builds)). Flash the regular build again before a race.

## One-time setup

1. Install PlatformIO: the VS Code extension, or `pip install platformio` for the `pio` command.
   If `pio` is not on your PATH, use `~/.platformio/penv/bin/pio`.
2. Run every command below from this `nano/` folder.
3. The first build downloads the megaAVR toolchain and the RF24 library, so it needs internet.

## Flashing, in general

- Plug in **one Nano at a time** over USB, so PlatformIO uploads to the right board.
  To choose a port yourself, list them with `pio device list` and add `--upload-port <port>`.
- Upload: `pio run -e <environment> -t upload`
- Open the serial monitor (115200 baud): `pio device monitor`. Close it before the next upload,
  because it holds the port.
- Running `pio run` with no `-e` builds `sensor_node` and `base_station` (the default
  environments) without uploading them.

## Sensor node

The Nano in the sensor unit. It timestamps every change on the 6 sensor inputs and sends them
over the radio to the base station.

```sh
pio run -e sensor_node -t upload
pio device monitor        # optional: `status` and `help` commands
```

To see every sensor edge the moment it happens (no base station needed), flash
`sensor_node_test` instead.

Wiring:

| Pin    | Use                        |
|--------|----------------------------|
| D2     | Lane 1 BACK                |
| D3     | Lane 1 FORWARD             |
| D4     | Lane 1 ALIGN               |
| D5     | Lane 2 BACK                |
| D6     | Lane 2 FORWARD             |
| D7     | Lane 2 ALIGN               |
| D8     | Radio IRQ                  |
| D9/D10 | Radio CE / CSN             |
| D11-13 | Radio SPI (MOSI/MISO/SCK)  |

Inputs must be 0-5 V. A 12 V sensor output needs an optocoupler or a divider. Before the race,
check `ACTIVE_HIGH` and `INPUT_MODE` at the top of `src/sensor_node/main.cpp` against the
sensors you have.

## Base station

A **regular Nano** (ATmega328P), not an Every. It stays on USB to the BeaglePlay and relays
radio packets to it. Flash it from a laptop, then move it to the BeaglePlay.

```sh
pio run -e base_station -t upload
```

- **If the upload fails with `not in sync`:** the board has the old bootloader, which most clones
  have. In `platformio.ini`, under `[env:base_station]`, change `board = nanoatmega328new` to
  `board = nanoatmega328`, then upload again.
- **Clone driver:** clones use a CH340 USB chip. Recent macOS, Windows and Linux include its
  driver. If the board doesn't appear in `pio device list`, install the CH340 driver.
- **Wiring:** radio only (D9 CE, D10 CSN, D11-13 SPI). IRQ is not used. Power the radio from its
  own 3.3 V regulator: the regular Nano's 3V3 pin can supply even less current than the Every's.
- **On the BeaglePlay** it appears as `/dev/ttyUSB0`, and as `/dev/ruff-radio` once
  `scripts/setup.sh` has installed its udev rule. The rule covers FTDI (genuine Nano) and CH340
  (clone) boards.
- **Restarts:** a regular Nano restarts every time the port is opened, so it restarts when the
  BeaglePlay firmware starts. That is normal: it says hello again with a new boot ID.
- It sends binary frames, so the serial monitor shows unreadable output. That is expected.

## Light tree node

The Nano Every that drives the light tree through two 74HC595 boards (A and B), then MOSFETs,
then CAT5 to the tree. It has its own nRF24 radio and runs on its own power supply.

The BeaglePlay runs the start sequence. Every light change comes over the radio (through the base
station) as one packet holding the state of both boards, and the node latches both boards at
once, so the two greens come on at the same instant. Every 200 ms the node reports what it's
showing, and the BeaglePlay sends the state again if it doesn't match.

```sh
pio run -e tree_node -t upload
pio device monitor
```

Wiring:

| Nano pin | Goes to                          |
|----------|----------------------------------|
| D4       | Board A data (J3)                |
| D7       | Board B data (J3)                |
| D5       | Clock, both boards               |
| D6       | Latch, both boards               |
| 5V / GND | J3 pin 2 / pin 1, both boards    |
| D9/D10   | Radio CE / CSN                   |
| D11-13   | Radio SPI (MOSI/MISO/SCK)        |

Serial commands (type them in the monitor and press Enter; any build):

| Command              | Does                                                   |
|----------------------|--------------------------------------------------------|
| `test`               | Lights 1-12 one at a time and prints which each should be |
| `list`               | Prints the light numbers and names                     |
| `on <n>` / `off <n>` | Turns light `n` (1-12) on or off                       |
| `all on` / `all off` | Turns every light on or off                            |
| `status`             | Radio state and what the tree is showing               |

With the BeaglePlay running, a light you switch by hand is put back within about 200 ms, so stop
the firmware (`sudo systemctl stop firmware`) when testing lights by hand.

After flashing, run `test` first to check the mapping. `ACTIVE_LOW = true` in
`src/tree_node/main.cpp` (output low = light on) is the default. If every light is inverted, set
it to `false`. If a light is in the wrong place, change its board or bit in
`include/tree_lights.h`. The BeaglePlay uses the same file, so rebuild the firmware too.

## Test builds

| Build | Typed commands (any build) | Test build adds |
|---|---|---|
| `tree_node_test` | `on/off <1-12>`, `all on/off`, `test`, `list`, `status` | every light packet received, plus radio stats every 2 s |
| `sensor_node_test` | `status`, `help` | every sensor edge the moment it happens, plus radio stats |
| `base_station_test` | none (its USB carries binary frames) | readable text and the commands `lights <a> <b>`, `ping`, `status`, so a laptop stands in for the BeaglePlay |

Testing the tree with only a laptop: flash `base_station_test` on the base and keep it on USB,
power the tree node, then type `lights 63 0` (all of board A on) and `lights 0 0`. A mask is
0-63, bit n = 595 output Qn. **Don't plug a test build of the base station into the BeaglePlay.**

## Radio range test

Flash the same sketch on two Nanos that have radios, then test the link at the field before
relying on it.

```sh
pio run -e radio_test -t upload    # do this once for each Nano
```

- **Far end:** connect a jumper from D2 to GND. It only listens. Run it on battery.
- **Near end:** no jumper. Connect it to a laptop over USB and run `pio device monitor`.
  It prints sent, lost, and retry counts once a second.

Walk the far end around the ring. A few percent lost is fine. If losses go higher, or retries go
above about 3, move the base station, raise the antennas, or set `RF_POWER = RF24_PA_MAX` in
`include/rf24_setup.h`.

## Radio wiring (all radio Nanos)

SPI on D11 (MOSI), D12 (MISO), D13 (SCK), with CE on D9 and CSN on D10 (`include/rf24_setup.h`).
Power the PA/LNA module from its own 3.3 V regulator (the socket adapter board), not from the
Nano's 3V3 pin: it draws over 100 mA while sending.

## Troubleshooting

- **Upload can't find the board:** run `pio device list`, try another USB cable (some are
  charge-only), and close any open serial monitor.
- **"radio not answering":** check the radio wiring and its 3.3 V supply.
- **Wrong board flashed:** upload again with the correct `-e`. Each upload replaces the whole
  sketch.
