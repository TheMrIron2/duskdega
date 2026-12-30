#pragma once

#include <cmath>

class J2DPane;

namespace ps3::hud {
struct Axis {
    float scale = 1.0f;
    float offset = 0.0f;

    float map(float point) const { return scale * point + offset; }
};

// Keep the edge-facing anchor in place, rounded to the nearest output pixel.
inline Axis integerAxis(float origin, float span, float outputPixels, float anchor) {
    const float unitsPerPixel = span / outputPixels;
    const float scale = 2.0f * unitsPerPixel;
    const float snapped = origin + std::round((anchor - origin) / unitsPerPixel) * unitsPerPixel;
    return {scale, snapped - anchor * scale};
}

struct Targets {
    J2DPane* life;
    J2DPane* rupeesAndKeys;
};

bool enabled();
void setEnabled(bool value);
bool available();
const Targets* current();

class Scope {
public:
    Scope(J2DPane* life, J2DPane* rupeesAndKeys);
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    Targets targets_;
    const Targets* previous_;
};
}
