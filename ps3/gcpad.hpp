#pragma once

#include <algorithm>
#include <cstdlib>

#include <dolphin/pad.h>

#include "gcadapter.h"

// A GameCube pad on the USB adapter, turned into what the game's PADRead gives. No PS3 calls: tests/gcpad_test.cpp.
namespace ps3::gcPad {

struct Rest {
    bool taken = false;
    unsigned char sx = 0, sy = 0, cx = 0, cy = 0, l = 0, r = 0;
};

// PADClamp was widened for sticks that reach 127. A GameCube stick ends near 100, and the console's own clamp took the
// dead zone off and stopped at `max`. This is the value that comes out of the wide clamp as that one.
constexpr int DeadZone = 15, StickMax = 72, SubstickMax = 59; // PADClamp's

inline s8 axis(unsigned char value, unsigned char rest, int max) {
    const int offset = value - rest;
    const int size = std::min(std::abs(offset), 127);
    if (size <= DeadZone) {
        return static_cast<s8>(offset);
    }
    const int range = 127 - DeadZone;
    // Rounded up, as the clamp rounds down.
    const int wide = std::min(DeadZone + ((size - DeadZone) * range + max - 1) / max, 127);
    return static_cast<s8>(offset < 0 ? -wide : wide);
}

inline u8 trigger(unsigned char value, unsigned char rest) {
    return value > rest ? value - rest : 0;
}

// The first report after a pad is plugged in is its rest position, as on the console.
inline PADStatus translate(const Ps3GcPad& pad, Rest& rest) {
    struct Button {
        unsigned adapter;
        u16 game;
    };
    constexpr Button Buttons[] = {
        {PS3_GC_A, PAD_BUTTON_A},         {PS3_GC_B, PAD_BUTTON_B},       {PS3_GC_X, PAD_BUTTON_X},
        {PS3_GC_Y, PAD_BUTTON_Y},         {PS3_GC_LEFT, PAD_BUTTON_LEFT}, {PS3_GC_RIGHT, PAD_BUTTON_RIGHT},
        {PS3_GC_DOWN, PAD_BUTTON_DOWN},   {PS3_GC_UP, PAD_BUTTON_UP},     {PS3_GC_START, PAD_BUTTON_START},
        {PS3_GC_Z, PAD_TRIGGER_Z},        {PS3_GC_R, PAD_TRIGGER_R},      {PS3_GC_L, PAD_TRIGGER_L},
    };
    if (!rest.taken) {
        rest = {true, pad.sx, pad.sy, pad.cx, pad.cy, pad.l, pad.r};
    }
    PADStatus out{};
    for (const auto& button : Buttons) {
        if (pad.buttons & button.adapter) {
            out.button |= button.game;
        }
    }
    out.stickX = axis(pad.sx, rest.sx, StickMax);
    out.stickY = axis(pad.sy, rest.sy, StickMax);
    out.substickX = axis(pad.cx, rest.cx, SubstickMax);
    out.substickY = axis(pad.cy, rest.cy, SubstickMax);
    out.triggerLeft = trigger(pad.l, rest.l);
    out.triggerRight = trigger(pad.r, rest.r);
    return out;
}

inline bool active(const PADStatus& pad) {
    constexpr int Moved = 40;
    return pad.button != 0 || std::abs(pad.stickX) > Moved || std::abs(pad.stickY) > Moved ||
           std::abs(pad.substickX) > Moved || std::abs(pad.substickY) > Moved;
}

// Both pads play as one: every button, and of each stick and trigger the one pushed further.
inline void merge(PADStatus& into, const PADStatus& pad) {
    into.button |= pad.button;
    const auto stick = [](s8& x, s8& y, s8 otherX, s8 otherY) {
        if (otherX * otherX + otherY * otherY > x * x + y * y) {
            x = otherX;
            y = otherY;
        }
    };
    stick(into.stickX, into.stickY, pad.stickX, pad.stickY);
    stick(into.substickX, into.substickY, pad.substickX, pad.substickY);
    into.triggerLeft = std::max(into.triggerLeft, pad.triggerLeft);
    into.triggerRight = std::max(into.triggerRight, pad.triggerRight);
}

// L + R + START stands for SELECT, which this pad lacks. The game does not see that START.
class MenuCombo {
public:
    bool update(PADStatus& pad) {
        constexpr u16 Combo = PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_BUTTON_START;
        const bool start = (pad.button & PAD_BUTTON_START) != 0;
        if (start && !startWasDown && (pad.button & Combo) == Combo) {
            held = true;
        }
        startWasDown = start;
        held = held && start;
        if (held) {
            pad.button &= ~PAD_BUTTON_START;
        }
        return held;
    }

private:
    bool held = false, startWasDown = false;
};

} // namespace ps3::gcPad
