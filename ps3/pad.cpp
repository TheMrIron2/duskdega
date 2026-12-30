#include <algorithm>
#include <array>

#include <dolphin/pad.h>
#include <io/pad.h>

#include "debug_menu.hpp"
#include "gcpad.hpp"
#include "lab.hpp"
#include "replay.hpp"

namespace {
constexpr u32 Connected = 1;
constexpr u32 RumbleCapability = 1 << 4;
bool initialized = false;
std::array<PADStatus, PAD_CHANMAX> previous{};
std::array<bool, PAD_CHANMAX> connected{};
std::array<bool, PAD_CHANMAX> hasSample{};
u16 rawDigital[PAD_CHANMAX][2]{};
u8 rawSticks[PAD_CHANMAX][4]{{128, 128, 128, 128}, {128, 128, 128, 128}, {128, 128, 128, 128}, {128, 128, 128, 128}};

// A GameCube pad on the USB adapter shares port 0 with the first PS3 pad: the game has one player.
int gcPort = -1; // the adapter's port, -1 for none
bool gcInUse = false; // the last input came from it, so it gets the rumble
ps3::gcPad::Rest gcRest;
ps3::gcPad::MenuCombo gcMenuCombo;

bool readGameCube(PADStatus& out) {
    Ps3GcPad pads[PS3_GCADAPTER_PORTS];
    ps3_gcadapter_read(pads);
    if (gcPort < 0 || !pads[gcPort].connected) {
        const auto* first = std::find_if(std::begin(pads), std::end(pads), [](const Ps3GcPad& pad) { return pad.connected; });
        gcPort = first == std::end(pads) ? -1 : static_cast<int>(first - pads);
        gcRest = {};
        gcMenuCombo = {};
        gcInUse = false;
    }
    if (gcPort < 0) {
        return false;
    }
    out = ps3::gcPad::translate(pads[gcPort], gcRest);
    return true;
}

void stopMotors() {
    padActParam still{};
    if (connected[0]) {
        ioPadSetActDirect(0, &still);
    }
    ps3_gcadapter_rumble(gcPort, false);
}

s8 axis(u16 value, bool invert = false) {
    const int centered = std::min<int>(value, 255) - 128;
    return std::clamp(invert ? -centered : centered, -127, 127);
}

PADStatus translate(const padData& data) {
    PADStatus out{};
    const auto bits1 = data.button[PAD_BUTTON_OFFSET_DIGITAL1];
    const auto bits2 = data.button[PAD_BUTTON_OFFSET_DIGITAL2];
    const auto digital = [&](u16 bits, u16 mask, u16 button) {
        if ((bits & mask) != 0) {
            out.button |= button;
        }
    };
    digital(bits1, PAD_CTRL_LEFT, PAD_BUTTON_LEFT);
    digital(bits1, PAD_CTRL_RIGHT, PAD_BUTTON_RIGHT);
    digital(bits1, PAD_CTRL_UP, PAD_BUTTON_UP);
    digital(bits1, PAD_CTRL_DOWN, PAD_BUTTON_DOWN);
    digital(bits1, PAD_CTRL_START, PAD_BUTTON_START);
    digital(bits2, PAD_CTRL_CROSS, PAD_BUTTON_A);
    digital(bits2, PAD_CTRL_CIRCLE, PAD_BUTTON_B);
    digital(bits2, PAD_CTRL_SQUARE, PAD_BUTTON_X);
    digital(bits2, PAD_CTRL_TRIANGLE, PAD_BUTTON_Y);
    digital(bits2, PAD_CTRL_R1, PAD_TRIGGER_Z);
    digital(bits2, PAD_CTRL_L2, PAD_TRIGGER_L);
    digital(bits2, PAD_CTRL_R2, PAD_TRIGGER_R);

    if (bits1 & PAD_CTRL_SELECT) out.extButton |= PAD_BUTTON_BACK;
    if (bits1 & PAD_CTRL_L3) out.extButton |= PAD_BUTTON_LEFT_STICK;
    if (bits1 & PAD_CTRL_R3) out.extButton |= PAD_BUTTON_RIGHT_STICK;
    out.stickX = axis(data.button[PAD_BUTTON_OFFSET_ANALOG_LEFT_X]);
    out.stickY = axis(data.button[PAD_BUTTON_OFFSET_ANALOG_LEFT_Y], true);
    out.substickX = axis(data.button[PAD_BUTTON_OFFSET_ANALOG_RIGHT_X]);
    out.substickY = axis(data.button[PAD_BUTTON_OFFSET_ANALOG_RIGHT_Y], true);
    const auto pressure = [&](unsigned field, u16 digitalMask) -> u8 {
        if (data.len > static_cast<s32>(field)) {
            return std::min<u16>(data.button[field], 255);
        }
        return (bits2 & digitalMask) ? 255 : 0;
    };
    out.triggerLeft = pressure(PAD_BUTTON_OFFSET_PRESS_L2, PAD_CTRL_L2);
    out.triggerRight = pressure(PAD_BUTTON_OFFSET_PRESS_R2, PAD_CTRL_R2);
    out.analogA = pressure(PAD_BUTTON_OFFSET_PRESS_CROSS, PAD_CTRL_CROSS);
    out.analogB = pressure(PAD_BUTTON_OFFSET_PRESS_CIRCLE, PAD_CTRL_CIRCLE);
    return out;
}

// The menu reads PS3 buttons. Every button has one: the menu waits for all of them to come up.
void menuButtons(const PADStatus& pad, bool select, u16& digital1, u16& digital2) {
    struct Button {
        u16 game, digital1, digital2;
    };
    constexpr Button Buttons[] = {
        {PAD_BUTTON_LEFT, PAD_CTRL_LEFT, 0}, {PAD_BUTTON_RIGHT, PAD_CTRL_RIGHT, 0}, {PAD_BUTTON_UP, PAD_CTRL_UP, 0},
        {PAD_BUTTON_DOWN, PAD_CTRL_DOWN, 0}, {PAD_BUTTON_START, PAD_CTRL_START, 0}, {PAD_BUTTON_A, 0, PAD_CTRL_CROSS},
        {PAD_BUTTON_B, 0, PAD_CTRL_CIRCLE},  {PAD_BUTTON_X, 0, PAD_CTRL_SQUARE},    {PAD_BUTTON_Y, 0, PAD_CTRL_TRIANGLE},
        {PAD_TRIGGER_Z, 0, PAD_CTRL_R1},     {PAD_TRIGGER_L, 0, PAD_CTRL_L2},       {PAD_TRIGGER_R, 0, PAD_CTRL_R2},
    };
    for (const auto& button : Buttons) {
        if (pad.button & button.game) {
            digital1 |= button.digital1;
            digital2 |= button.digital2;
        }
    }
    if (select) {
        digital1 |= PAD_CTRL_SELECT;
    }
}
}

