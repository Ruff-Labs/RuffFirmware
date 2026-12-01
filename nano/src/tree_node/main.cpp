// Light tree node: Nano Every + nRF24 -> two 74HC595 boards (A and B) -> MOSFETs -> CAT5 -> tree
//
// Regular operation: the BeaglePlay runs the start sequence. Every light change arrives over the
// radio (via the base station) as R_LIGHTS, the whole state of both boards, and is latched at
// once, so lights that change together (both greens) change at the same instant. Every 200 ms the
// node reports what it's showing (R_TREE_STATUS); if that's not what the BeaglePlay sent, it
// sends it again.
//
// Serial commands (115200 baud, any build): on <1-12>  off <1-12>  all on  all off  test  list  status
//   With the BeaglePlay running, a light you switch by hand is put back within ~200 ms.
// Test build (pio run -e tree_node_test): also prints every radio packet, and radio stats every 2 s.
//
// Wiring:
//   D4 -> Board A data (J3)     D7 -> Board B data (J3)
//   D5 -> Clock, both boards    D6 -> Latch, both boards
//   5V / GND -> J3 pins 2 / 1 on both boards
//   D9 radio CE, D10 CSN, D11-13 SPI (rf24_setup.h)
// Which light is on which output: nano/include/tree_lights.h (shared with the BeaglePlay).
#include <Arduino.h>
#include <SPI.h>
#include "radio_protocol.h"
#include "rf24_setup.h"
#include "serial_cmd.h"
#include "tree_lights.h"

using namespace radio;
using tree::kLights;
using tree::kNumLights;

const uint8_t DATA_A = 4;
const uint8_t DATA_B = 7;
const uint8_t CLOCK  = 5;
const uint8_t LATCH  = 6;
const bool ACTIVE_LOW = true;    // output LOW = light on; set false if yours are active-high
constexpr int EEPROM_BOOT = 0;

RF24      rf(PIN_RF_CE, PIN_RF_CSN);
SerialCmd cmd;
bool      radio_ok = false;
uint8_t   boot_id;

uint8_t  state[2] = {0, 0};      // current output byte for board A and board B
uint8_t  last_seq = 0;           // seq of the last R_LIGHTS applied
bool     heard_base = false;
uint32_t last_packet_ms = 0;

// stats, for `status` and the test build
uint16_t packets = 0, status_sent = 0, status_failed = 0;

// ---------- the 595s ----------
// Shift both boards at once: shared clock, separate data lines, then one latch.
void updateTree() {
    uint8_t a = ACTIVE_LOW ? ~state[0] : state[0];
    uint8_t b = ACTIVE_LOW ? ~state[1] : state[1];

    digitalWrite(LATCH, LOW);
    for (int8_t i = 7; i >= 0; i--) {          // MSB first -> bit 0 ends up on Q0
        digitalWrite(DATA_A, (a >> i) & 1);
        digitalWrite(DATA_B, (b >> i) & 1);
        digitalWrite(CLOCK, HIGH);
        digitalWrite(CLOCK, LOW);
    }
    digitalWrite(LATCH, HIGH);                  // all 12 outputs change at the same instant
}

void setBoards(uint8_t a, uint8_t b) {
    state[0] = a & tree::kBoardMask;
    state[1] = b & tree::kBoardMask;
    updateTree();
}

// n is 1..12
void setLight(uint8_t n, bool on) {
    if (n < 1 || n > kNumLights) return;
    const tree::Light& l = kLights[n - 1];
    if (on) state[l.board] |=  (1 << l.bit);
    else    state[l.board] &= ~(1 << l.bit);
    updateTree();
}

void allOff() { setBoards(0, 0); }
void allOn()  { setBoards(tree::kBoardMask, tree::kBoardMask); }

// ---------- serial printing ----------
void printMask(uint8_t m) {
    for (int8_t i = 5; i >= 0; i--) Serial.print((m >> i) & 1);
}

void printLightsOn() {
    bool any = false;
    for (uint8_t n = 0; n < kNumLights; n++) {
        if (!(state[kLights[n].board] & (1 << kLights[n].bit))) continue;
        Serial.print(any ? F(", ") : F(""));
        Serial.print(kLights[n].label);
        any = true;
    }
    Serial.println(any ? F("") : F("(none)"));
}

// ---------- radio ----------
void startRadio() {
    radio_ok = setup_radio(rf);
    if (!radio_ok) return;
    rf.openWritingPipe(kBaseAddress);
    rf.openReadingPipe(1, kTreeNodeAddress);
    rf.startListening();
}

void receive() {
    while (rf.available()) {
        uint8_t buf[32];
        const uint8_t n = rf.getDynamicPayloadSize();
        if (n == 0 || n > sizeof buf) { rf.flush_rx(); return; }   // corrupt length: flush
        rf.read(buf, n);
        if (buf[0] != R_LIGHTS || n < sizeof(RadioLights)) continue;

        const RadioLights& p = *reinterpret_cast<const RadioLights*>(buf);
        setBoards(p.a, p.b);
        last_seq       = p.seq;
        heard_base     = true;
        last_packet_ms = millis();
        packets++;
#ifdef RUFF_TEST
        Serial.print(F("radio: lights #")); Serial.print(p.seq);
        Serial.print(F("  A=")); printMask(state[0]);
        Serial.print(F(" B=")); printMask(state[1]);
        Serial.print(F("  at ")); Serial.print(millis()); Serial.print(F(" ms: "));
        printLightsOn();
#endif
    }
}

