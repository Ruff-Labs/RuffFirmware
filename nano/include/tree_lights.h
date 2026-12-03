#pragma once
#include <stdint.h>

// The light tree's 12 outputs: which 74HC595 board and output bit each light is on. Shared by
// the tree node sketch (nano/src/tree_node) and the BeaglePlay's LightTree, so the two can't
// disagree. Plain C++ with no standard library: avr-gcc has none.

// Board A drives the left side of the tree and only contains the race lights
// Board B drives the right side and the sensor alignment lights
namespace tree {

struct Light {
    const char* id;      // the name the BeaglePlay's state machine uses
    const char* label;   // what the tree node prints
    uint8_t     board;   // 0 = A, 1 = B
    uint8_t     bit;
};

// Board A - left side (top)
// QA -> red
// QB -> blue
// QC -> yellow 1
// QD -> yellow 2
// QE -> green
// QF -> white
// QG -> green left align

// Board B - right side (bottom)
// QA -> red
// QB -> blue
// QC -> yellow 1
// QD -> yellow 2
// QE -> green
// QF -> white
// QG -> green right align
// QH -> green both align

// mod from left to right 1-3

constexpr Light kLights[] = {
    // Board A - left
    { "left_red",      "Left Red",      0, 0 },   // light 1
    { "left_blue",     "Left Blue",     0, 1 },   // light 2
    { "left_yellow_1", "Left Yellow 1", 0, 2 },   // light 3
    { "left_yellow_2", "Left Yellow 2", 0, 3 },   // light 4
    { "left_green",    "Left Green",    0, 4 },   // light 5
    { "left_misc",     "Misc Left",     0, 5 },   // light 6
    { "green_left_align", "Left lane Align", 0, 6}, // light 1 (mod)

    // Board B - right
    { "right_red",      "Right Red",      1, 0 },   // light 1
    { "right_blue",     "Right Blue",     1, 1 },   // light 2
    { "right_yellow_1", "Right Yellow 1", 1, 2 },   // light 3
    { "right_yellow_2", "Right Yellow 2", 1, 3 },   // light 4
    { "right_green",    "Right Green",    1, 4 },   // light 5
    { "right_misc",     "Misc right",     1, 5 },   // light 6
    { "green_right_align", "Right lane Align", 1, 6}, // light 3 (mod)
    { "green_both_align", "Both Align",        1, 7} // light 2 (mod)
};
constexpr uint8_t kNumLights = sizeof(kLights) / sizeof(kLights[0]);
constexpr uint8_t kBoardMask = 0xFF;   // QA..QH (board A leaves QH unused)

}  // namespace tree
