# System overview

What the parts of the race system are and how they talk to each other. This is a summary to
build on. Details for the radio nodes are in [node-software.md](node-software.md), the
database in [supabase-schema.md](supabase-schema.md) (setup steps: [supabase-setup.md](supabase-setup.md)),
and sensor testing in [sensor-test-plan.md](sensor-test-plan.md).

> TODO (expand): photos, a wiring diagram for the head table, a setup checklist for race day.

## The parts

| Part | Hardware | Software | Role |
|---|---|---|---|
| **BeaglePlay** | BeaglePlay board + touchscreen | `firmware` (C++) and `gui` (Qt/QML), started by systemd | The brain: race state machine, timing, results |
| **Base station** | Nano + nRF24, on the BeaglePlay's USB | `nano/src/base_station` | Radio relay between the BeaglePlay and the nodes |
| **Sensor node** | Nano Every + nRF24, battery | `nano/src/sensor_node` | Timestamps the lane sensors (BACK, FORWARD, ALIGN per lane) |
| **Tree node** | Nano Every + nRF24 + two 74HC595 boards | `nano/src/tree_node` | Drives the start light tree |
| **Judge remote** | RF keyfob + receiver on BeaglePlay GPIO | `firmware/src/remote` | READY, START, STOP, RESET, ABORT |
| **Website** | separate repo (Ruff-Labs org) | — | Shows race results from Supabase |

## How they connect

```
                         ┌──────────── BeaglePlay ────────────┐
 judge remote ──RF──▶ receiver ──GPIO──▶ firmware ◀──UDP──▶ GUI (touchscreen)
                         │                  │                   │
                         │                  ├──▶ CSV backup     │
                         │                  └──▶ Supabase ──▶ website
                         │                  │
                         └──────────────────┼─────────────────┘
                                         USB serial
                                            │
                                      base station
                                       ╱         ╲  2.4 GHz radio
                               sensor node      tree node
```

| Link | Between | How | What goes over it |
|---|---|---|---|
| Radio | base ↔ sensor node | nRF24, auto-ack + retries | Sensor edges, heartbeats, clock-sync pings |
| Radio | base ↔ tree node | nRF24, auto-ack + retries | Light state down, tree status up |
| USB serial | BeaglePlay ↔ base | 115200 baud, COBS frames with CRC | All radio traffic, plus base-station clock and ack times |
| GPIO | receiver → BeaglePlay | one line per button | Remote presses, timestamped by the kernel |
| UDP 5555 | firmware → GUI | `RaceStatus` every 50 ms and on every state change | What the screens show |
| UDP 5556 | GUI → firmware | commands | Remote-screen buttons, race setup, Wi-Fi, restart |
| HTTPS | firmware → Supabase | background upload, retries | Race results |

## Who decides what

- **The BeaglePlay firmware owns the race.** The state machine decides every light and every time.
- **The nodes only report and obey.** The sensor node reports what its inputs did and when. The
  tree node shows what it's told.
- **The remote and the GUI's Remote screen are the same input.** The state machine can't tell
  them apart.
- **The GUI only displays and sends commands.** It never decides anything about the race.

## A heat, start to finish

| Race state | What happens | Who's involved |
|---|---|---|
| **Idle** | Align lights show which dogs are in position | sensor node → firmware → tree |
| **Ready** | Judge presses READY; center light on | remote → firmware → tree |
| **Sequence** | Judge presses START; blue → yellow → yellow, 1 s each. A beam break now = false start (red light) | remote, firmware, tree, sensor node |
| **Running** | Both greens; the clock runs; passes are timed from sensor timestamps | firmware, sensor node, GUI |
| **Finished** | Winner's green stays on; result saved to CSV and uploaded | firmware, GUI, Supabase |
| **Reset / Reset Race** | Heat or whole race cleared; lights off | remote or GUI → firmware → tree |

> TODO: rules for false starts and reruns. Answer the open questions in `Remote.hpp`
> (does RESET clear READY? Will the remote have only 3 buttons?).

## Timing, in one paragraph

Sensor times come from the sensor node's own clock. The BeaglePlay tracks that clock against the
base station's clock (sync pings) and the base station's against its own (hellos), so every edge
gets the exact moment it happened, even if it arrives late. Remote STOP presses are timestamped
by the BeaglePlay's kernel. The start (green) is currently the moment the BeaglePlay sends it.
The tree's ack time is also available for a more exact start.

> TODO: measured accuracy numbers once the hardware tests are done.

## What happens when something drops out

| Failure | What the system does |
|---|---|
| Sensor node out of range / off | GUI shows **Sensors offline** and a heat can't start. Mid-heat, edges are kept and sent late with their original times. |
| Tree node out of range / off | Firmware logs "tree OFFLINE" and keeps resending the current lights about once a second. When the tree comes back, it gets the current state. |
| Base station unplugged | Both nodes show offline. The serial port is reopened automatically when it's plugged back in. |
| No internet | Results are saved to CSV and uploaded later. |
| Firmware crash | systemd restarts it within 2 s. |

> TODO: does the GUI show the tree's online state? (Not yet. It's only in the firmware log.)

## Configuration

`/etc/ruff/firmware.env` on the board:
- Supabase settings
- `RUFF_SENSORS` and `RUFF_RADIO_DEV`: sensor source and the base station's port
- `RUFF_RADIO_OFFSET_US`: sensor time calibration
- `RUFF_REMOTE_CHIP`, `RUFF_REMOTE_LINES` and `RUFF_REMOTE_ACTIVE_LOW`: the remote's receiver
- `GUI_HOST`: also send race status to a laptop GUI

## Where the code is

| Folder | Contents |
|---|---|
| `firmware/` | BeaglePlay firmware + test programs (`tree_test`, `remote_test`, `radio_monitor`) |
| `gui/` | Qt touchscreen app |
| `common/` | Shared firmware ↔ GUI protocol |
| `nano/` | The three Nano sketches + shared radio headers |
| `scripts/`, `systemd/` | Board setup and services |
| `tests/` | Unit tests (fake hardware, run on a laptop) |
| `docs/` | This and the other docs |
