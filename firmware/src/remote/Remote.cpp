#include "remote/Remote.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace std::chrono_literals;

// ---------- settings ----------
// Which GPIO lines the receiver is on, from /etc/ruff/firmware.env (no rebuild needed):
//   RUFF_REMOTE_CHIP=gpiochip0              (Pi 5 header; run `gpioinfo` to find chip + lines)
//   RUFF_REMOTE_LINES=5,6,13,19,26          ready,start,stop,reset,abort, in that order
//                                           (Pi 5 header pins 29,31,33,35,37; GND on 39)
//   RUFF_REMOTE_ACTIVE_LOW=1                1: pressed = line pulled to GND (wired buttons)
//                                           0: pressed = line driven to 3.3 V (most RF receivers)
// Unset: no RF remote, the GUI's buttons still work. If the receiver outputs 5 V, level-shift
// it to 3.3 V first! The lines must not collide with LANE_PINS in SensorEvents.cpp.
static bool REMOTE_ACTIVE_LOW = false;   // most RF receivers are active-high (1 = pressed)

constexpr auto     REMOTE_DEBOUNCE   = 30ms;          // the kernel ignores flicker shorter than this
constexpr uint64_t REMOTE_LOCKOUT_NS = 250'000'000;   // ignore re-presses within 250 ms (RF chatter)

// ---------- setup ----------
bool Remote::begin() {
    virtual_.begin();

    const char* chip  = std::getenv("RUFF_REMOTE_CHIP");
    const char* lines = std::getenv("RUFF_REMOTE_LINES");
    const char* low   = std::getenv("RUFF_REMOTE_ACTIVE_LOW");
    REMOTE_ACTIVE_LOW = low && std::strcmp(low, "1") == 0;
    if (!chip || !*chip || !lines || !*lines) {
        std::fprintf(stderr, "remote: RUFF_REMOTE_CHIP / RUFF_REMOTE_LINES not set in /etc/ruff/firmware.env\n");
        return false;
    }

    unsigned pin[5];
    const char* p = lines;
    for (int i = 0; i < 5; ++i) {
        char* end;
        const long v = std::strtol(p, &end, 10);
        if (end == p || v < 0 || (i < 4 && *end != ',') || (i == 4 && *end != 0)) {
            std::fprintf(stderr, "remote: RUFF_REMOTE_LINES=\"%s\" should be 5 line numbers: ready,start,stop,reset,abort\n", lines);
            return false;
        }
        pin[i] = unsigned(v);
        p = end + 1;
    }
    for (int i = 0; i < 5; ++i)
        for (int j = i + 1; j < 5; ++j)
            if (pin[i] == pin[j]) {
                std::fprintf(stderr, "remote: RUFF_REMOTE_LINES uses line %u twice\n", pin[i]);
                return false;
            }

    buttons_ = {{
        { pin[0], RemoteCmd::Ready },
        { pin[1], RemoteCmd::Start },
        { pin[2], RemoteCmd::Stop  },
        { pin[3], RemoteCmd::Reset },
        { pin[4], RemoteCmd::Abort },
    }};
    const std::string chip_path = std::strncmp(chip, "/dev/", 5) == 0 ? chip : std::string("/dev/") + chip;

    try {
        gpiod::line_settings settings;
        settings.set_direction(gpiod::line::direction::INPUT)
                .set_edge_detection(gpiod::line::edge::BOTH)     // press and release
                .set_event_clock(gpiod::line::clock::MONOTONIC)  // same clock as the sensors and Timer
                .set_bias(REMOTE_ACTIVE_LOW ? gpiod::line::bias::PULL_UP
                                            : gpiod::line::bias::PULL_DOWN)
                .set_debounce_period(REMOTE_DEBOUNCE);

        gpiod::line::offsets offsets;
        for (const auto& b : buttons_) offsets.push_back(b.line);

        req_ = gpiod::chip(chip_path)
            .prepare_request()
            .set_consumer("ruff-remote")
            .add_line_settings(offsets, settings)
            .do_request();
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "remote: GPIO error on %s lines %s: %s\n", chip_path.c_str(), lines, ex.what());
        return false;
    }
    std::printf("remote: RF receiver on %s lines %s (ready,start,stop,reset,abort)%s\n",
                chip_path.c_str(), lines, REMOTE_ACTIVE_LOW ? ", active-low" : "");
    return true;
}

// ---------- per tick ----------
RemoteInputs Remote::poll() {
    RemoteInputs out;

    while (req_ && req_->wait_edge_events(0ns)) {
        req_->read_edge_events(buf_);
        for (const auto& ev : buf_) {
            Button* b = find(ev.line_offset());
            if (!b) continue;
            const bool     rose   = ev.type() == gpiod::edge_event::event_type::RISING_EDGE;
            const bool     active = REMOTE_ACTIVE_LOW ? !rose : rose;
            const uint64_t t      = ev.timestamp_ns().ns();
            if (active) on_press(*b, t, out);
            else        on_release(*b, t, out);
        }
    }

    // GUI: one packet = one press, no debounce needed
    RemoteCmd              cmd;
    uint64_t               t;
    VirtualRemote::Payload payload;
    while (virtual_.next(cmd, t, payload)) {
        if      (cmd == RemoteCmd::SetupRace) out.setup = payload.setup;
        else if (cmd == RemoteCmd::SetWifi)   out.wifi  = payload.wifi;
        else                                  apply(cmd, t, out);
    }

    out.judge_ready = ready_latched_;
    return out;
}

void Remote::on_press(Button& b, uint64_t t_ns, RemoteInputs& out) {
    if (b.down) return;
    b.down = true;
    if (t_ns - b.t_last_ns < REMOTE_LOCKOUT_NS) return;
    b.t_last_ns = t_ns;
    apply(b.cmd, t_ns, out);
}

void Remote::apply(RemoteCmd cmd, uint64_t t_ns, RemoteInputs& out) {
    switch (cmd) {
      case RemoteCmd::Ready:
        ready_latched_ = !ready_latched_;
        break;

      case RemoteCmd::Start:
        out.start_pressed = true;
        break;

      case RemoteCmd::Stop:
        out.stop_pressed = true;
        out.t_stop_ns    = t_ns;   // the press time, not the tick time
        break;

      case RemoteCmd::Reset:
        out.judge_ack = true;
        break;

      case RemoteCmd::Abort:
        out.abort = true;
        break;

      case RemoteCmd::ResetRace:
        out.reset_race = true;
        break;

      case RemoteCmd::Restart:
        out.restart = true;
        break;

      case RemoteCmd::PowerOff:
        out.power_off = true;
        break;

      case RemoteCmd::Reboot:
        out.reboot = true;
        break;

      case RemoteCmd::SetupRace:   // carry a payload: handled in poll()
      case RemoteCmd::SetWifi:
        break;

      case RemoteCmd::None:
        break;
    }
}

void Remote::on_release(Button& b, uint64_t t_ns, RemoteInputs& out) {
    b.down = false;
    // 3-button remote: if (b.cmd == RemoteCmd::Reset && t_ns - b.t_last_ns >= 2'000'000'000) out.abort = true;
    (void)t_ns; (void)out;
}

void Remote::clear_ready() {
    ready_latched_ = false;
}

Remote::Button* Remote::find(unsigned line) {
    for (auto& b : buttons_)
        if (b.line == line) return &b;
    return nullptr;
}
