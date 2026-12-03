// Light tree node: Nano Every + nRF24 -> two 74HC595 boards (A and B) -> MOSFETs -> CAT5 -> tree
//
// Regular operation: the BeaglePlay runs the start sequence. Every light change arrives over the
// radio (via the base station) as R_LIGHTS, the whole state of both boards, and is latched at
// once, so lights that change together (both greens) change at the same instant. Every 200 ms the
// node reports what it's showing (R_TREE_STATUS); if that's not what the BeaglePlay sent, it
// sends it again.
//
// Serial commands (115200 baud, any build): on <1-N>  off <1-N>  all on  all off  test  groups  list  status
//   reds  blues  yellows  greens  whites  align  (that group on, the rest off)
//   With the BeaglePlay running, a light you switch by hand is put back within ~200 ms.
// Pi system build only:  log  (radio printout every 2 s on/off, starts off)
//   radio off / radio on  (ignore the Pi's light packets, so lights you switch by hand stay)
// Builds (platformio.ini):
//   tree_node          regular: radio on, the Pi switches the lights
//   tree_node_test     Nano test: radio OFF, so only your typed commands switch the lights
//   tree_node_system   Pi full-system test: radio on, prints every light packet and radio stats every 2 s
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
bool     radio_paused = false;   // `radio off`: light packets are ignored
bool     log_on = false;         // `log`: radio stats every 2 s (Pi system build)
uint32_t last_packet_ms = 0;

// stats, for `status` and the test build
uint16_t packets = 0, status_sent = 0, status_failed = 0;

