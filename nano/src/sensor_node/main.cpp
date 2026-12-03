// Sensor node: the Nano Every in the sensor unit. Timestamps every change on its 3 sensor inputs
// and sends them to the base station; the Pi does everything else (passes, the race).
//
// Wiring: three sensor inputs, sent as lane 1 (radio_protocol.h has room for two lanes; lane 2's
// inputs are never active, and the Pi has lane 2 off in LANE_ENABLED):
//   D2 BACK    D3 FORWARD    D4 ALIGN
//   D8 radio IRQ, D9 CE, D10 CSN, D11-13 SPI (rf24_setup.h)
// Inputs must be 0-5 V: a 12 V sensor output needs an optocoupler or a divider.
//
// Serial commands (115200 baud, any build): status  help
//   Pi system build also: log  (radio stats every 2 s on/off, starts off; edges always print)
// Builds (platformio.ini):
//   sensor_node          regular: radio on, quiet
//   sensor_node_test     Nano test: radio OFF; prints every input edge the moment it happens, so
//                        the sensors can be checked with nothing else powered
//   sensor_node_system   Pi full-system test: radio on, prints every edge and radio stats every 2 s
#include <Arduino.h>
#include <SPI.h>
#include "radio_protocol.h"
#include "rf24_setup.h"
#include "serial_cmd.h"

using namespace radio;

// ---------- settings ----------
constexpr uint8_t kPins = 3;                              // BACK, FORWARD, ALIGN

// sensor nano pins
// D2 -> back
// D3 -> forward
// D4 -> aligned
// D8 radio IRQ, D9 CE, D10 CSN, D11-13 SPI (rf24_setup.h)

constexpr uint8_t INPUT_PINS[kPins] = { 2, 3, 4 };
constexpr bool    ACTIVE_HIGH = true;    // TODO: match the sensors (false = active when pulled low)
constexpr uint8_t INPUT_MODE  = INPUT;   // TODO: INPUT_PULLUP for open-collector sensor outputs
constexpr int     EEPROM_BOOT = 0;

RF24 rf(PIN_RF_CE, PIN_RF_CSN);
bool radio_ok = false;   // set up and answering; retried from loop() until it is
SerialCmd cmd;
uint8_t boot_id;

// stats, for `status` and the test build
uint16_t packets_sent = 0, packets_failed = 0;
bool     log_on = false;               // `log`: radio stats every 2 s (Pi system build)

// ---------- edge queue (written by the pin interrupts) ----------
// Edges stay queued until the base station acknowledges them, so a radio dropout loses nothing:
// they arrive late, with their original times. 64 edges = about 10 dogs' worth.
constexpr uint8_t QUEUE = 64;   // power of 2
volatile uint8_t  q_code[QUEUE];
volatile uint32_t q_time[QUEUE];
volatile uint8_t  q_head = 0;          // next free slot (interrupts)
volatile uint8_t  q_tail = 0;          // oldest unsent edge (loop)
volatile uint16_t next_seq = 0;        // seq the next queued edge gets
volatile uint8_t  levels = 0;          // bit i = input i active, as last queued
volatile uint16_t dropped = 0;         // queue was full
uint16_t          tail_seq = 0;        // seq of q_tail

volatile uint32_t t_radio_irq = 0;     // when the radio last received something (a sync ping)

static bool active(uint8_t i) {
    return (digitalRead(INPUT_PINS[i]) == HIGH) == ACTIVE_HIGH;
}

// One handler per pin. The level is read in the handler: if it's back where it was already
// reported, the pin bounced faster than we could look, and nothing is queued.
template <uint8_t I>
void on_change() {
    const uint32_t t   = micros();
    const bool     on  = active(I);
    const uint8_t  bit = 1 << I;
    if (bool(levels & bit) == on) return;

    const uint8_t next = (q_head + 1) & (QUEUE - 1);
    levels ^= bit;                     // the level is right even if the edge can't be queued
    if (next == q_tail) { dropped++; return; }
    q_code[q_head] = I | (on ? kEdgeRising : 0);
    q_time[q_head] = t;
    q_head = next;
    next_seq++;
}

void on_radio_irq() { t_radio_irq = micros(); }

