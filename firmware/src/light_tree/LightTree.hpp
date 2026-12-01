#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class SerialLink;

// The light tree, switched by name. The tree is wireless: changes go over the base station's USB
// link (S_SET_LIGHTS) and the radio (R_LIGHTS) to the tree node, which latches both 595 boards at
// once.
//
// on/off/set only change the state here; poll() (or flush()) sends it, once, if it changed. So
// everything switched in one tick (yellow off + both greens on) changes at the same instant on the
// tree, and setting a light to what it already is sends nothing.
//
// Names (nano/include/tree_lights.h, shared with the tree node):
//   left_align, center_ready, right_align, blue, yellow_1, yellow_2,
//   left_red, right_red, left_green, right_green, misc_left, misc_right
// The race sequence itself is run by the state machine (SEQUENCE[] in state_machine.cpp).
//
// Each packet carries the whole state, so a lost one is fixed by sending the state again:
// poll() does that when the base station reports no ack, or when the tree's status (every
// 200 ms) shows something else.
class LightTree {
public:
    // What came back for the last change sent
    struct Ack {
        uint8_t  seq      = 0;
        bool     received = false;   // the base station reported on it
        bool     acked    = false;   // ...and the tree got it
        uint32_t rtt_us   = 0;       // base sent -> tree acked (the lights changed in between)
    };

    // link = the base station's port (shared with RadioSensors). Without one (tests), the state
    // is only kept here.
    explicit LightTree(std::shared_ptr<SerialLink> link = nullptr);
    ~LightTree();   // all lights off

    LightTree(const LightTree&) = delete;
    LightTree& operator=(const LightTree&) = delete;

    // set/on/off throw std::runtime_error for a name that isn't a light
    void on(const std::string& name);
    void off(const std::string& name);
    void set(const std::string& name, bool state);
    void allOff();
    void onGroup(const std::vector<std::string>& names);
    void offGroup(const std::vector<std::string>& names);

    // Call every tick, after the lights are set: sends any change, reads what came back from the
    // base station and the tree, and resends if the tree missed something.
    void poll();

    // Sends any change now (poll() does this too).
    void flush();

    bool online() const { return online_; }   // the tree's status was heard within the last second
    const Ack& last_ack() const { return ack_; }
    uint8_t board(int i) const { return state_[i]; }   // 0 = A, 1 = B; bit n = output Qn

    // Where a light is: false if there's no light by that name
    static bool find(const std::string& name, uint8_t& board, uint8_t& bit);

private:
    void change(const std::string& name, bool on);
    void send();                                     // the current state, with a new seq

    std::shared_ptr<SerialLink> link_;
    uint8_t  state_[2] = { 0, 0 };
    uint8_t  sent_[2]  = { 0, 0 };   // the state last sent
    uint8_t  seq_      = 0;
    uint64_t sent_ns_  = 0;          // when the current state was last sent
    bool     resend_   = false;      // the last send wasn't acked
    Ack      ack_;

    bool     heard_      = false;
    uint8_t  tree_boot_  = 0;
    uint64_t status_ns_  = 0;        // last R_TREE_STATUS
    bool     online_     = false;
};
