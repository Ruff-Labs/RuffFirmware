# Node software and the BeaglePlay link

How the three Arduino Nanos work, and how the BeaglePlay talks to them.
Status: written 2026-12-01, **not yet tested on hardware**.

> TODO (expand): photos of each node, wiring diagrams, timing measurements from real tests.

## The nodes at a glance

| Node | Board | Power | Talks to | Job |
|---|---|---|---|---|
| Sensor node | Nano Every + nRF24 | battery | base station (radio) | Timestamps every sensor change and sends it |
| Tree node | Nano Every + nRF24 | own supply | base station (radio) | Switches the lights it's told to; reports what it's showing |
| Base station | Nano Every + nRF24 | USB from the BeaglePlay | BeaglePlay (USB serial) and both nodes (radio) | Relay: passes packets both ways and times them |

The nodes don't know anything about races. **All race logic is on the BeaglePlay.**

```
sensor node --radio--> base station <--USB serial--> BeaglePlay
tree node  <--radio--> base station
```

## Shared code (`nano/include/`)

| File | What it is | Used by |
|---|---|---|
| `radio_protocol.h` | Every radio packet and serial frame, addresses, channel, protocol version | all Nanos + BeaglePlay |
| `radio_frame.h` | Serial framing: CRC-16 + COBS, 0-terminated | base station + BeaglePlay |
| `rf24_setup.h` | Radio pins (CE D9, CSN D10) and settings both ends must share | all Nanos |
| `tree_lights.h` | Which light is on which 595 board and output | tree node + BeaglePlay |
| `serial_cmd.h` | Typed serial-monitor commands | all Nanos |

If you change a packet layout, bump `kRadioVersion` and reflash **every** Nano. Each side
ignores packets from a different version and logs a warning.

## Radio basics

- nRF24L01+ PA/LNA, channel 78 (2.478 GHz, above Wi-Fi channel 11), 250 kbps for the longest
  range, 16-bit CRC.
- **Auto-ack:** every packet is acknowledged by the receiver in hardware. The sender retries up
  to 15 times, 1.5 ms apart, and `write()` returns whether it got through.
- Addresses: base `RUFB0`, sensor node `RUFN1`, tree node `RUFN2`. Both nodes send to the base's
  address, so the base tells them apart by **packet type**.
- Packets are at most 32 bytes.

## Sensor node (`nano/src/sensor_node`)

**Loop logic:**
1. A pin interrupt on each of the 6 inputs (lane × BACK/FORWARD/ALIGN) puts the change and its
   `micros()` time in a 64-entry queue.
2. The main loop sends queued edges, up to 5 per packet (`R_EDGES`). An edge stays in the queue
   until the base acknowledges it, so a radio dropout delays edges but doesn't lose them.
3. When the queue is empty, it sends a heartbeat every 200 ms (`R_HEARTBEAT`): current input
   levels, the next edge number, and a count of edges dropped because the queue was full.
4. It answers sync pings from the base (`R_SYNC_PING` → `R_SYNC_REPLY`) with the time the radio's
   IRQ fired. The BeaglePlay uses these to track the node's clock.

**Why node-side timestamps:** the Nano Every has no crystal, so its clock drifts. The BeaglePlay
fits the node's clock to its own (`ClockFit`), so an edge that arrives late still gets the moment
it actually happened.

## Tree node (`nano/src/tree_node`)

**Loop logic:**
1. On `R_LIGHTS` from the base, it loads both board masks and latches the 595s once, so lights
   that change together switch at the same instant.
2. Every 200 ms it sends `R_TREE_STATUS`: what it's showing, the last packet number it applied,
   and a boot id that changes on every power-up.
3. Serial commands (`on 3`, `all off`, `test`…) change the lights locally. With the BeaglePlay
   running, it puts its own state back within about 200 ms.

Packets carry the **whole state**, not "turn X on". So a duplicate does no harm, and a lost one
is fixed by sending the current state again.