// ---------- the 595s ----------
// Shift both boards at once: shared clock, separate data lines, then one latch.
void updateTree() {
    uint8_t a = ACTIVE_LOW ? ~state[0] : state[0];
    uint8_t b = ACTIVE_LOW ? ~state[1] : state[1];

    digitalWrite(LATCH, LOW);
    for (int8_t i = 7; i >= 0; i--) {          // MSB first -> bit 0 ends up on QA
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
void printMask(uint8_t m) {            // QH..QA
    for (int8_t i = 7; i >= 0; i--) Serial.print((m >> i) & 1);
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
#ifndef RUFF_STANDALONE         // Nano test build: no radio
    radio_ok = setup_radio(rf);
    if (!radio_ok) return;
    rf.openWritingPipe(kBaseAddress);
    rf.openReadingPipe(1, kTreeNodeAddress);
    rf.startListening();
#endif
}

void receive() {
    while (rf.available()) {
        uint8_t buf[32];
        const uint8_t n = rf.getDynamicPayloadSize();
        if (n == 0 || n > sizeof buf) { rf.flush_rx(); return; }   // corrupt length: flush
        rf.read(buf, n);
        if (buf[0] != R_LIGHTS || n < sizeof(RadioLights)) continue;
        if (radio_paused) continue;

        const RadioLights& p = *reinterpret_cast<const RadioLights*>(buf);
        setBoards(p.a, p.b);
        last_seq       = p.seq;
        heard_base     = true;
        last_packet_ms = millis();
        packets++;
#ifdef RUFF_TEST
        if (!log_on) continue;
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
// The `test` and `groups` walk-throughs run a step at a time from loop(), so the radio and the
// serial commands keep working while they run. A command that switches lights stops them.
enum class Walk : uint8_t { None, Lights, Groups };
Walk     walk = Walk::None;
uint8_t  walk_step = 0;
uint32_t walk_next_ms = 0;

void startWalk(Walk w) {
    walk = w;
    walk_step = 0;
    walk_next_ms = millis();    // first step on the next loop()
}

void stopWalk() { walk = Walk::None; }

// Lights each output one at a time so you can confirm the mapping: one step.
void testStep() {
    if (walk_step >= kNumLights) {
        allOff();
        Serial.println(F("Test done."));
        stopWalk();
        return;
    }
    const uint8_t n = ++walk_step;
    allOff();
    setLight(n, true);
    Serial.print(F("Light ")); Serial.print(n);
    Serial.print(F(" should be: ")); Serial.println(kLights[n - 1].label);
    walk_next_ms = millis() + 1500;
}

// Color groups, both sides together, so you can check each color's wiring.
// A light is in a group when its id contains the group's tag (tree_lights.h).
// Typing a group's command (e.g. "reds") turns that group on and everything else off.
struct Group { const char* cmd; const char* name; const char* tag; };
const Group kGroups[] = {
    { "reds",    "Reds",      "_red"    },
    { "blues",   "Blues",     "_blue"   },
    { "yellows", "Yellows",   "_yellow" },
    { "greens",  "Greens",    "_green"  },   // left_green, right_green (not the align greens)
    { "whites",  "Whites",    "_misc"   },
    { "align",   "Alignment", "align"   },
};

void showGroup(const Group& g) {
    uint8_t m[2] = {0, 0};
    for (const tree::Light& l : kLights)
        if (strstr(l.id, g.tag)) m[l.board] |= 1 << l.bit;
    setBoards(m[0], m[1]);
    Serial.print(g.name); Serial.print(F(": "));
    printLightsOn();
}

constexpr uint8_t kNumGroups = sizeof(kGroups) / sizeof(kGroups[0]);

// Each group in turn, 2 s each: one step.
void groupStep() {
    if (walk_step >= kNumGroups) {
        allOff();
        Serial.println(F("Group test done."));
        stopWalk();
        return;
    }
    showGroup(kGroups[walk_step++]);
    walk_next_ms = millis() + 2000;
}

void runWalk() {
    if (walk == Walk::None || int32_t(millis() - walk_next_ms) < 0) return;
    if (walk == Walk::Lights) testStep();
    else                      groupStep();
}

const Group* findGroup(const char* line) {
    for (const Group& g : kGroups)
        if (strcmp(line, g.cmd) == 0) return &g;
    return nullptr;
}

void printStatus() {
#ifdef RUFF_STANDALONE
    Serial.println(F("radio: off (Nano test build)"));
#else
    Serial.print(F("radio: ")); Serial.println(radio_ok ? F("ok") : F("NOT ANSWERING (wiring? 3.3 V supply?)"));
    if (radio_paused) Serial.println(F("radio: light packets IGNORED (radio off), type 'radio on' to follow the Pi"));
#endif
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
    Serial.println(F("Commands:  on <1-N>   off <1-N>   all on   all off   test   groups   list   status"));
    Serial.println(F("Groups:    reds   blues   yellows   greens   whites   align"));
#ifndef RUFF_STANDALONE
    Serial.println(F("Radio:     radio off   radio on"));
#endif
#if defined(RUFF_TEST) && !defined(RUFF_STANDALONE)
    Serial.println(F("Printing:  log   (radio printout on/off)"));
#endif
}

void handleCommand() {
    // a command that switches lights ends a running `test` / `groups`; status and list don't
    if (!cmd.is("status") && !cmd.is("list")) stopWalk();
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
        startWalk(Walk::Lights);

    } else if (cmd.is("groups")) {
        startWalk(Walk::Groups);

    } else if (const Group* g = findGroup(cmd.line())) {
        showGroup(*g);

    } else if (cmd.is("list")) {
        for (uint8_t n = 1; n <= kNumLights; n++) {
            Serial.print(n); Serial.print(F(": ")); Serial.println(kLights[n - 1].label);
        }

    } else if (cmd.is("status")) {
        printStatus();
#ifndef RUFF_STANDALONE
    } else if (cmd.is("radio off")) {
        radio_paused = true;
        Serial.println(F("Radio off: the Pi's light packets are ignored, the lights are yours"));

    } else if (cmd.is("radio on")) {
        radio_paused = false;
        Serial.println(F("Radio on: following the Pi again"));
#endif
#if defined(RUFF_TEST) && !defined(RUFF_STANDALONE)
    } else if (cmd.is("log")) {
        log_on = !log_on;
        Serial.println(log_on ? F("Radio printout on (type 'log' to stop)") : F("Radio printout off"));
#endif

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

#if defined(RUFF_STANDALONE)
    Serial.println(F("Light tree ready (NANO TEST build, radio off)."));
#elif defined(RUFF_TEST)
    Serial.println(F("Light tree ready (PI SYSTEM TEST build)."));
#else
    Serial.println(F("Light tree ready."));
#endif
#ifndef RUFF_STANDALONE
    if (!radio_ok) Serial.println(F("radio not answering: check its wiring and 3.3 V supply (retrying)"));
#endif
    printHelp();
}

void loop() {
    static uint32_t last_status = 0, last_retry = 0;
    const uint32_t now = millis();

#ifndef RUFF_STANDALONE
    if (!radio_ok && now - last_retry >= 1000) {
        last_retry = now;
        startRadio();
        if (radio_ok) Serial.println(F("radio: ok"));
    }
#endif

    if (radio_ok) {
        receive();
        if (now - last_status >= kHeartbeatMs) {
            last_status = now;
            sendStatus();
        }
    }

    if (cmd.poll()) handleCommand();
    runWalk();

#if defined(RUFF_TEST) && !defined(RUFF_STANDALONE)
    static uint32_t last_stats = 0;
    if (log_on && now - last_stats >= 2000) {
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
