// remote_test: check the judge remote from the BeaglePlay, without running a race.
//   sudo systemctl stop firmware
//   sudo ./build/firmware/remote_test                     print every button press
//   sudo ./build/firmware/remote_test --lights [device]   ...and drive the light tree with them
//
// Presses go through the real Remote class (same debounce and lockout as the firmware), so each
// press should print exactly one line: try fast taps, a long hold, and the far end of the ring.
// The GUI's Remote screen works too, if the GUI is running.
//
// The receiver's lines come from RUFF_REMOTE_CHIP / RUFF_REMOTE_LINES, read from
// /etc/ruff/firmware.env like the firmware service does (a variable already set in the shell wins).
//
// --lights is the whole remote -> BeaglePlay -> wireless tree path, without sensors (the real race
// won't start until the dogs are aligned):
//   READY   green_both_align on/off
//   START   (READY on) blue, yellow, yellow, 1 s each, then both greens
//   STOP    greens off      RESET / ABORT  everything off, READY cleared
#include "light_tree/LightTree.hpp"
#include "radio/SerialLink.hpp"
#include "remote/Remote.hpp"
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <thread>

static std::atomic<bool> g_stop{ false };

// KEY=value lines; comments and blank lines skipped; doesn't override what's already set.
static void load_env_file(const char* path) {
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        setenv(line.substr(0, eq).c_str(), line.substr(eq + 1).c_str(), 0);
    }
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::signal(SIGINT,  [](int) { g_stop = true; });
    std::signal(SIGTERM, [](int) { g_stop = true; });
    load_env_file("/etc/ruff/firmware.env");

    bool        lights = false;
    const char* dev    = std::getenv("RUFF_RADIO_DEV") && *std::getenv("RUFF_RADIO_DEV") ? std::getenv("RUFF_RADIO_DEV") : "/dev/ruff-radio";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--lights") == 0) lights = true;
        else                                       dev = argv[i];
    }

    Remote remote;
    if (!remote.begin())
        std::fprintf(stderr, "remote_test: RF remote not set up (above): only the GUI's Remote screen will work\n");

    std::unique_ptr<LightTree> tree;
    if (lights) {
        tree = std::make_unique<LightTree>(std::make_shared<SerialLink>(dev));
        std::printf("remote_test: lights on, base station %s\n", dev);
    }

    // the mock start sequence
    const char* const STEPS[] = { "blue", "yellow_1", "yellow_2" };   // each one both sides
    const auto step_lights = [&](int s, bool on) {
        const std::string c = STEPS[s];
        tree->set("left_" + c, on);
        tree->set("right_" + c, on);
    };
    int      step = -1;          // -1 = not running, 0..2 = STEPS[step] on, 3 = greens on
    uint64_t step_ns = 0;
    bool     ready = false;
    uint8_t  printed_seq = 0;

    const uint64_t t0 = monotonic_ns();
    const auto ms = [t0](uint64_t t) { return (double(t) - double(t0)) / 1e6; };
    std::printf("remote_test: press the buttons, Ctrl+C to quit\n");

    while (!g_stop) {
        const RemoteInputs in  = remote.poll();
        const uint64_t     now = monotonic_ns();

        if (in.judge_ready != ready) {
            ready = in.judge_ready;
            std::printf("%10.1f ms  READY %s\n", ms(now), ready ? "on" : "off");
            if (tree && step < 0) tree->set("green_both_align", ready);
        }
        if (in.start_pressed) {
            std::printf("%10.1f ms  START%s\n", ms(now), tree && !ready ? "  (ignored: READY is off)" : "");
            if (tree && ready && step < 0) {
                tree->off("green_both_align");
                step_lights(0, true);
                step = 0;
                step_ns = now;
            }
        }
        if (in.stop_pressed) {
            std::printf("%10.1f ms  STOP  (press at %.1f ms)\n", ms(now), ms(in.t_stop_ns));
            if (tree && step >= 0) { tree->allOff(); step = -1; }
        }
        if (in.judge_ack || in.abort || in.reset_race) {
            std::printf("%10.1f ms  %s\n", ms(now), in.abort ? "ABORT" : in.reset_race ? "RESET RACE (GUI)" : "RESET");
            if (tree) { tree->allOff(); step = -1; }
            if (in.abort || in.reset_race) remote.clear_ready();
        }
        if (in.setup)   std::printf("%10.1f ms  race setup (GUI)\n", ms(now));
        if (in.wifi)    std::printf("%10.1f ms  Wi-Fi settings (GUI): ignored here\n", ms(now));
        if (in.restart) std::printf("%10.1f ms  restart (GUI): ignored here\n", ms(now));

        if (tree) {
            // the sequence: next step every second, then both greens
            if (step >= 0 && step < 3 && now - step_ns >= 1'000'000'000ull) {
                step_lights(step, false);
                if (++step < 3) step_lights(step, true);
                else            tree->onGroup({ "left_green", "right_green" });
                step_ns = now;
                std::printf("%10.1f ms  lights: %s\n", ms(now), step < 3 ? STEPS[step] : "GREEN");
            }
            tree->poll();

            const LightTree::Ack& a = tree->last_ack();
            if (a.received && a.seq != printed_seq) {
                printed_seq = a.seq;
                if (a.acked) std::printf("%10.1f ms    tree acked lights #%u in %u us\n", ms(now), a.seq, a.rtt_us);
                else         std::printf("%10.1f ms    tree did NOT ack lights #%u (retrying)\n", ms(now), a.seq);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return 0;
}
