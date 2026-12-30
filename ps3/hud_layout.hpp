#pragma once

#include <cmath>
#include <span>

class J2DPane;
class J2DGrafContext;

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

enum class Anchor { TopLeft, TopCenter, TopRight, Center, BottomLeft, BottomCenter, BottomRight };

struct Group {
    J2DPane* pane;
    Anchor anchor;
    bool anchorToView = false;
};

struct Transform {
    Axis x;
    Axis y;
};

Transform paneTransform(const J2DGrafContext& graf, const Group& group);


bool available();
std::span<const Group> current();
const Transform* projected();
void queueTitleLogo();
Transform takeTitleLogoTransform(const J2DGrafContext* graf);

class Scope {
public:
    explicit Scope(std::span<const Group> groups);
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    std::span<const Group> previous_;
};

// Draw a composite widget in one coordinate space, including standalone GX sprites.
class ProjectionScope {
public:
    ProjectionScope(const J2DGrafContext* graf, Anchor anchor);
    ProjectionScope(const J2DGrafContext* graf, float x, float y);
    ProjectionScope(const J2DGrafContext* graf, const Group& group);
    ~ProjectionScope();
    ProjectionScope(const ProjectionScope&) = delete;
    ProjectionScope& operator=(const ProjectionScope&) = delete;

private:
    void apply(Transform transform);

    Transform transform_;
    float projection_[7];
    unsigned scissor_[4];
    bool active_ = false;
};
}
