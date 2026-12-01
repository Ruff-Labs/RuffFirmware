#include "light_tree/LightTree.hpp"
#include "radio/SerialLink.hpp"
#include <radio_protocol.h>
#include <tree_lights.h>
#include <cstdio>
#include <cstring>
#include <stdexcept>

using namespace radio;

constexpr uint64_t MS = 1'000'000;
constexpr uint64_t OFFLINE_AFTER_NS   = 1000 * MS;   // no status this long = tree offline
constexpr uint64_t MISMATCH_AFTER_NS  =  300 * MS;   // a status this long after a send must match it
constexpr uint64_t RESEND_GAP_NS      =   50 * MS;   // resends, tree online
constexpr uint64_t RESEND_OFFLINE_NS  = 1000 * MS;   // resends, tree offline: each one ties the base
                                                     //   station's radio up in retries

bool LightTree::find(const std::string& name, uint8_t& board, uint8_t& bit) {
    for (const tree::Light& l : tree::kLights) {
        if (name == l.id) {
            board = l.board;
            bit   = l.bit;
            return true;
        }
    }
    return false;
}

LightTree::LightTree(std::shared_ptr<SerialLink> link) : link_(std::move(link)) {
    send();   // all off: the tree shows a known state from the start
}

LightTree::~LightTree() {
    allOff();
    flush();
}

void LightTree::change(const std::string& name, bool on) {
    uint8_t board, bit;
    if (!find(name, board, bit)) throw std::runtime_error("Unknown light: " + name);
    if (on) state_[board] |=  uint8_t(1u << bit);
    else    state_[board] &= uint8_t(~(1u << bit));
}

void LightTree::set(const std::string& name, bool state) { change(name, state); }
void LightTree::on(const std::string& name)  { set(name, true);  }
void LightTree::off(const std::string& name) { set(name, false); }

void LightTree::allOff() { state_[0] = state_[1] = 0; }

void LightTree::onGroup(const std::vector<std::string>& names) {
    for (const auto& n : names) change(n, true);
}

void LightTree::offGroup(const std::vector<std::string>& names) {
    for (const auto& n : names) change(n, false);
}

void LightTree::flush() {
    if (state_[0] != sent_[0] || state_[1] != sent_[1]) send();
}

void LightTree::send() {
    if (++seq_ == 0) seq_ = 1;   // the tree reports seq 0 until its first packet
    sent_[0] = state_[0];
    sent_[1] = state_[1];
    sent_ns_ = monotonic_ns();
    resend_  = false;
    ack_     = Ack{};
    ack_.seq = seq_;
    if (!link_) return;

    SerialSetLights f;
    f.seq = seq_;
    f.a   = state_[0];
    f.b   = state_[1];
    if (!link_->send(reinterpret_cast<const uint8_t*>(&f), sizeof f))
        resend_ = true;   // port not open (yet): try again from poll()
}

void LightTree::poll() {
    flush();
    if (!link_) return;

    for (const SerialLink::Frame& f : link_->take_tree()) {
        const uint8_t* p = f.body.data();
        const size_t   n = f.body.size();

        if (p[0] == S_LIGHTS_SENT && n >= sizeof(SerialLightsSent)) {
            SerialLightsSent s;
            std::memcpy(&s, p, sizeof s);
            if (s.seq != seq_) continue;   // about a state that's already been replaced
            ack_.received = true;
            ack_.acked    = s.acked;
            ack_.rtt_us   = s.t_ack_us - s.t_tx_us;
            if (!s.acked) resend_ = true;

        } else if (p[0] == S_RADIO && n >= sizeof(SerialRadio) + sizeof(RadioTreeStatus)) {
            RadioTreeStatus t;
            std::memcpy(&t, p + sizeof(SerialRadio), sizeof t);
            if (t.type != R_TREE_STATUS) continue;
            if (t.version != kRadioVersion) {
                static bool warned = false;
                if (!warned) std::fprintf(stderr, "lights: tree node speaks radio protocol v%u, this firmware v%u: reflash it from this commit\n",
                                          t.version, kRadioVersion);
                warned = true;
                continue;
            }
            if (heard_ && t.boot != tree_boot_) {
                std::printf("lights: tree node restarted, sending the lights again\n");
                resend_ = true;
            }
            heard_     = true;
            tree_boot_ = t.boot;
            status_ns_ = f.t_rx_ns;
            // not what it was told (a lost packet, or someone typed a command into the tree)
            if ((t.a != sent_[0] || t.b != sent_[1]) && int64_t(f.t_rx_ns - sent_ns_) > int64_t(MISMATCH_AFTER_NS))
                resend_ = true;
        }
    }

    const uint64_t now        = monotonic_ns();
    const bool     now_online = heard_ && now - status_ns_ < OFFLINE_AFTER_NS;
    if (now_online != online_) {
        if (now_online) {
            std::printf("lights: tree online\n");
            resend_ = true;   // make sure it shows the current state
        } else {
            std::fprintf(stderr, "lights: tree OFFLINE: no word from it for 1 s (power? range?)\n");
        }
    }
    online_ = now_online;

    if (resend_ && now - sent_ns_ >= (online_ ? RESEND_GAP_NS : RESEND_OFFLINE_NS))
        send();
}