void sendStatus() {
    RadioTreeStatus s;
    s.boot = boot_id;
    s.seq  = last_seq;
    s.a    = state[0];
    s.b    = state[1];
    rf.stopListening();
    const bool ok = rf.write(&s, sizeof s);    // blocks until acked or out of retries
    rf.startListening();
    status_sent++;
    if (!ok) status_failed++;
#ifdef RUFF_TEST
    static bool was_ok = true;
    if (ok != was_ok)
        Serial.println(ok ? F("radio: base station answering again")
                          : F("radio: status not acked: base station off or out of range?"));
    was_ok = ok;
#endif
}

// ---------- commands ----------
// Lights each output one at a time so you can confirm the mapping.
void testSequence() {
    for (uint8_t n = 1; n <= kNumLights; n++) {
        allOff();
        setLight(n, true);
        Serial.print(F("Light ")); Serial.print(n);
        Serial.print(F(" should be: ")); Serial.println(kLights[n - 1].label);
        delay(1500);
    }
    allOff();
    Serial.println(F("Test done."));
}

void printStatus() {
    Serial.print(F("radio: ")); Serial.println(radio_ok ? F("ok") : F("NOT ANSWERING (wiring? 3.3 V supply?)"));
    Serial.print(F("boards: A=")); printMask(state[0]);
    Serial.print(F(" B=")); printMask(state[1]); Serial.println();
    Serial.print(F("on: ")); printLightsOn();
    Serial.print(F("last radio packet: "));
    if (heard_base) { Serial.print(F("#")); Serial.print(last_seq); Serial.print(F(", "));
                      Serial.print(millis() - last_packet_ms); Serial.println(F(" ms ago")); }
    else            Serial.println(F("none yet"));
    Serial.print(F("packets in: ")); Serial.print(packets);
    Serial.print(F("   status sent: ")); Serial.print(status_sent);
    Serial.print(F(" (not acked: ")); Serial.print(status_failed); Serial.println(F(")"));
}

void printHelp() {
    Serial.println(F("Commands:  on <1-12>   off <1-12>   all on   all off   test   list   status"));
}

void handleCommand() {
    if (cmd.starts("on ")) {
        const long n = cmd.arg(3);
        if (n >= 1 && n <= kNumLights) setLight(n, true);
        Serial.print(F("ON: ")); Serial.println(n >= 1 && n <= kNumLights ? kLights[n - 1].label : "invalid");

    } else if (cmd.starts("off ")) {
        const long n = cmd.arg(4);
        if (n >= 1 && n <= kNumLights) setLight(n, false);
        Serial.print(F("OFF: ")); Serial.println(n >= 1 && n <= kNumLights ? kLights[n - 1].label : "invalid");

    } else if (cmd.is("all on")) {
        allOn();  Serial.println(F("All on"));

    } else if (cmd.is("all off")) {
        allOff(); Serial.println(F("All off"));

    } else if (cmd.is("test")) {
        testSequence();

    } else if (cmd.is("list")) {
        for (uint8_t n = 1; n <= kNumLights; n++) {
            Serial.print(n); Serial.print(F(": ")); Serial.println(kLights[n - 1].label);
        }

    } else if (cmd.is("status")) {
        printStatus();

    } else {
        printHelp();
    }
}

// ---------- setup / loop ----------
void setup() {
    pinMode(DATA_A, OUTPUT);
    pinMode(DATA_B, OUTPUT);
    pinMode(CLOCK, OUTPUT);
    pinMode(LATCH, OUTPUT);
    allOff();                                   // known state at power-up

    Serial.begin(kSerialBaud);
    boot_id = next_boot_id(EEPROM_BOOT);
    startRadio();

#ifdef RUFF_TEST
    Serial.println(F("Light tree ready (TEST build)."));
#else
    Serial.println(F("Light tree ready."));
#endif
    if (!radio_ok) Serial.println(F("radio not answering: check its wiring and 3.3 V supply (retrying)"));
    printHelp();
}

void loop() {
    static uint32_t last_status = 0, last_retry = 0;
    const uint32_t now = millis();

    if (!radio_ok && now - last_retry >= 1000) {
        last_retry = now;
        startRadio();
        if (radio_ok) Serial.println(F("radio: ok"));
    }

    if (radio_ok) {
        receive();
        if (now - last_status >= kHeartbeatMs) {
            last_status = now;
            sendStatus();
        }
    }

    if (cmd.poll()) handleCommand();

#ifdef RUFF_TEST
    static uint32_t last_stats = 0;
    if (now - last_stats >= 2000) {
        last_stats = now;
        Serial.print(F("--- radio ")); Serial.print(radio_ok ? F("ok") : F("DOWN"));
        Serial.print(F(" | packets in ")); Serial.print(packets);
        Serial.print(F(" | status sent ")); Serial.print(status_sent);
        Serial.print(F(", not acked ")); Serial.print(status_failed);
        if (heard_base) { Serial.print(F(" | last packet ")); Serial.print(now - last_packet_ms); Serial.print(F(" ms ago")); }
        Serial.println();
    }
#endif
}
