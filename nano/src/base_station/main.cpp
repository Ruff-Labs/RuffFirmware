// Base station: the Nano Every on USB to the BeaglePlay (/dev/ruff-radio with the udev rule
// from scripts/setup.sh). It relays every radio packet to the BeaglePlay, pings the sensor node
// 10 times a second so the BeaglePlay can work out the node's clock, and passes the BeaglePlay's
// light changes on to the tree node. All the clock maths is on the BeaglePlay (ClockFit.hpp).
//
// Wiring: D9 CE, D10 CSN, D11-13 SPI (rf24_setup.h), the same as the tree node. IRQ isn't used.
//
// Regular build (pio run -e base_station): everything over USB is a binary frame
// (radio_frame.h) both ways, so the serial monitor shows noise and typing into it does nothing.
//
// Test build (pio run -e base_station_test): no BeaglePlay. A laptop's serial monitor stands in
// for it: readable text instead of frames, no automatic pings, and typed commands:
//   lights <a> <b>   send board masks to the tree (0-63 each, bit n = output Qn; 63 = all on)
//   ping             ping the sensor node once
//   status           radio, and when each node was last heard
// Don't plug a test build into the BeaglePlay: it can't read text.
#include <Arduino.h>
#include <SPI.h>
#include "radio_frame.h"
#include "radio_protocol.h"
#include "rf24_setup.h"
#ifdef RUFF_TEST
#include "serial_cmd.h"
#endif

using namespace radio;

constexpr int      EEPROM_BOOT     = 0;
constexpr uint16_t PING_EVERY_MS   = 100;
constexpr uint16_t PING_IDLE_MS    = 1000;   // sensor node silent: ping rarely, so the radio
constexpr uint16_t NODE_SILENT_MS  = 2000;   //   isn't tied up in retries when the tree needs it

RF24    rf(PIN_RF_CE, PIN_RF_CSN);
uint8_t boot_id;
bool    radio_ok = false;

uint32_t sensor_heard_ms = 0, tree_heard_ms = 0;
bool     sensor_heard = false, tree_heard = false;

// ---------- radio setup ----------
static void start_radio() {
    radio_ok = setup_radio(rf);
    if (radio_ok) {
        rf.openReadingPipe(1, kBaseAddress);
        rf.startListening();
    }
}

// Write one packet to a node, timed. Back to listening afterwards.
static bool write_to(const uint8_t* address, const void* p, uint8_t n, uint32_t& t_tx, uint32_t& t_ack) {
    rf.stopListening();
    rf.openWritingPipe(address);
    t_tx = micros();
    const bool acked = rf.write(p, n);
    t_ack = micros();
    rf.startListening();
    return acked;
}

#ifndef RUFF_TEST
// ================= regular build: binary frames to and from the BeaglePlay =================
static void send_frame(const void* body, size_t n) {
    uint8_t out[kMaxFrame + 8];
    const size_t len = make_frame(static_cast<const uint8_t*>(body), n, out);
    Serial.write(out, len);
}

static void send_hello() {
    SerialHello h;
    h.boot = boot_id;
    h.t_us = micros();
    send_frame(&h, sizeof h);
}

static void report_ping(const SerialPingSent& s) { send_frame(&s, sizeof s); }

static void report_lights(const SerialLightsSent& s) { send_frame(&s, sizeof s); }

static void report_packet(uint8_t node, const uint8_t* p, uint8_t n) {
    uint8_t body[sizeof(SerialRadio) + 32];
    SerialRadio hdr;
    hdr.node = node;
    memcpy(body, &hdr, sizeof hdr);
    memcpy(body + sizeof hdr, p, n);
    send_frame(body, sizeof hdr + n);
}

#else
// ================= test build: readable text, for a laptop's serial monitor =================
static const __FlashStringHelper* signal_name(uint8_t input) {
    switch (input % 3) { case 0: return F("BACK"); case 1: return F("FORWARD"); default: return F("ALIGN"); }
}

static void print_mask(uint8_t m, uint8_t bits) {
    for (int8_t i = bits - 1; i >= 0; i--) Serial.print((m >> i) & 1);
}

static void report_ping(const SerialPingSent& s) {
    Serial.print(F("ping #")); Serial.print(s.id);
    if (s.acked) { Serial.print(F(" acked, round trip ")); Serial.print(s.t_ack_us - s.t_tx_us); Serial.println(F(" us")); }
    else         Serial.println(F(" NOT acked: sensor node off or out of range?"));
}

