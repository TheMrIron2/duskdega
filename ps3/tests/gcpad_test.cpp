// PC test of gcpad.hpp: through the port's PADClamp, a GameCube stick and trigger must give the game what the
// console's PADClamp gave it.
//   A=dusklight/extern/aurora; g++ -std=c++20 -DTARGET_PC=1 -I$A/include -I$A/lib/dolphin/pad -o gcpad_test ps3/tests/gcpad_test.cpp $A/lib/dolphin/pad/clamp.cpp && ./gcpad_test
#include <cstdio>
#include <cstdlib>

#include "../gcpad.hpp"
#include "clamp.hpp"

using namespace ps3::gcPad;

static int failures = 0;
static void check(bool ok, const char* what, int a = 0, int b = 0) {
    if (!ok && ++failures < 20) {
        std::printf("FAIL %s (%d, %d)\n", what, a, b);
    }
}

// The SDK's ClampStick.
static void consoleClamp(int x, int y, int max, int xy, int min, int& outX, int& outY) {
    const int sx = x < 0 ? -1 : 1, sy = y < 0 ? -1 : 1;
    x = std::max(std::abs(x) - min, 0);
    y = std::max(std::abs(y) - min, 0);
    if (x || y) {
        if (xy * y <= xy * x) {
            const int d = xy * x + (max - xy) * y;
            if (xy * max < d) { x = xy * max * x / d; y = xy * max * y / d; }
        } else {
            const int d = xy * y + (max - xy) * x;
            if (xy * max < d) { x = xy * max * x / d; y = xy * max * y / d; }
        }
    }
    outX = sx * x;
    outY = sy * y;
}

int main() {
    static_assert(ClampRegion.minStick == DeadZone && ClampRegion.minSubstick == DeadZone);
    static_assert(ClampRegion.maxStick == StickMax && ClampRegion.maxSubstick == SubstickMax);
    int worst = 0;
    for (int x = 0; x < 256; ++x) {
        for (int y = 0; y < 256; ++y) {
            Rest rest{true, 128, 128, 128, 128, 30, 30};
            Ps3GcPad pad{true, 0, (unsigned char)x, (unsigned char)y, (unsigned char)x, (unsigned char)y, 0, 0};
            PADStatus status[4]{};
            status[0] = translate(pad, rest);
            PADClamp(status);
            int ex, ey;
            // Past the octagon both give a point on its edge; inside, the same value.
            consoleClamp(std::clamp(x - 128, -87, 87), std::clamp(y - 128, -87, 87), 72, 40, 15, ex, ey);
            worst = std::max({worst, std::abs(status[0].stickX - ex), std::abs(status[0].stickY - ey)});
            check(std::abs(status[0].stickX - ex) <= 1 && std::abs(status[0].stickY - ey) <= 1, "stick", x, y);
            consoleClamp(std::clamp(x - 128, -74, 74), std::clamp(y - 128, -74, 74), 59, 31, 15, ex, ey);
            check(std::abs(status[0].substickX - ex) <= 1 && std::abs(status[0].substickY - ey) <= 1, "c-stick", x, y);
        }
    }
    std::printf("largest stick difference from the console: %d\n", worst);

    // The rest position is taken once.
    Rest rest;
    Ps3GcPad pad{true, 0, 120, 135, 126, 131, 25, 28};
    PADStatus s = translate(pad, rest);
    check(!active(s) && s.stickX == 0 && s.stickY == 0 && s.triggerLeft == 0, "rest");
    pad.l = 225; pad.r = 10;
    s = translate(pad, rest);
    check(s.triggerLeft == 200 && s.triggerRight == 0, "trigger", s.triggerLeft, s.triggerRight);

    // Each button alone.
    const unsigned adapter[] = {PS3_GC_A, PS3_GC_B, PS3_GC_X, PS3_GC_Y, PS3_GC_LEFT, PS3_GC_RIGHT, PS3_GC_DOWN, PS3_GC_UP, PS3_GC_START, PS3_GC_Z, PS3_GC_R, PS3_GC_L};
    const unsigned game[] = {PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_X, PAD_BUTTON_Y, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT, PAD_BUTTON_DOWN, PAD_BUTTON_UP, PAD_BUTTON_START, PAD_TRIGGER_Z, PAD_TRIGGER_R, PAD_TRIGGER_L};
    for (int i = 0; i < 12; ++i) {
        pad.buttons = adapter[i];
        check(translate(pad, rest).button == game[i], "button", i);
    }

    // The menu combination: START last; a plain START, or L + R after it, is the game's.
    MenuCombo combo;
    const auto step = [&](unsigned buttons, bool select, unsigned left) {
        PADStatus p{};
        p.button = buttons;
        const bool got = combo.update(p);
        check(got == select && p.button == left, "combo", buttons, p.button);
    };
    const unsigned L = PAD_TRIGGER_L, R = PAD_TRIGGER_R, S = PAD_BUTTON_START;
    step(S, false, S); step(S | L | R, false, S | L | R); step(0, false, 0);
    step(L | R, false, L | R); step(S | L | R, true, L | R); step(S, true, 0); step(0, false, 0); step(S, false, S);

    PADStatus a{}, b{};
    a.button = PAD_BUTTON_A; a.stickX = 100; b.button = PAD_BUTTON_B; b.stickY = -50; b.substickX = 60; b.triggerLeft = 9;
    merge(a, b);
    check(a.button == (PAD_BUTTON_A | PAD_BUTTON_B) && a.stickX == 100 && a.stickY == 0 && a.substickX == 60 && a.triggerLeft == 9, "merge");

    std::printf(failures ? "%d failures\n" : "ok\n", failures);
    return failures != 0;
}