BOOL PADInit() {
    static const bool adapter = (ps3_gcadapter_init(), true);
    (void)adapter;
    if (!initialized) {
        const u32 result = ioPadInit(PAD_CHANMAX);
        initialized = result == PAD_OK || result == PAD_ERROR_ALREADY_INITIALIZED;
    }
    return initialized;
}

u32 PADRead(PADStatus* status) {
    if (!status) {
        return 0;
    }
    padInfo2 info{};
    const bool available = PADInit() && ioPadGetInfo2(&info) == PAD_OK;
    PADStatus gameCube{};
    const bool hasGameCube = readGameCube(gameCube);
    u32 rumble = 0;
    for (u32 port = 0; port < PAD_CHANMAX; ++port) {
        const bool real = available && (info.port_status[port] & Connected) != 0;
        // Lab runs drive port 0 by script, with or without a controller plugged in.
        u16 script1 = 0, script2 = 0;
        u8 scriptSticks[4]{};
        bool scriptHasSticks = false;
        const bool scripted = ps3::lab::pad(port, script1, script2, scriptSticks, scriptHasSticks);
        const bool present = real || (port == 0 && (ps3::lab::enabled() || hasGameCube));
        status[port] = {};
        if (!present) {
            connected[port] = false;
            hasSample[port] = false;
            status[port].err = PAD_ERR_NO_CONTROLLER;
            continue;
        }
        if (!real) {
            connected[port] = false;
        } else if (!connected[port]) {
            connected[port] = true;
            if (info.device_capability[port] & (1u << 1)) {
                ioPadSetPortSetting(port, PAD_SETTINGS_PRESS_ON);
            }
        }
        if (real && (info.device_capability[port] & RumbleCapability)) {
            rumble |= PAD_CHAN0_BIT >> port;
        }
        padData data{};
        const bool readOk = !real || ioPadGetData(port, &data) == PAD_OK;
        if (readOk && data.len > PAD_BUTTON_OFFSET_ANALOG_LEFT_Y) {
            rawDigital[port][0] = data.button[PAD_BUTTON_OFFSET_DIGITAL1];
            rawDigital[port][1] = data.button[PAD_BUTTON_OFFSET_DIGITAL2];
            rawSticks[port][0] = data.button[PAD_BUTTON_OFFSET_ANALOG_LEFT_X];
            rawSticks[port][1] = data.button[PAD_BUTTON_OFFSET_ANALOG_LEFT_Y];
            rawSticks[port][2] = data.button[PAD_BUTTON_OFFSET_ANALOG_RIGHT_X];
            rawSticks[port][3] = data.button[PAD_BUTTON_OFFSET_ANALOG_RIGHT_Y];
        } else if (!real) {
            rawDigital[port][0] = rawDigital[port][1] = 0;
            rawSticks[port][0] = rawSticks[port][1] = rawSticks[port][2] = rawSticks[port][3] = 128;
        }
        static bool wasScripted = false;
        if (readOk && port == 0 && (scripted || wasScripted || !real)) {
            // The real pad's last state with the script's buttons added and its sticks in place of the pad's. One
            // more pass after the script ends, so its buttons are seen released.
            wasScripted = scripted;
            data = {};
            data.len = PAD_BUTTON_OFFSET_ANALOG_LEFT_Y + 1;
            data.button[PAD_BUTTON_OFFSET_DIGITAL1] = rawDigital[port][0] | script1;
            data.button[PAD_BUTTON_OFFSET_DIGITAL2] = rawDigital[port][1] | script2;
            const u8* sticks = scriptHasSticks ? scriptSticks : rawSticks[port];
            data.button[PAD_BUTTON_OFFSET_ANALOG_LEFT_X] = sticks[0];
            data.button[PAD_BUTTON_OFFSET_ANALOG_LEFT_Y] = sticks[1];
            data.button[PAD_BUTTON_OFFSET_ANALOG_RIGHT_X] = sticks[2];
            data.button[PAD_BUTTON_OFFSET_ANALOG_RIGHT_Y] = sticks[3];
        }
        u16 menu1 = rawDigital[port][0], menu2 = rawDigital[port][1];
        if (!readOk) {
            status[port].err = PAD_ERR_TRANSFER;
        } else if (data.len > PAD_BUTTON_OFFSET_ANALOG_LEFT_Y) {
            previous[port] = status[port] = translate(data);
            hasSample[port] = true;
            menu1 = data.button[PAD_BUTTON_OFFSET_DIGITAL1];
            menu2 = data.button[PAD_BUTTON_OFFSET_DIGITAL2];
        } else if (hasSample[port]) {
            // The PS3 sends nothing while the pad does not change: the last state stands.
            status[port] = previous[port];
        } else {
            status[port].err = PAD_ERR_NOT_READY;
        }
        if (port == 0 && hasGameCube) {
            if (status[port].err != PAD_ERR_NONE) {
                status[port] = {};
            }
            if (ps3::gcPad::active(gameCube) != ps3::gcPad::active(status[port])) {
                const bool now = ps3::gcPad::active(gameCube);
                if (now != gcInUse) {
                    stopMotors();
                    gcInUse = now;
                }
            }
            const bool select = gcMenuCombo.update(gameCube);
            menuButtons(gameCube, select, menu1, menu2);
            ps3::gcPad::merge(status[port], gameCube);
            rumble |= PAD_CHAN0_BIT;
        }
        if (port == 0 && (hasSample[port] || hasGameCube)) {
            // The debug menu (SELECT) and screenshots (L3) see every read, fresh or repeated, and while the menu
            // has the pad the game gets an idle pad in both cases.
            ps3::menu::onPad(menu1, menu2, status[port]);
        }
    }
    if (ps3::lab::enabled()) {
        ps3::replay::step(status[0]);
    }
    return rumble;
}