static void report_lights(const SerialLightsSent& s) {
    Serial.print(F("lights #")); Serial.print(s.seq);
    if (s.acked) { Serial.print(F(" acked by the tree in ")); Serial.print(s.t_ack_us - s.t_tx_us); Serial.println(F(" us")); }
    else         Serial.println(F(" NOT acked: tree node off or out of range?"));
}

static void report_packet(uint8_t node, const uint8_t* p, uint8_t n) {
    switch (p[0]) {
      case R_EDGES: {
        if (n < 5) return;
        const RadioEdges& e = *reinterpret_cast<const RadioEdges*>(p);
        for (uint8_t k = 0; k < e.count && k < kMaxEdgesPerPacket; ++k) {
            const uint8_t in = e.edges[k].code & 0x0F;
            Serial.print(F("sensor: edge #")); Serial.print(e.first_seq + k);
            Serial.print(F(" lane ")); Serial.print(in / 3 + 1); Serial.print(' ');
            Serial.print(signal_name(in));
            Serial.print(e.edges[k].code & kEdgeRising ? F(" on  ") : F(" off "));
            Serial.println(e.edges[k].t_us);
        }
        break;
      }
      case R_HEARTBEAT: {
        if (n < sizeof(RadioHeartbeat)) return;
        static uint8_t  last_levels = 0xFF;
        static uint16_t last_dropped = 0;
        const RadioHeartbeat& h = *reinterpret_cast<const RadioHeartbeat*>(p);
        if (h.levels != last_levels || h.dropped != last_dropped) {   // only changes: 5 a second otherwise
            Serial.print(F("sensor: heartbeat, inputs (lane2 A F B, lane1 A F B) "));
            print_mask(h.levels, kInputs);
            Serial.print(F(", edges dropped ")); Serial.println(h.dropped);
            last_levels  = h.levels;
            last_dropped = h.dropped;
        }
        break;
      }
      case R_SYNC_REPLY:
        Serial.println(F("sensor: ping reply"));
        break;
      case R_TREE_STATUS: {
        if (n < sizeof(RadioTreeStatus)) return;
        static RadioTreeStatus last;
        static bool have = false;
        const RadioTreeStatus& t = *reinterpret_cast<const RadioTreeStatus*>(p);
        if (!have || t.a != last.a || t.b != last.b || t.boot != last.boot) {
            Serial.print(F("tree: showing A=")); print_mask(t.a, 6);
            Serial.print(F(" B=")); print_mask(t.b, 6);
            Serial.print(F(" (last lights #")); Serial.print(t.seq);
            Serial.print(F(", boot ")); Serial.print(t.boot); Serial.println(F(")"));
            if (t.version != kRadioVersion) Serial.println(F("tree: WRONG radio protocol version: reflash it from this commit"));
            last = t;
            have = true;
        }
        break;
      }
      default:
        Serial.print(F("node ")); Serial.print(node); Serial.print(F(": unknown packet type ")); Serial.println(p[0]);
    }
}

static void print_heard(const __FlashStringHelper* name, bool heard, uint32_t at) {
    Serial.print(name);
    if (heard) { Serial.print(millis() - at); Serial.println(F(" ms ago")); }
    else       Serial.println(F("never"));
}
#endif

// ---------- what both builds do ----------
// Ping the sensor node and report when it went out and when its ack came back.
static void ping_node(uint8_t id) {
    RadioSyncPing ping;
    ping.id = id;
    SerialPingSent s;
    s.node  = kSensorNodeId;
    s.id    = id;
    uint32_t t_tx, t_ack;                  // locals: a packed field can't bind to a reference
    s.acked    = write_to(kSensorNodeAddress, &ping, sizeof ping, t_tx, t_ack);
    s.t_tx_us  = t_tx;
    s.t_ack_us = t_ack;
    report_ping(s);
}

// Pass a light change on to the tree node, and report when it got there.
static void send_lights(uint8_t seq, uint8_t a, uint8_t b) {
    RadioLights p;
    p.seq = seq;
    p.a   = a;
    p.b   = b;
    SerialLightsSent s;
    s.seq   = seq;
    uint32_t t_tx, t_ack;
    s.acked    = write_to(kTreeNodeAddress, &p, sizeof p, t_tx, t_ack);
    s.t_tx_us  = t_tx;
    s.t_ack_us = t_ack;
    report_lights(s);
}

