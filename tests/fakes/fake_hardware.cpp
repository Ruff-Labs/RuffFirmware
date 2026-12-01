// fake_hardware.cpp  —  laptop versions of LightTree.cpp and Remote.cpp, plus FakeSensors
#include "fakes/fake_hardware.hpp"
#include <tree_lights.h>
#include <stdexcept>

FakeHardware& fake() {
    static FakeHardware hw;
    return hw;
}

void fake_reset() {
    fake() = FakeHardware{};
}

// the real tree's names (tree_lights.h), so a typo in the state machine fails a test
static bool known_light(const std::string& name) {
    uint8_t board, bit;
    return LightTree::find(name, board, bit);
}

bool light(const std::string& name) {
    if (!known_light(name)) throw std::runtime_error("test asked for unknown light: " + name);
    auto it = fake().lights.find(name);
    return it != fake().lights.end() && it->second;
}

// ---------- LightTree ----------
LightTree::LightTree(std::shared_ptr<SerialLink>) {}
LightTree::~LightTree() { allOff(); }

bool LightTree::find(const std::string& name, uint8_t& board, uint8_t& bit) {   // same as LightTree.cpp
    for (const tree::Light& l : tree::kLights)
        if (name == l.id) { board = l.board; bit = l.bit; return true; }
    return false;
}
void LightTree::poll()  {}
void LightTree::flush() {}

void LightTree::set(const std::string& name, bool state) {
    if (!known_light(name)) throw std::runtime_error("Unknown light: " + name);   // like the real one
    fake().lights[name] = state;
}
void LightTree::allOff() {
    for (const tree::Light& l : tree::kLights) fake().lights[l.id] = false;
}
void LightTree::on(const std::string& name)  { set(name, true); }
void LightTree::off(const std::string& name) { set(name, false); }
void LightTree::onGroup(const std::vector<std::string>& names)  { for (const auto& n : names) on(n); }
void LightTree::offGroup(const std::vector<std::string>& names) { for (const auto& n : names) off(n); }

// ---------- Sensors ----------
void FakeSensors::poll() {
    for (int l = 0; l < NUM_LANES; ++l) {
        LaneSignals& src = fake().lanes[l];
        lanes_[l] = src;
        for (bool& r : src.rose) r = false;   // one-shots, like the real poll()
        src.passed = false;
    }
}

bool FakeSensors::enabled(int lane) const { return lane >= 0 && lane < NUM_LANES && fake().lane_enabled[lane]; }
bool FakeSensors::online() const { return fake().sensors_online; }

void FakeSensors::reset() {   // the real reset() (forget edges, keep levels), on the source too
    Sensors::reset();
    for (int l = 0; l < NUM_LANES; ++l) {
        LaneSignals& ln = fake().lanes[l];
        for (int s = 0; s < NUM_SIGNALS; ++s) {
            ln.rose[s]   = false;
            ln.t_rise[s] = 0;
            ln.t_fall[s] = 0;
        }
        ln.forward_armed = false;
        ln.passed        = false;
        ln.t_pass        = 0;
    }
}

// ---------- Remote ----------
bool Remote::begin() { return true; }

RemoteInputs Remote::poll() {
    RemoteInputs out = fake().remote;
    fake().remote    = RemoteInputs{};        // presses last one tick
    out.judge_ready  = fake().ready_latched;  // READY is a level
    return out;
}

void Remote::clear_ready() { fake().ready_latched = false; }
