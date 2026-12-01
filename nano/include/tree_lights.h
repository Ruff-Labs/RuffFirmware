#pragma once
#include <stdint.h>

// The light tree's 12 outputs: which 74HC595 board and output bit each light is on. Shared by
// the tree node sketch (nano/src/tree_node) and the BeaglePlay's LightTree, so the two can't
// disagree. Plain C++ with no standard library: avr-gcc has none.
//
// Board A drives CAT cable A, board B cable B; bit n = 595 output Qn = CAT pin n + 1.
// "Light N" in the tree node's serial commands is the 1-based position in this table.
namespace tree {

struct Light {
    const char* id;      // the name the BeaglePlay's state machine uses
    const char* label;   // what the tree node prints
    uint8_t     board;   // 0 = A, 1 = B
    uint8_t     bit;
};

constexpr Light kLights[] = {
    // Board A / CAT A
    { "left_red",     "Left Red",     0, 0 },   // light 1
    { "right_red",    "Right Red",    0, 1 },   // light 2
    { "blue",         "Blue",         0, 2 },   // light 3
    { "right_green",  "Right Green",  0, 3 },   // light 4
    { "yellow_2",     "2nd Yellow",   0, 4 },   // light 5
    { "misc_right",   "Misc Right",   0, 5 },   // light 6
    // Board B / CAT B
    { "left_align",   "Left Align",   1, 0 },   // light 7
    { "center_ready", "Center Ready", 1, 1 },   // light 8
    { "right_align",  "Right Align",  1, 2 },   // light 9
    { "yellow_1",     "1st Yellow",   1, 3 },   // light 10
    { "left_green",   "Left Green",   1, 4 },   // light 11
    { "misc_left",    "Misc Left",    1, 5 },   // light 12
};
constexpr uint8_t kNumLights = sizeof(kLights) / sizeof(kLights[0]);
constexpr uint8_t kBoardMask = 0x3F;   // Q0..Q5 are wired on each board

}  // namespace tree
