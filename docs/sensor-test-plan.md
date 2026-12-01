# Sensor test plan

How to check the lane sensors, from the bare sensor up to a full heat. The sensors connect to
the **sensor node** (Nano Every + nRF24, `nano/src/sensor_node`). It timestamps every change and
sends it by radio to the base station on the BeaglePlay's USB. The BeaglePlay turns the
changes into passes (`firmware/src/sensors/SensorEvents.cpp`) and runs the race.

```
sensors --wires--> sensor node --2.4 GHz--> base station --USB--> BeaglePlay (/dev/ruff-radio)
```

Work through the phases in order. Each one assumes the one before it passed. Log results in the
[Results log](#results-log) at the bottom.

> Status (2026-12-01): none of this has been run on hardware yet. Only lane 1 is wired, and lane
> 2 is off in `LANE_ENABLED` (`firmware/src/sensors/SensorEvents.hpp`).

---

## 0. Configuration (fill in before testing)

| Item | Value | Notes |
|---|---|---|
| Sensor part number | ________ | NPN or PNP output? Sets the wiring in §1 and `INPUT_MODE` / `ACTIVE_HIGH` in §2 |
| Sensor type | through-beam / retroreflective / diffuse | Sets spacing, reflectors and crosstalk risk |
| Supply voltage | ___ VDC | Check the datasheet range |
| Output level when active | ___ V | Must be 0–5 V at the Nano pin (§1) |
| Light-on / Dark-on setting per signal | BACK ___ FORWARD ___ ALIGN ___ | See §2.2: all six inputs share one `ACTIVE_HIGH` |
| Reflector (if retro) | ________ | |
| Sensor node power | battery ___ / supply ___ | |

**Signals per lane** (3 inputs each, 6 in total):

| Signal | Means when active | Node pin, lane 1 | Node pin, lane 2 |
|---|---|---|---|
| BACK | beam broken | D2 | D5 |
| FORWARD | beam broken | D3 | D6 |
| ALIGN | beam reflecting off the reflector across the lane (lane ready) | D4 | D7 |

A valid pass is FORWARD breaking, then BACK. BACK without FORWARD first is a dog going the wrong
way and is ignored.

---

## 1. Electrical safety (before connecting anything to the Nano)

The Nano Every's inputs take **0–5 V only**. If the sensors run at 10–30 V, wiring them wrong will
damage the Nano.

| # | Test | Pass criteria |
|---|---|---|
| 1.1 | Read the part number on every sensor: NPN or PNP output | All the same type, and §0 is filled in |
| 1.2 | Power one sensor from the bench supply with **nothing** on the Nano. Measure its output with the beam clear and blocked, through the circuit you'll use (pull-up to 5 V for NPN, divider or optocoupler for PNP / 12 V outputs) | Both readings between 0 and 5 V. Low < 1.5 V, high > 3.0 V |
| 1.3 | NPN: the pull-up goes to the Nano's **5 V**, never to the sensor supply | Checked on the wiring and by measurement |
| 1.4 | The sensor supply's ground and the Nano's GND are connected (common ground) | Continuity confirmed (not needed with optocouplers) |
| 1.5 | Power budget: sensors × their current + Nano + radio (over 100 mA when sending) | The supply or battery is rated ≥ 1.5 × the total |
| 1.6 | The radio module is powered from its socket board's 3.3 V regulator, not the Nano's 3V3 pin | Checked |

---

## 2. Sensor node bench check (no BeaglePlay)

Flash the test build, which prints every edge the moment it happens, even with no base station:

```sh
cd nano
pio run -e sensor_node_test -t upload
pio device monitor        # 115200 baud
```

| # | Test | Pass criteria |
|---|---|---|
| 2.1 | Power up. Type `status` | `radio: ok` (if not: wiring or 3.3 V supply) |
| 2.2 | **Polarity.** Block and clear each beam in turn | BACK and FORWARD print `on` when **blocked**. ALIGN prints `on` when the beam **reaches its reflector**. If a signal is backwards, flip that sensor's light-on/dark-on setting, or change `ACTIVE_HIGH` in `nano/src/sensor_node/main.cpp` if they're all backwards. The six inputs share one setting, so mixed polarity has to be fixed at the sensor. |
| 2.3 | **Pull-ups.** NPN / open-collector outputs need `INPUT_MODE = INPUT_PULLUP` (or external pull-ups) | With a sensor unplugged, its input reads a steady level and prints no edges |
| 2.4 | **Right pin, right name.** Block each beam | The printed lane and signal match the physical sensor (table in §0) |
| 2.5 | **Bounce.** Pass a hand slowly in and out of the beam's edge | One `on` and one `off` per pass. Several in a row means chatter: record it and see §4. |
| 2.6 | **Edge count.** Block and clear one beam 100 times | Exactly 100 `on` and 100 `off`. No `QUEUE FULL` |
| 2.7 | **Power-up.** Reset the node with a beam blocked, then with all clear | No phantom edges after the first second |

Flash the regular build (`pio run -e sensor_node -t upload`) when done.

---

## 3. The crossing sequence (verify the main assumption)

The pass logic **assumes** a dog crossing goes ALIGN → FORWARD → BACK → ALIGN, with ALIGN going
inactive while the beam is broken (TODO in `firmware/src/sensors/SensorEvents.hpp`). The false
start and pass logic depend on this, so check it before anything else.

With `sensor_node_test` running, walk or roll a target through lane 1 in the race direction,
then the other way.

| # | Test | Pass criteria |
|---|---|---|
| 3.1 | Cross in the race direction | Edges in this order: ALIGN off, FORWARD on, BACK on, FORWARD off, BACK off, ALIGN on (FORWARD off may come before BACK on) |
| 3.2 | Cross the wrong way | BACK on before FORWARD on |
| 3.3 | Stand still in the beam | ALIGN stays off. FORWARD and/or BACK stay on |
| 3.4 | Never all three on at once | The firmware treats that as a wiring fault (`SensorHealth`) |

If the real order is different, write it down here and change `Sensors::edge()` in
`firmware/src/sensors/SensorEvents.cpp` (and its tests in `tests/`) to match.

---

## 4. Signal quality

The node has no time-based debounce. Its interrupt handler only skips a bounce so fast that the pin
is already back by the time it's read.

| # | Test | Pass criteria |
|---|---|---|
| 4.1 | Scope a sensor output while slowly passing a target in and out of the beam edge | One clean transition. If there's chatter, record its width |
| 4.2 | Same, with the full cable length beside the light tree's cables and any motors / power cables | No glitches that cross the logic threshold |
| 4.3 | If there's chatter: decide on a filter | Add it in the node (ignore a change within N ms of the last one on the same pin), with N below the shortest real blocked time (§7.5) |

---

## 5. Radio link and BeaglePlay

Flash the regular `sensor_node` and `base_station`, plug the base station into the BeaglePlay,
then:

```sh
sudo systemctl stop firmware
./build/firmware/radio_monitor
```

| # | Test | Pass criteria |
|---|---|---|
| 5.1 | **Range test first** (`radio_test` on two Nanos, README) round the whole ring | Lost under a few %, retries per packet under ~3 |
| 5.2 | Start `radio_monitor` | `ONLINE` within about 3 s. Node drift is a steady number (the Nano Every has no crystal, so hundreds of ppm is normal) |
| 5.3 | Block each beam | The right lane and signal print, and a crossing prints `lane 1 PASS` |
| 5.4 | Turn the sensor node off | Status goes `offline` within about 1 s. Back to `ONLINE` within a few seconds of turning it on |
| 5.5 | Turn the node off, block a beam a few times, turn it back on | Those edges are lost (the queue lives in the node's RAM) but nothing breaks. `bad frames` stays 0 |
| 5.6 | Hide the node behind something, or walk it out of range briefly, while crossing | The edges arrive late with their original times (the printed times are when they happened, not when they arrived). `lost` stays 0 |
| 5.7 | Unplug and replug the base station | Goes offline, then comes back on its own |
| 5.8 | Leave it running 10 min idle | No edges, `dropped` stays 0 |

`sudo systemctl start firmware` when done.

---

## 6. Timing accuracy

Goal: sensor times good to **±1 ms** (team to confirm the resolution the rules require).

**Offset calibration** (sets `RUFF_RADIO_OFFSET_US`). Wire one push button to a spare sensor
node input **and** a spare BeaglePlay GPIO, so one press reaches both. Compare the radio time with
the BeaglePlay's own kernel timestamp (`gpiomon` on the GPIO line, `radio_monitor` for the radio).

| # | Test | Pass criteria |
|---|---|---|
| 6.1 | Press the button ~100 times | Average difference (BeaglePlay minus radio) is steady. Put it, in microseconds, in `RUFF_RADIO_OFFSET_US` in `/etc/ruff/firmware.env` |
| 6.2 | Repeat 6.1 with the offset set | Average within ±0.2 ms of zero, spread (std dev) under 0.5 ms |
| 6.3 | Repeat 6.1 after the node has run 30 min (it warms up and drifts) | Still within 6.2's limits: the clock fit tracks drift |
| 6.4 | Repeat 6.1 with the BeaglePlay under load (`stress-ng --cpu 4`) and the GUI running | Still within 6.2's limits |
| 6.5 | Physical reference: a wheel with a flag at a known RPM, or a rod dropped through FORWARD and BACK | The time between FORWARD and BACK matches the calculation within the sensor's response time |
| 6.6 | Burst: block every beam at once (a board across the lane), several times quickly | No edges lost. 64 edges fit in the node's queue |

---

## 7. Field tests (real mounting, real conditions)

| # | Test | Pass criteria |
|---|---|---|
| 7.1 | **Crosstalk:** with every sensor running, block one beam at a time | Only that sensor changes. Sensors facing each other across lanes don't interfere |
| 7.2 | **Ambient light:** venue lighting, a flashlight, a phone flash, sunlight on the receiver | No false triggers. ALIGN stays on with the lane clear |
| 7.3 | **Targets:** white, grey, black and fluffy targets (or real dogs), fast and slow | Every crossing detected |
| 7.4 | **Smallest target:** a small dog's leg or tail | Detected at every beam height |
| 7.5 | **Dog gaps:** record raw edges (`sensor_node_test`) as real dogs run through | Note the longest gap within one dog and the shortest blocked time. These set any filter in §4.3 |
| 7.6 | **Misalignment:** bump the stands and nudge the reflector ±15° | Still detects, or ALIGN goes off (the align light shows it before a heat) |
| 7.7 | **Vibration:** stomp near the stands, run dogs on the mat | No false triggers |
| 7.8 | **Dirt** on the lens or reflector | Still detects. Add a cleaning step to race-day setup |
| 7.9 | **Temperature:** if outdoors, the hottest and coldest expected conditions | No change |
| 7.10 | **Battery:** run the sensor node on battery for a full race day | Still `ONLINE` at the end. Note the battery life |

---

## 8. Race integration (firmware running)

The pass logic and the state machine already have unit tests on fake hardware (`tests/`). Run
them first: `ctest --test-dir build --output-on-failure`. Then, on the board with the firmware
running and the GUI's Sensors screen open:

| # | Test | Pass criteria |
|---|---|---|
| 8.1 | Dog staged in lane 1 | ALIGN on, so the lane's align light is on and the Sensors screen shows it aligned |
| 8.2 | READY with the lane aligned | Center light on |
| 8.3 | START, then break the beam during the countdown | False start: red light, heat stops for 2 s, back to Idle with READY kept |
| 8.4 | Break the beam just **after** green | Not a false start. Start time positive and small |
| 8.5 | Run a heat with at least 4 passes, then STOP | Splits and final time match `radio_monitor`'s pass times (from the sensor timestamps, not arrival time). Saved to the CSV |
| 8.6 | ABORT mid-heat, then START a new one | No passes carried over from the aborted heat |
| 8.7 | Turn the sensor node off in Idle | GUI shows **Sensors offline**, and READY / START can't begin a heat |
| 8.8 | Turn the sensor node off mid-heat, cross, turn it on | The heat goes on. The passes appear late with correct times |
| 8.9 | Hold a beam blocked for 10 s | Sensors screen shows **Blocked** |
| 8.10 | Short ALIGN, FORWARD and BACK of one lane active together | Sensors screen shows **Wiring** |
| 8.11 | Lane 2 wired: set `LANE_ENABLED` to `{ true, true }`, rebuild, repeat 8.1–8.5 on both lanes | Both lanes timed. Winner correct |

---

## 9. Endurance

| # | Test | Pass criteria |
|---|---|---|
| 9.1 | Run 8 h idle with the firmware running | Zero passes, zero false starts. Link stays `ONLINE` |
| 9.2 | 1,000 automated crossings (wheel/flag rig) | 1,000 passes, 0 extra, node `dropped` stays 0 |
| 9.3 | Unplug and replug a sensor while running | Firmware keeps running. The fault shows on the Sensors screen if it's one the levels can show (stuck blocked, wiring). An unplugged sensor looks like "not aligned" |

---

## Open questions for the team

1. **Crossing order** (§3): is ALIGN → FORWARD → BACK → ALIGN what the real sensors do?
2. **Polarity:** do all six inputs go active the same way? There's one `ACTIVE_HIGH` for all of them.
3. **Resolution:** what timing resolution do the rules require (0.01 s? 0.001 s)? This sets §6's pass criteria.
4. **Sensor model:** which model and type was bought? This decides spacing, reflectors and crosstalk risk.
5. **Disconnected sensor:** it reads the same as a misaligned lane. Is the align light enough of a warning for the judge?

---

## Results log

| Date | Test # | Sensor(s) | Result (P/F) | Measured | Tester | Notes |
|---|---|---|---|---|---|---|
| | | | | | | |
