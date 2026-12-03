// tree_test: check the wireless light tree from the BeaglePlay, without running a race.
//   sudo systemctl stop firmware               (only one program can have the base station's port)
//   ./build/firmware/tree_test                 each light on for 0.6 s, one at a time
//   ./build/firmware/tree_test seq             a mock start: ready, blue, yellow, yellow, both greens
//   ./build/firmware/tree_test [seq] <device>  another port than /dev/ruff-radio
// Every step prints whether the tree acknowledged it and how long that took. Each name printed
// should match the light that comes on: that checks tree_lights.h against the wiring.
#include "light_tree/LightTree.hpp"
#include "radio/SerialLink.hpp"
#include <tree_lights.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>

static std::atomic<bool> g_stop{ false };

// Keep the tree polled for ms milliseconds (sends, acks, resends all happen in poll()).
static void run_for(LightTree& tree, int ms) {
    const uint64_t end = monotonic_ns() + uint64_t(ms) * 1'000'000;
    while (!g_stop && monotonic_ns() < end) {
        tree.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

// Send what's been set, wait for the base station's report on it, and print it.
static void show(LightTree& tree, const char* what) {
    tree.flush();
    const uint64_t end = monotonic_ns() + 300'000'000;
    while (!g_stop && !tree.last_ack().received && monotonic_ns() < end) {
        tree.poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const LightTree::Ack& a = tree.last_ack();
    if (!a.received)   std::printf("  %-22s no answer from the base station\n", what);
    else if (!a.acked) std::printf("  %-22s NOT acked: tree off or out of range? (retrying)\n", what);
    else               std::printf("  %-22s acked in %u us\n", what, a.rtt_us);
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::signal(SIGINT,  [](int) { g_stop = true; });
    std::signal(SIGTERM, [](int) { g_stop = true; });

    bool        seq = false;
    const char* dev = std::getenv("RUFF_RADIO_DEV") ? std::getenv("RUFF_RADIO_DEV") : "/dev/ruff-radio";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "seq") == 0) seq = true;
        else                                  dev = argv[i];
    }

    auto link = std::make_shared<SerialLink>(dev);
    for (int i = 0; i < 30 && !link->is_open() && !g_stop; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (!link->is_open()) {
        std::fprintf(stderr, "tree_test: can't open %s: base station plugged in? firmware stopped?\n", dev);
        return 1;
    }

    LightTree tree(link);
    std::printf("tree_test: waiting for the tree on %s...\n", dev);
    for (int i = 0; i < 300 && !tree.online() && !g_stop; ++i) run_for(tree, 10);
    if (!tree.online())
        std::fprintf(stderr, "tree_test: no status from the tree yet (powered? in range?), trying anyway\n");

    if (!seq) {
        for (const tree::Light& l : tree::kLights) {
            if (g_stop) break;
            tree.on(l.id);
            show(tree, l.id);
            run_for(tree, 600);
            tree.off(l.id);
        }
    } else {
        tree.on("green_both_align");                                  show(tree, "ready");       run_for(tree, 1000);
        tree.off("green_both_align");
        tree.onGroup({ "left_blue", "right_blue" });                  show(tree, "blue");        run_for(tree, 1000);
        tree.offGroup({ "left_blue", "right_blue" });
        tree.onGroup({ "left_yellow_1", "right_yellow_1" });          show(tree, "yellow 1");    run_for(tree, 1000);
        tree.offGroup({ "left_yellow_1", "right_yellow_1" });
        tree.onGroup({ "left_yellow_2", "right_yellow_2" });          show(tree, "yellow 2");    run_for(tree, 1000);
        tree.offGroup({ "left_yellow_2", "right_yellow_2" });
        tree.onGroup({ "left_green", "right_green" });                show(tree, "both greens"); run_for(tree, 2000);
    }

    tree.allOff();
    show(tree, "all off");
    return 0;
}