// ---------- sending ----------
static bool send(const void* p, uint8_t n) {
    rf.stopListening();
    const bool ok = rf.write(p, n);    // blocks until acked or out of retries (a few ms at worst)
    rf.startListening();
    if (ok) packets_sent++;
    else    packets_failed++;
    return ok;
}

static const __FlashStringHelper* signal_name(uint8_t input) {
    switch (input % 3) { case 0: return F(" BACK "); case 1: return F(" FORWARD "); default: return F(" ALIGN "); }
}

// Up to kMaxEdgesPerPacket from the front of the queue; they're dropped from it once acked.
static void send_edges() {
    RadioEdges pkt;
    pkt.boot      = boot_id;
    pkt.first_seq = tail_seq;
    pkt.count     = 0;
    uint8_t i = q_tail;
    while (i != q_head && pkt.count < kMaxEdgesPerPacket) {
        pkt.edges[pkt.count].code = q_code[i];
        pkt.edges[pkt.count].t_us = q_time[i];
        pkt.count++;
        i = (i + 1) & (QUEUE - 1);
    }
    const uint8_t size = sizeof pkt - sizeof pkt.edges + pkt.count * sizeof(Edge);
    if (!send(&pkt, size)) return;     // try again next loop
    q_tail   = i;
    tail_seq += pkt.count;
}

// Only sent with the queue empty, so next_seq/levels describe exactly the edges already sent.
// False if an edge came in first (it goes out before the heartbeat).
static bool send_heartbeat() {
    RadioHeartbeat hb;
    hb.boot = boot_id;
    noInterrupts();
    if (q_tail != q_head) { interrupts(); return false; }
    hb.levels   = levels;
    hb.next_seq = next_seq;
    hb.dropped  = dropped;
    hb.t_us     = micros();
    interrupts();
    return send(&hb, sizeof hb);
}

static void answer_ping(const RadioSyncPing& ping, uint32_t t_rx) {
    RadioSyncReply r;
    r.boot    = boot_id;
    r.id      = ping.id;
    r.t_rx_us = t_rx;
    send(&r, sizeof r);
}

// ---------- serial ----------
#ifdef RUFF_TEST
// Every edge queued since the last call, printed as it happened (before it's sent, so this works
// with no base station). Called before send_edges(), so nothing is sent before it's printed.
static void print_new_edges() {
    static uint8_t  printed  = 0;
    static uint16_t seq      = 0;
    static uint16_t dropped_seen = 0;
    while (printed != q_head) {
        const uint8_t code = q_code[printed];
        Serial.print(F("edge #")); Serial.print(seq++);
        Serial.print(signal_name(code & 0x0F));
        Serial.print(code & kEdgeRising ? F("on  ") : F("off "));
        Serial.println(q_time[printed]);
        printed = (printed + 1) & (QUEUE - 1);
    }
    if (dropped != dropped_seen) {
        Serial.print(F("QUEUE FULL: ")); Serial.print(dropped - dropped_seen); Serial.println(F(" edges dropped"));
        seq += dropped - dropped_seen;
        dropped_seen = dropped;
    }
}
#endif

static void print_status() {
    Serial.print(F("sensor node, boot ")); Serial.println(boot_id);
#ifdef RUFF_STANDALONE
    Serial.println(F("radio: off (Nano test build)"));
#else
    Serial.println(radio_ok ? F("radio: ok") : F("radio: NOT ANSWERING (wiring? 3.3 V supply?)"));
#endif
    for (uint8_t i = 0; i < kPins; ++i) {
        Serial.print(F(" ")); Serial.print(signal_name(i));
        Serial.println(levels & (1 << i) ? F("ACTIVE") : F("off"));
    }
    Serial.print(F("edges waiting to send: ")); Serial.print((q_head - q_tail) & (QUEUE - 1));
    Serial.print(F("   dropped (queue full): ")); Serial.println(dropped);
    Serial.print(F("packets acked: ")); Serial.print(packets_sent);
    Serial.print(F("   not acked: ")); Serial.println(packets_failed);
}

static void print_help() {
#if defined(RUFF_TEST) && !defined(RUFF_STANDALONE)
    Serial.println(F("Commands:  status   help   log (radio stats every 2 s on/off)"));
#else
    Serial.println(F("Commands:  status   help"));
#endif
}