// Every packet the radio has, to the BeaglePlay as it came in. Which node sent it is told by
// its type: both nodes send to the same address.
static void relay_radio() {
    while (rf.available()) {
        uint8_t p[32];
        const uint8_t n = rf.getDynamicPayloadSize();
        if (n == 0 || n > 32) { rf.flush_rx(); return; }   // corrupt length: the datasheet says flush
        rf.read(p, n);
        const uint8_t node = p[0] == R_TREE_STATUS ? kTreeNodeId : kSensorNodeId;
        if (node == kTreeNodeId) { tree_heard   = true; tree_heard_ms   = millis(); }
        else                     { sensor_heard = true; sensor_heard_ms = millis(); }
        report_packet(node, p, n);
    }
}

#ifndef RUFF_TEST
// Frames from the BeaglePlay: [type][body][crc lo][crc hi], COBS, 0-terminated (radio_frame.h).
static void read_beagle() {
    static uint8_t buf[48];
    static uint8_t len = 0;
    static bool    overflow = false;

    while (Serial.available()) {
        const uint8_t c = Serial.read();
        if (c != 0) {
            if (len < sizeof buf) buf[len++] = c;
            else                  overflow = true;
            continue;
        }
        uint8_t body[sizeof buf];
        const size_t n = (len && !overflow) ? cobs_decode(buf, len, body) : 0;
        len = 0;
        overflow = false;
        if (n < 3 || crc16(body, n - 2) != uint16_t(body[n - 2] | body[n - 1] << 8)) continue;

        if (body[0] == S_SET_LIGHTS && n - 2 >= sizeof(SerialSetLights) && radio_ok) {
            const SerialSetLights& s = *reinterpret_cast<const SerialSetLights*>(body);
            send_lights(s.seq, s.a, s.b);
        }
    }
}
#endif

// ---------- setup / loop ----------
void setup() {
    Serial.begin(kSerialBaud);
    boot_id = next_boot_id(EEPROM_BOOT);
    start_radio();
#ifdef RUFF_TEST
    Serial.println(F("Base station ready (TEST build: text, not for the BeaglePlay)."));
    Serial.println(radio_ok ? F("radio: ok") : F("radio: NOT ANSWERING: check its wiring and 3.3 V supply (retrying)"));
    Serial.println(F("Commands:  lights <a> <b>   ping   status"));
#endif
}

void loop() {
    static uint32_t last_hello = 0, last_ping = 0, last_retry = 0;
    static uint8_t  ping_id = 0;
    const uint32_t  now = millis();

    // No radio: keep saying hello (so the BeaglePlay sees the base station), and keep trying.
    // The BeaglePlay reports the sensors offline because no heartbeats arrive.
    if (!radio_ok && now - last_retry >= 1000) {
        last_retry = now;
        start_radio();
#ifdef RUFF_TEST
        if (radio_ok) Serial.println(F("radio: ok"));
#endif
    }

    if (radio_ok) relay_radio();

#ifndef RUFF_TEST
    read_beagle();

    if (now - last_hello >= kHelloMs) {
        last_hello = now;
        send_hello();
    }
    const bool     sensor_awake = sensor_heard && now - sensor_heard_ms < NODE_SILENT_MS;
    const uint16_t ping_every   = sensor_awake ? PING_EVERY_MS : PING_IDLE_MS;
    if (radio_ok && now - last_ping >= ping_every) {
        last_ping = now;
        ping_node(++ping_id);
    }
#else
    (void)last_hello; (void)last_ping;
    static SerialCmd cmd;
    static uint8_t   seq = 0;
    if (cmd.poll()) {
        if (cmd.starts("lights")) {
            const long a = cmd.arg(6), b = cmd.arg2(6);
            if (!radio_ok)                               Serial.println(F("radio not answering"));
            else if (a < 0 || a > 63 || b < 0 || b > 63) Serial.println(F("masks are 0-63"));
            else                                         send_lights(++seq, a, b);
        } else if (cmd.is("ping")) {
            if (radio_ok) ping_node(++ping_id);
            else          Serial.println(F("radio not answering"));
        } else if (cmd.is("status")) {
            Serial.print(F("radio: ")); Serial.println(radio_ok ? F("ok") : F("NOT ANSWERING"));
            print_heard(F("sensor node last heard: "), sensor_heard, sensor_heard_ms);
            print_heard(F("tree node last heard: "), tree_heard, tree_heard_ms);
        } else {
            Serial.println(F("Commands:  lights <a> <b>   ping   status"));
        }
    }
#endif
}