BOOL PADReset(u32 mask) {
    if (!PADInit()) {
        return FALSE;
    }
    for (u32 port = 0; port < PAD_CHANMAX; ++port) {
        if ((mask & (PAD_CHAN0_BIT >> port)) != 0) {
            ioPadClearBuf(port);
            hasSample[port] = false;
        }
    }
    return TRUE;
}

BOOL PADRecalibrate(u32 mask) {
    if (mask & PAD_CHAN0_BIT) {
        gcRest = {};
    }
    return PADReset(mask);
}
void PADSetSpec(u32) {}
void PADSetAnalogMode(u32) {}

void PADControlMotor(u32 port, u32 command) {
    if (port >= PAD_CHANMAX || command > PAD_MOTOR_STOP_HARD) {
        return;
    }
    if (port == 0 && gcPort >= 0 && (gcInUse || !connected[port])) {
        ps3_gcadapter_rumble(gcPort, command == PAD_MOTOR_RUMBLE);
        return;
    }
    if (!connected[port]) { // connected: a real pad
        return;
    }
    padActParam actuation{};
    if (command == PAD_MOTOR_RUMBLE) {
        actuation.small_motor = 1;
        actuation.large_motor = 160;
    }
    ioPadSetActDirect(port, &actuation);
}

void PADControlAllMotors(const u32* commands) {
    if (!commands) {
        return;
    }
    for (u32 port = 0; port < PAD_CHANMAX; ++port) {
        PADControlMotor(port, commands[port]);
    }
}
