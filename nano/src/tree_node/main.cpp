// Light tree driver: Nano -> two 74HC595 boards (A and B) -> MOSFETs -> CAT5 -> tree
//
// Wiring (from our pin map):
//   D4 -> Board A data (J3)     D7 -> Board B data (J3)
//   D5 -> Clock, both boards    D6 -> Latch, both boards
//   5V / GND -> J3 pins 2 / 1 on both boards
//
// Assumptions to verify with the "test" command:
//   - 595 output Q0..Q5 drives CAT pin 1..6 on each board
//   - Output HIGH = light ON (active-high). If yours is reversed, set ACTIVE_LOW to true.
#include <Arduino.h>

const uint8_t DATA_A = 4;
const uint8_t DATA_B = 7;
const uint8_t CLOCK  = 5;
const uint8_t LATCH  = 6;
const bool ACTIVE_LOW = false;

// Each light = which board + which 595 output bit
struct Light { const char* name; uint8_t board; uint8_t bit; };  // board 0 = A, 1 = B

const Light LIGHTS[] = {
    // Board A / CAT A
    {"Left Red",     0, 0},   //light 1  -> CAT A pin 1
    {"Right Red",    0, 1},   //light 2  -> CAT A pin 2
    {"Blue",         0, 2},   //light 3  -> CAT A pin 3
    {"Right Green",  0, 3},   //light 4  -> CAT A pin 4
    {"2nd Yellow",   0, 4},   //light 5  -> CAT A pin 5
    {"Misc Right",   0, 5},   //light 6  -> CAT A pin 6

    // Board B / CAT B
    {"Left Align",   1, 0},   //light 7  -> CAT B pin 1
    {"Center Ready", 1, 1},   //light 8  -> CAT B pin 2
    {"Right Align",  1, 2},   //light 9  -> CAT B pin 3
    {"1st Yellow",   1, 3},   //light 10 -> CAT B pin 4
    {"Left Green",   1, 4},   //light 11 -> CAT B pin 5
    {"Misc Left",    1, 5},   //light 12 -> CAT B pin 6
};
const uint8_t NUM_LIGHTS = sizeof(LIGHTS) / sizeof(LIGHTS[0]);

uint8_t state[2] = {0, 0};   // current output byte for board A and board B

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

// n is 1..12
void setLight(uint8_t n, bool on) {
    if (n < 1 || n > NUM_LIGHTS) return;

    const Light& l = LIGHTS[n - 1];

    if (on){

        state[l.board] |=  (1 << l.bit);

    } else state[l.board] &= ~(1 << l.bit);

    updateTree();
}

void allOff() { state[0] = state[1] = 0; updateTree(); }
void allOn() { state[0] = state[1] = 0x3F; updateTree(); }  // Q0..Q5 on both boards

// Lights each output one at a time so you can confirm the mapping.
void testSequence() {

    for (uint8_t n = 1; n <= NUM_LIGHTS; n++) {
        allOff();
        setLight(n, true);
        Serial.print(F("Light ")); Serial.print(n);
        Serial.print(F(" should be: ")); Serial.println(LIGHTS[n - 1].name);
        delay(1500);
    }

    allOff();
    Serial.println(F("Test done."));
}

void printHelp() {
    Serial.println(F("Commands:  on <1-12>   off <1-12>   all on   all off   test   list"));
}

void setup() {

    pinMode(DATA_A, OUTPUT);
    pinMode(DATA_B, OUTPUT);
    pinMode(CLOCK, OUTPUT);
    pinMode(LATCH, OUTPUT);
    allOff();                                   // known state at power-up

    Serial.begin(115200);
    Serial.println(F("Light tree ready."));

    printHelp();
}

void loop() {
    if (!Serial.available()) return;

    String cmd = Serial.readStringUntil('\n');
    cmd.trim();
    cmd.toLowerCase();

    if (cmd.startsWith("on ")) {
        int n = cmd.substring(3).toInt();
        setLight(n, true);

        Serial.print(F("ON: ")); Serial.println(
            n >= 1 && n <= NUM_LIGHTS ? LIGHTS[n - 1].name : "invalid");

    } else if (cmd.startsWith("off ")) {
        int n = cmd.substring(4).toInt();
        setLight(n, false);
        
        Serial.print(F("OFF: ")); Serial.println(
            n >= 1 && n <= NUM_LIGHTS ? LIGHTS[n - 1].name : "invalid");

    } else if (cmd == "all on") {
        allOn();  Serial.println(F("All on"));

    } else if (cmd == "all off") {
        allOff(); Serial.println(F("All off"));

    } else if (cmd == "test") {
        testSequence();

    } else if (cmd == "list") {
        for (uint8_t n = 1; n <= NUM_LIGHTS; n++) {
            Serial.print(n);
            Serial.print(F(": "));
            Serial.println(LIGHTS[n - 1].name);
        }

    } else {
        printHelp();
    }
}