#include "hud_layout.hpp"
#include "reference_gx.h"

extern "C" unsigned dev_output_height(void);

namespace {
bool integerHud = false;
const ps3::hud::Targets* targets = nullptr;
}

namespace ps3::hud {
bool enabled() { return integerHud; }
void setEnabled(bool value) { integerHud = value; }

bool available() {
    return ps3_gx_render_height() == 1080 && dev_output_height() == 1080;
}

const Targets* current() { return targets; }

Scope::Scope(J2DPane* life, J2DPane* rupeesAndKeys)
    : targets_{life, rupeesAndKeys}, previous_(targets) {
    targets = enabled() && available() ? &targets_ : nullptr;
}

Scope::~Scope() {
    targets = previous_;
}
}