## Base station (`nano/src/base_station`)

**Loop logic:**
1. **Relay up:** every radio packet goes to the BeaglePlay as an `S_RADIO` frame, tagged with
   the node it came from (`R_TREE_STATUS` = tree, anything else = sensor).
2. **Relay down:** an `S_SET_LIGHTS` frame from the BeaglePlay becomes an `R_LIGHTS` packet to the
   tree. The base replies `S_LIGHTS_SENT` with whether the tree acked, and the times sent and acked.
3. **Clock:** an `S_HELLO` with its own `micros()` every 100 ms.
4. **Sync pings:** pings the sensor node every 100 ms and reports each one (`S_PING_SENT`). If the
   sensor node has been silent for 2 s it slows to one ping a second, so retries don't tie up the
   radio when the tree needs it.

The base station does no maths: it just reports times and leaves the rest to the BeaglePlay.

## The BeaglePlay side (`firmware/src/`)

| Class | File | Job |
|---|---|---|
| `SerialLink` | `radio/SerialLink.*` | Owns `/dev/ruff-radio`. Reads frames on its own thread, stamping each with its arrival time. Sorts them into a sensor queue and a tree queue. `send()` writes frames to the base. |
| `RadioSensors` | `radio/RadioSensors.*` | Turns sensor frames into lane signals and passes, with node time → base time → BeaglePlay time (`ClockFit`). Online/offline. |
| `LightTree` | `light_tree/LightTree.*` | Light names → board masks. Sends the state once per tick if it changed. Resends on no ack or a status mismatch. Tracks online/offline. |
| `Remote` | `remote/Remote.*` | Judge remote's RF receiver on BeaglePlay GPIO (pins from `firmware.env`), plus the GUI's Remote screen. |

One `SerialLink` is shared by `RadioSensors` and `LightTree` (`main.cpp`), because only one
program can have the port open.

### A light change, end to end

```
state machine: tree.offGroup({"left_yellow_2","right_yellow_2"}); tree.onGroup({"left_green","right_green"})
   └─ end of tick: LightTree::poll() → one S_SET_LIGHTS {seq, a, b}  ──USB──▶ base
base: R_LIGHTS ──radio──▶ tree node (latches) ──ack──▶ base
base: S_LIGHTS_SENT {seq, acked, t_tx, t_ack} ──USB──▶ LightTree (resend if not acked)
tree node: R_TREE_STATUS every 200 ms ──▶ base ──▶ LightTree (resend if it doesn't match)
```

The tree switched somewhere between `t_tx` and `t_ack`, typically about 1 ms apart.

> TODO: the race timer still starts when the BeaglePlay *sends* green, not at the tree's ack
> time. Measure the difference on hardware, and decide whether to use the ack time.

### A sensor edge, end to end

```
sensor node: interrupt → queue → R_EDGES ──radio──▶ base ──S_RADIO──▶ SerialLink (arrival time)
RadioSensors: node time → base time (sync pings) → BeaglePlay time (hellos) → lane signal / pass
```

## Testing

**Test builds:** each Nano has a `_test` build with extra printouts (`pio run -e <node>_test -t upload`).

| Build | Typed commands (any build) | Test build adds |
|---|---|---|
| `tree_node(_test)` | `on/off <1-12>`, `all on/off`, `test`, `list`, `status` | prints each light packet received, plus radio stats |
| `sensor_node(_test)` | `status`, `help` | prints each edge as it happens, plus radio stats |
| `base_station(_test)` | none (binary link) | readable text, `lights <a> <b>`, `ping`, `status`: a laptop replaces the BeaglePlay |

**On the BeaglePlay** (stop the firmware service first):
- `radio_monitor`: the sensor link.
- `tree_test` / `tree_test seq`: the lights.
- `remote_test` / `remote_test --lights`: the remote, and remote → tree.

> TODO: results of the range test and the sensor accuracy test (`docs/sensor-test-plan.md`).