static void handle_command() {
    if (cmd.is("status")) print_status();
#if defined(RUFF_TEST) && !defined(RUFF_STANDALONE)
    else if (cmd.is("log")) {
        log_on = !log_on;
        Serial.println(log_on ? F("Radio stats on (type 'log' to stop)") : F("Radio stats off"));
    }
#endif
    else                  print_help();
}

// ---------- setup / loop ----------
#ifndef RUFF_STANDALONE
// Edges keep queueing while the radio is down; they go out once it answers.
static bool start_radio() {
    radio_ok = setup_radio(rf);
    if (!radio_ok) return false;
    rf.maskIRQ(true, true, false);     // IRQ pin only for "received"
    pinMode(PIN_RF_IRQ, INPUT);
    attachInterrupt(digitalPinToInterrupt(PIN_RF_IRQ), on_radio_irq, FALLING);
    rf.openWritingPipe(kBaseAddress);
    rf.openReadingPipe(1, kSensorNodeAddress);
    rf.startListening();
    return true;
}
#endif

void setup() {
    Serial.begin(kSerialBaud);
    boot_id = next_boot_id(EEPROM_BOOT);

    for (uint8_t i = 0; i < kPins; ++i) {
        pinMode(INPUT_PINS[i], INPUT_MODE);
        if (active(i)) levels |= 1 << i;   // starting levels are reported by the first heartbeat
    }
    attachInterrupt(digitalPinToInterrupt(INPUT_PINS[0]), on_change<0>, CHANGE);
    attachInterrupt(digitalPinToInterrupt(INPUT_PINS[1]), on_change<1>, CHANGE);
    attachInterrupt(digitalPinToInterrupt(INPUT_PINS[2]), on_change<2>, CHANGE);

#ifdef RUFF_STANDALONE
    Serial.print(F("sensor node: ready (NANO TEST build, radio off), boot ")); Serial.println(boot_id);
    Serial.println(F("Trigger each sensor: every change is printed."));
#else
    if (!start_radio())
        Serial.println(F("sensor node: radio not answering, check its wiring and 3.3 V supply (retrying)"));
#ifdef RUFF_TEST
    Serial.print(F("sensor node: ready (PI SYSTEM TEST build), boot ")); Serial.println(boot_id);
#else
    Serial.print(F("sensor node: ready, boot ")); Serial.println(boot_id);
#endif
#endif  // RUFF_STANDALONE
    print_help();
}

#ifdef RUFF_STANDALONE
// Nano test: print each edge, then forget it (there's nobody to send it to).
void loop() {
    print_new_edges();
    noInterrupts();
    q_tail = q_head;
    interrupts();
    if (cmd.poll()) handle_command();
}
#else
void loop() {
    static uint32_t last_hb = 0, last_retry = 0;

    if (!radio_ok) {
        if (millis() - last_retry >= 1000) {
            last_retry = millis();
            if (start_radio()) Serial.println(F("sensor node: radio ok"));
        }
#ifdef RUFF_TEST
        print_new_edges();
#endif
        if (cmd.poll()) handle_command();
        return;
    }

    // a sync ping: answer at once, with the time the radio's IRQ fired
    while (rf.available()) {
        const uint32_t t_rx = t_radio_irq;
        uint8_t buf[32];
        const uint8_t n = rf.getDynamicPayloadSize();
        if (n == 0 || n > sizeof buf) { rf.flush_rx(); break; }
        rf.read(buf, n);
        if (buf[0] == R_SYNC_PING && n >= sizeof(RadioSyncPing))
            answer_ping(*reinterpret_cast<RadioSyncPing*>(buf), t_rx);
    }

#ifdef RUFF_TEST
    print_new_edges();
    static uint32_t last_stats = 0;
    if (log_on && millis() - last_stats >= 2000) {
        last_stats = millis();
        Serial.print(F("--- packets acked ")); Serial.print(packets_sent);
        Serial.print(F(", not acked ")); Serial.print(packets_failed);
        Serial.print(F(" | waiting ")); Serial.print((q_head - q_tail) & (QUEUE - 1));
        Serial.print(F(" | dropped ")); Serial.println(dropped);
    }
#endif
    if (cmd.poll()) handle_command();

    if (q_tail != q_head) {
        send_edges();
    } else if (millis() - last_hb >= kHeartbeatMs) {
        if (send_heartbeat()) last_hb = millis();
    }
}
#endif  // RUFF_STANDALONE
