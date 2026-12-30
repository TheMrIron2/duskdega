#include "hud_layout.hpp"
#include "reference_gx.h"
#include "global.h"

#include "JSystem/J2DGraph/J2DOrthoGraph.h"
#include "JSystem/J2DGraph/J2DPane.h"
#include <gx.h>
#include <algorithm>

extern "C" unsigned dev_output_height(void);

namespace {
using ps3::hud::Anchor;
using ps3::hud::Transform;

bool titleLogoQueued = false;
std::span<const ps3::hud::Group> groups;
const Transform* projectionTransform = nullptr;

float horizontalAnchor(Anchor anchor) {
    switch (anchor) {
    case Anchor::TopLeft:
    case Anchor::BottomLeft: return 0.0f;
    case Anchor::TopRight:
    case Anchor::BottomRight: return 1.0f;
    default: return 0.5f;
    }
}

float verticalAnchor(Anchor anchor) {
    switch (anchor) {
    case Anchor::TopLeft:
    case Anchor::TopCenter:
    case Anchor::TopRight: return 0.0f;
    case Anchor::Center: return 0.5f;
    default: return 1.0f;
    }
}

const JGeometry::TBox2<float>* orthoView(const J2DGrafContext* graf) {
    if (!graf || graf->getGrafType() != 1) {
        return nullptr;
    }
    const auto* view = static_cast<const J2DOrthoGraph*>(graf)->getOrtho();
    return view->isValid() && view->getWidth() > 0.0f && view->getHeight() > 0.0f ? view : nullptr;
}

Transform makeTransform(const JGeometry::TBox2<float>& view, float x, float y) {
    return {ps3::hud::integerAxis(view.i.x, view.getWidth(), 1920.0f, x),
            ps3::hud::integerAxis(view.i.y, view.getHeight(), 1080.0f, y)};
}

bool canProject() {
    return !projectionTransform && ps3::hud::available();
}
}

namespace ps3::hud {
bool available() {
    return ps3_gx_render_height() == 1080 && dev_output_height() == 1080;
}

std::span<const Group> current() { return groups; }
const Transform* projected() { return projectionTransform; }

void queueTitleLogo() {
    titleLogoQueued = true;
}

Transform takeTitleLogoTransform(const J2DGrafContext* graf) {
    const bool queued = titleLogoQueued;
    titleLogoQueued = false;
    if (queued && available()) {
        if (const auto* view = orthoView(graf)) {
            return makeTransform(*view, (view->i.x + view->f.x) * 0.5f,
                                 (view->i.y + view->f.y) * 0.5f);
        }
    }
    return {};
}

Transform paneTransform(const J2DGrafContext& graf, const Group& group) {
    const auto* view = orthoView(&graf);
    if (!view || !group.pane) {
        return {};
    }
    if (group.anchorToView) {
        return makeTransform(*view, std::lerp(view->i.x, view->f.x, horizontalAnchor(group.anchor)),
                             std::lerp(view->i.y, view->f.y, verticalAnchor(group.anchor)));
    }
    const auto& box = group.pane->mBounds;
    const auto matrix = group.pane->getGlbMtx();
    const float fractions[] = {horizontalAnchor(group.anchor), verticalAnchor(group.anchor)};
    float center[2];
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto* row = matrix[axis];
        const float x0 = row[0] * box.i.x;
        const float x1 = row[0] * box.f.x;
        const float y0 = row[1] * box.i.y;
        const float y1 = row[1] * box.f.y;
        center[axis] = row[3] + std::lerp(std::min(x0, x1), std::max(x0, x1), fractions[axis]) +
                       std::lerp(std::min(y0, y1), std::max(y0, y1), fractions[axis]);
    }
    return makeTransform(*view, center[0], center[1]);
}

Scope::Scope(std::span<const Group> targets) : previous_(groups) {
    groups = available() && !projected() ? targets : std::span<const Group>{};
}

Scope::~Scope() {
    groups = previous_;
}

ProjectionScope::ProjectionScope(const J2DGrafContext* graf, Anchor anchor) {
    if (canProject()) {
        if (const auto* view = orthoView(graf)) {
            apply(makeTransform(*view, std::lerp(view->i.x, view->f.x, horizontalAnchor(anchor)),
                                std::lerp(view->i.y, view->f.y, verticalAnchor(anchor))));
        }
    }
}

ProjectionScope::ProjectionScope(const J2DGrafContext* graf, float x, float y) {
    if (canProject()) {
        if (const auto* view = orthoView(graf)) {
            apply(makeTransform(*view, x, y));
        }
    }
}

ProjectionScope::ProjectionScope(const J2DGrafContext* graf, const Group& group) {
    if (canProject() && graf && group.pane) {
        apply(paneTransform(*graf, group));
    }
}

void ProjectionScope::apply(Transform transform) {
    if (transform.x.scale == 1.0f && transform.y.scale == 1.0f &&
        transform.x.offset == 0.0f && transform.y.offset == 0.0f) {
        return;
    }
    GXGetProjectionv(projection_);
    if (projection_[0] != static_cast<float>(GX_ORTHOGRAPHIC)) {
        return;
    }
    GXGetScissor(&scissor_[0], &scissor_[1], &scissor_[2], &scissor_[3]);

    float scaled[7];
    std::copy_n(projection_, 7, scaled);
    scaled[1] *= transform.x.scale;
    scaled[2] += projection_[1] * transform.x.offset;
    scaled[3] *= transform.y.scale;
    scaled[4] += projection_[3] * transform.y.offset;
    GXSetProjectionv(scaled);

    transform_ = transform;
    projectionTransform = &transform_;
    active_ = true;
}

ProjectionScope::~ProjectionScope() {
    if (active_) {
        GXSetProjectionv(projection_);
        GXSetScissor(scissor_[0], scissor_[1], scissor_[2], scissor_[3]);
        projectionTransform = nullptr;
    }
}
}
