#include "lab.hpp"

#include <cell/cell_fs.h>
#include <cstdio>
#include <cstring>

#include "app_files.hpp"
#include "ps3lab.h"

extern "C" void ps3_log_tee_lab(void);

namespace ps3::lab {
namespace {
bool on = false;
bool firstFrame = true;
} // namespace

void init() {
    CellFsStat st{};
    if (cellFsStat("/dev_hdd0/tmp/ps3lab/job.cfg", &st) != 0) {
        return;
    }
    if (ps3lab_init("dusklight") != 0) {
        std::puts("Dusklight PS3: lab link could not start");
        return;
    }
    on = true;
    ps3_log_tee_lab();
    ps3lab_mark("boot");
    std::puts("Dusklight PS3: lab link on (TCP 40404)");
}

bool enabled() {
    return on;
}

void frame() {
    if (!on) {
        return;
    }
    ps3lab_frame();
    if (firstFrame) {
        firstFrame = false;
        ps3lab_mark("present");
    }
    if (ps3lab_quit_requested()) {
        std::puts("lab: quit requested");
        ps3lab_done(0);
        ps3::app::requestExit();
    }
    char line[128];
    while (ps3lab_poll_cmd(line, sizeof(line))) {
        std::printf("lab: command: %s\n", line);
        if (!ps3::menu::command(line)) {
            std::printf("lab: unknown command: %s\n", line);
        }
    }
    ps3::menu::labFrame();
}

bool pad(int port, uint16_t& digital1, uint16_t& digital2, uint8_t sticks[4], bool& hasSticks) {
    if (!on) {
        return false;
    }
    const uint32_t buttons = ps3lab_pad_buttons(port);
    hasSticks = ps3lab_pad_sticks(port, sticks) != 0;
    // PS3LAB_BTN_*: the low byte is the pad's first digital byte, the high byte its second.
    digital1 = buttons & 0xFF;
    digital2 = (buttons >> 8) & 0xFF;
    return buttons != 0 || hasSticks;
}

} // namespace ps3::lab
