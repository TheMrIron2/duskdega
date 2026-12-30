#include "button_glyphs.hpp"

#include "global.h"

#include "JSystem/J2DGraph/J2DPicture.h"
#include "JSystem/JKernel/JKRHeap.h"
#include "JSystem/JUtility/JUTTexture.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <unordered_map>
#include <vector>

extern "C" unsigned char ps3_button_glyph_data[], ps3_button_ornament[];

namespace {
enum class Glyph {
    Cross, Circle, Square, Triangle, L2, R2, R1, Start, LeftStick, RightStick, Dpad,
};

constexpr std::size_t GlyphBytes = 32 + 4 * (64 * 64 + 32 * 32 + 16 * 16);

// BTI headers and tile data are stored in the disc format expected by JUTTexture.
asm(".pushsection .data.ps3_button_glyphs,\"aw\",@progbits\n"
    ".balign 32\n"
    ".globl ps3_button_glyph_data\n"
    "ps3_button_glyph_data:\n"
    ".incbin \"" PS3_BUTTON_GLYPH_DATA "\"\n"
    ".balign 32\n"
    "ps3_button_ornament:\n"
    ".incbin \"" PS3_BUTTON_ORNAMENT "\"\n"
    ".popsection\n");

struct Replacement {
    const char* name;
    Glyph glyph;
};

// cross_key_00.bti is a quarter of the D-pad, drawn four times under its direction arrows. It stays stock.
constexpr Replacement Replacements[] = {
    {"tt_zelda_button_a_text.bti", Glyph::Cross},
    {"tt_zelda_button_b_text.bti", Glyph::Circle},
    {"tt_zelda_button_x_text.bti", Glyph::Square},
    {"tt_zelda_button_y_text.bti", Glyph::Triangle},
    {"tt_zelda_button_l_text.bti", Glyph::L2},
    {"tt_zelda_button_r_text.bti", Glyph::R2},
    {"im__zelda_button_r_text.bti", Glyph::R2},
    {"im_zelda_button_z_text.bti", Glyph::R1},
    {"tt_start_00.bti", Glyph::Start},
    {"tt_ia4_3d_btn.bti", Glyph::LeftStick},
    {"c_stick_anim_otah.10.bti", Glyph::RightStick},
    {"font_00.bti", Glyph::Cross},
    {"font_01.bti", Glyph::Circle},
    {"font_02.bti", Glyph::Square},
    {"font_03.bti", Glyph::Triangle},
    {"font_04.bti", Glyph::L2},
    {"font_05.bti", Glyph::R2},
    {"font_06.bti", Glyph::R1},
    {"font_08.bti", Glyph::Dpad},
    {"font_09.bti", Glyph::RightStick},
};

// The coloured shapes and shadows behind the letters.
constexpr const char* Bases[] = {
    "tt_zelda_button_ab_maru.bti", "tt_zelda_button_x_base.bti", "tt_zelda_button_y_base.bti",
    "tt_zelda_button_l_base.bti",  "tt_zelda_button_r_base.bti", "im_zelda_button_z_base.bti",
    "tt_zelda_button_x.bti",       "tt_zelda_button_y.bti",
};

// A clear 4x4 RGBA8 texture: a BTI header and one tile.
alignas(32) unsigned char clearTexture[32 + 64] = {
    6, 2, 0, 4, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 32};

ResTIMG* clear() {
    return reinterpret_cast<ResTIMG*>(clearTexture);
}

ResTIMG* glyphTexture(Glyph glyph) {
    return reinterpret_cast<ResTIMG*>(ps3_button_glyph_data + static_cast<std::size_t>(glyph) * GlyphBytes);
}

bool isGlyph(const ResTIMG* texture) {
    const auto* data = reinterpret_cast<const unsigned char*>(texture);
    return data >= ps3_button_glyph_data && data < ps3_button_glyph_data + 11 * GlyphBytes;
}

// The PlayStation texture for a stock name, or null. A coloured button base becomes clear.
ResTIMG* replacement(const char* textureName) {
    for (const auto& entry : Replacements) {
        if (std::strcmp(textureName, entry.name) == 0) {
            return glyphTexture(entry.glyph);
        }
    }
    for (const char* base : Bases) {
        if (std::strcmp(textureName, base) == 0) {
            return clear();
        }
    }
    return nullptr;
}

bool playStationStyle = true;

// By address of the stock texture. An archive's memory can be used again, so each load brings its entry up to date.
std::unordered_map<const ResTIMG*, ResTIMG*>& replacements() {
    static std::unordered_map<const ResTIMG*, ResTIMG*> map;
    return map;
}

constexpr float LargestSize = 34.0f; // the stock A button
constexpr float ShineMargin = 5.0f;  // how far a highlight may reach over its button

struct Rect {
    float x0, y0, x1, y1;

    bool contains(const Rect& other, float margin) const {
        return other.x0 >= x0 - margin && other.y0 >= y0 - margin && other.x1 <= x1 + margin && other.y1 <= y1 + margin;
    }
    bool contains(float x, float y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
    float width() const { return x1 - x0; }
    float height() const { return y1 - y0; }
};

struct Picture {
    J2DPicture* pane;
    Rect rect; // in the parent's space
    bool done = false;

    const ResTIMG* texture() const { return pane->getTexture(0)->getTexInfo(); }
};

J2DPicture* asPicture(J2DPane* pane) {
    if (pane->getTypeID() != 18) {
        return nullptr;
    }
    auto* picture = static_cast<J2DPicture*>(pane);
    const auto* texture = picture->getTextureCount() ? picture->getTexture(0) : nullptr;
    return texture && texture->getTexInfo() ? picture : nullptr;
}

void hide(Picture& picture) {
    picture.pane->changeTexture(clear(), 0);
    for (auto* child = picture.pane->getFirstChildPane(); child; child = child->getNextChildPane()) {
        if (auto* shine = asPicture(child)) {
            shine->changeTexture(clear(), 0);
        }
    }
    picture.done = true;
}

void show(Picture& picture, float size) {
    auto* pane = picture.pane;
    pane->mTranslateX = (picture.rect.x0 + picture.rect.x1) * 0.5f;
    pane->mTranslateY = (picture.rect.y0 + picture.rect.y1) * 0.5f;
    pane->mBounds.set(-size * 0.5f, -size * 0.5f, size * 0.5f, size * 0.5f);
    pane->mBasePosition = J2DBasePosition_4;
    pane->mRotateOffsetX = pane->mRotateOffsetY = 0.0f;
    pane->rotate(0.0f);
    const JUtility::TColor white(255, 255, 255, 255);
    pane->setBlackWhite(JUtility::TColor(0, 0, 0, 0), white);
    pane->setCornerColor(white);
    picture.done = true;
}

void arrangeSiblings(J2DPane* parent) {
    std::vector<Picture> pictures;
    for (auto* child = parent->getFirstChildPane(); child; child = child->getNextChildPane()) {
        if (auto* pane = asPicture(child)) {
            const auto& box = pane->mBounds;
            const float x = pane->getTranslateX(), y = pane->getTranslateY();
            pictures.push_back({pane, {x + box.i.x, y + box.i.y, x + box.f.x, y + box.f.y}});
        }
    }
    // Letters on a base first: the highlight on a base can share the stick's texture. Then the glyphs on their own,
    // where the first and largest of the stock layers is kept.
    for (const bool withBase : {true, false}) {
        for (auto& glyph : pictures) {
            if (glyph.done || !isGlyph(glyph.texture())) {
                continue;
            }
            const float x = (glyph.rect.x0 + glyph.rect.x1) * 0.5f, y = (glyph.rect.y0 + glyph.rect.y1) * 0.5f;
            const Picture* base = nullptr;
            for (const auto& other : pictures) {
                if (other.texture() == clear() && other.rect.contains(x, y) &&
                    (!base || other.rect.width() < base->rect.width())) {
                    base = &other;
                }
            }
            if (withBase != (base != nullptr)) {
                continue;
            }
            const Rect area = base ? base->rect : glyph.rect;
            for (auto& other : pictures) {
                if (&other != &glyph && !other.done && area.contains(other.rect, ShineMargin) &&
                    (base || isGlyph(other.texture()))) {
                    hide(other);
                }
            }
            show(glyph, std::min(std::sqrt(area.width() * area.height()), LargestSize));
        }
    }
}

bool containsGlyphs(J2DPane* parent) {
    for (auto* child = parent->getFirstChildPane(); child; child = child->getNextChildPane()) {
        const auto* picture = asPicture(child);
        if (picture && isGlyph(picture->getTexture(0)->getTexInfo())) {
            return true;
        }
    }
    return false;
}

void arrangeTree(J2DPane* parent) {
    if (containsGlyphs(parent)) {
        arrangeSiblings(parent);
    }
    for (auto* child = parent->getFirstChildPane(); child; child = child->getNextChildPane()) {
        arrangeTree(child);
    }
}

// The main screen's diamond, in the units of its button group ('cont_n'): the four glyphs are 29 from the middle.
constexpr float MiddleX = -6.0f, MiddleY = 12.0f, Spread = 29.0f;
constexpr float OrnamentSize = 128.0f; // glyphs/ornament.py
float raisedA, raisedB;

using ps3::buttonGlyphs::Placement;

// `from` is where the stock layout and the game's own offsets put the middle of what the pane shows, `origin` the
// pane's own place in that; the pane is scaled about its origin.
constexpr Placement put(u64 tag, float toX, float toY, float scale, float fromX, float fromY, float originX, float originY,
                        const float* raised = nullptr) {
    return {tag, toX - scale * (fromX - originX) - originX, toY - scale * (fromY - originY) - originY, scale, raised};
}

constexpr Placement Diamond[] = {
    put(MULTI_CHAR('abtn_n'), MiddleX, MiddleY + Spread, 0.75f, 4.0f, 10.0f, 4.0f, 10.0f, &raisedA),
    put(MULTI_CHAR('bbtn_n'), MiddleX + Spread, MiddleY, 1.06f, -21.1f, 35.6f, -22.2f, 36.7f, &raisedB),
    put(MULTI_CHAR('xbtn_n'), MiddleX - Spread, MiddleY, 0.97f, 43.5f, 6.0f, 41.0f, 7.0f),
    put(MULTI_CHAR('ybtn_n'), MiddleX, MiddleY - Spread, 0.96f, -10.5f, -23.5f, -9.0f, -26.0f),
    // The items beside their buttons: the usual offset of each is in `from`.
    put(MULTI_CHAR('item_x_n'), -59.0f, 16.0f, 0.8f, 58.7f, 15.5f, 55.0f, 30.0f),
    put(MULTI_CHAR('item_y_n'), -28.0f, -31.0f, 0.8f, -36.5f, -31.5f, -37.0f, -31.0f),
    put(MULTI_CHAR('item_b_n'), 49.0f, 14.0f, 0.7f, -23.5f, 50.5f, -41.0f, 26.0f, &raisedB),
    // What the buttons do, right-aligned: left of each button, for Circle below it.
    {MULTI_CHAR('a_text_n'), -24.0f, 36.0f, 0.9f, &raisedA},
    {MULTI_CHAR('b_text_n'), 80.0f, 2.0f, 0.9f, &raisedB},
    {MULTI_CHAR('x_text_n'), -115.0f, -40.0f, 0.9f, nullptr},
    {MULTI_CHAR('y_text_n'), 0.0f, 12.0f, 0.9f, nullptr},
};

void arrangeDiamond(J2DPane* screen) {
    if (!screen->search(MULTI_CHAR('cont_n')) || !screen->search(MULTI_CHAR('uzu_n')) ||
        !screen->search(MULTI_CHAR('item_b_n'))) {
        return;
    }
    for (const auto& placement : Diamond) {
        if (auto* pane = screen->search(placement.tag)) {
            pane->mPlacement = &placement;
        }
    }
    const auto* group = screen->search(MULTI_CHAR('uzu_n'));
    auto* line = screen->search(MULTI_CHAR('wire'));
    auto* shadow = screen->search(MULTI_CHAR('wire_s'));
    auto* ornament = line ? asPicture(line) : nullptr;
    auto* under = shadow ? asPicture(shadow) : nullptr;
    if (!ornament || !under) {
        return;
    }
    under->changeTexture(clear(), 0);
    ornament->changeTexture(reinterpret_cast<ResTIMG*>(ps3_button_ornament), 0);
    ornament->mBounds.set(0.0f, 0.0f, OrnamentSize, OrnamentSize);
    ornament->translate(MiddleX - group->getTranslateX() - OrnamentSize * 0.5f,
                        MiddleY - group->getTranslateY() - OrnamentSize * 0.5f);
}

constexpr u8 MaxTextures = 4;

// What a style decides about a picture.
struct Look {
    const ResTIMG* textures[MaxTextures]{};
    JGeometry::TBox2<f32> bounds;
    float x, y, rotation, rotationX, rotationY;
    u8 basePosition;
    u32 black, white, corners[4];

    explicit Look(J2DPicture& pane)
        : bounds(pane.mBounds), x(pane.mTranslateX), y(pane.mTranslateY), rotation(pane.mRotateZ),
          rotationX(pane.mRotateOffsetX), rotationY(pane.mRotateOffsetY), basePosition(pane.mBasePosition),
          black(pane.getBlack()), white(pane.getWhite()) {
        for (u8 i = 0; i < std::min(pane.getTextureCount(), MaxTextures); ++i) {
            if (const auto* texture = pane.getTexture(i)) {
                textures[i] = texture->getTexInfo();
            }
        }
        for (int i = 0; i < 4; ++i) {
            corners[i] = pane.corner(i);
        }
    }

    bool sameTextures(const Look& other) const {
        return std::equal(textures, textures + MaxTextures, other.textures);
    }
    bool sameShape(const Look& other) const {
        return std::memcmp(&bounds, &other.bounds, sizeof(bounds)) == 0 && x == other.x && y == other.y &&
               rotation == other.rotation && rotationX == other.rotationX && rotationY == other.rotationY &&
               basePosition == other.basePosition;
    }
    bool sameColours(const Look& other) const {
        return black == other.black && white == other.white && std::equal(corners, corners + 4, other.corners);
    }
};

void apply(J2DPicture& pane, const Look& from, const Look& to) {
    for (u8 i = 0; i < MaxTextures; ++i) {
        if (to.textures[i] && to.textures[i] != from.textures[i]) {
            pane.changeTexture(to.textures[i], i);
        }
    }
    if (!to.sameShape(from)) {
        pane.mBounds = to.bounds;
        // The game may have moved the picture since.
        pane.mTranslateX += to.x - from.x;
        pane.mTranslateY += to.y - from.y;
        pane.mBasePosition = to.basePosition;
        pane.mRotateOffsetX = to.rotationX;
        pane.mRotateOffsetY = to.rotationY;
        pane.rotate(to.rotation);
    }
    if (!to.sameColours(from)) {
        pane.setBlackWhite(JUtility::TColor(to.black), JUtility::TColor(to.white));
        pane.setCornerColor(JUtility::TColor(to.corners[0]), JUtility::TColor(to.corners[1]),
                            JUtility::TColor(to.corners[2]), JUtility::TColor(to.corners[3]));
    }
}

struct Loaded {
    J2DPicture* pane;
    Look stock;
};

void collect(J2DPane* parent, std::vector<Loaded>& pictures) {
    for (auto* child = parent->getFirstChildPane(); child; child = child->getNextChildPane()) {
        if (auto* picture = asPicture(child)) {
            pictures.push_back({picture, Look(*picture)});
        }
        collect(child, pictures);
    }
}

bool replaceTextures(const Loaded& picture) {
    bool any = false;
    for (u8 i = 0; i < MaxTextures; ++i) {
        const auto found = replacements().find(picture.stock.textures[i]);
        if (found != replacements().end()) {
            picture.pane->changeTexture(found->second, i);
            any = true;
        }
    }
    return any;
}
}

struct ps3::buttonGlyphs::Looks {
    Look stock, playStation;
    bool showsPlayStation = true;
};

namespace {
// The picture shows its PlayStation look now. In the layout's own heap, which may go without destructors.
void remember(J2DPicture* pane, const Look& stock) {
    const Look now(*pane);
    if (!now.sameTextures(stock) || !now.sameShape(stock) || !now.sameColours(stock)) {
        pane->mButtonLooks = JKR_NEW ps3::buttonGlyphs::Looks{stock, now};
        ps3::buttonGlyphs::refresh(pane);
    }
}
}

bool ps3::buttonGlyphs::playStation() {
    return playStationStyle;
}

void ps3::buttonGlyphs::setPlayStation(bool on) {
    playStationStyle = on;
}

void ps3::buttonGlyphs::loaded(const char* textureName, const ResTIMG* texture) {
    if (auto* glyph = replacement(textureName)) {
        replacements()[texture] = glyph;
    } else {
        replacements().erase(texture);
    }
}

void ps3::buttonGlyphs::arrange(J2DPane* screen) {
    std::vector<Loaded> pictures;
    collect(screen, pictures);
    bool any = false;
    for (const auto& picture : pictures) {
        any |= replaceTextures(picture);
    }
    if (!any) {
        return;
    }
    // The letters' L is two lines on the mirrored R base, not a texture of its own.
    if (auto* left = screen->search(MULTI_CHAR('g_lbtn'))) {
        if (auto* picture = asPicture(left)) {
            picture->changeTexture(glyphTexture(Glyph::L2), 0);
            for (const u64 line : {MULTI_CHAR('g_lbtn1'), MULTI_CHAR('g_lbtn2')}) {
                if (auto* pane = screen->search(line)) {
                    if (auto* stroke = asPicture(pane)) {
                        stroke->changeTexture(clear(), 0);
                    }
                }
            }
        }
    }
    arrangeTree(screen);
    arrangeDiamond(screen);
    for (const auto& picture : pictures) {
        remember(picture.pane, picture.stock);
    }
}

void ps3::buttonGlyphs::adopt(J2DPicture* icon, const char* textureName) {
    if (auto* glyph = replacement(textureName)) {
        const Look stock(*icon);
        icon->changeTexture(glyph, 0);
        icon->setBlackWhite(JUtility::TColor(0, 0, 0, 0), JUtility::TColor(255, 255, 255, 255));
        remember(icon, stock);
    }
}

void ps3::buttonGlyphs::refresh(J2DPicture* icon) {
    auto* looks = icon->mButtonLooks;
    if (looks && looks->showsPlayStation != playStationStyle) {
        looks->showsPlayStation = playStationStyle;
        apply(*icon, playStationStyle ? looks->stock : looks->playStation,
              playStationStyle ? looks->playStation : looks->stock);
    }
}

void ps3::buttonGlyphs::refresh(J2DPane* screen) {
    for (auto* child = screen->getFirstChildPane(); child; child = child->getNextChildPane()) {
        if (child->getTypeID() == 18) {
            refresh(static_cast<J2DPicture*>(child));
        }
        refresh(child);
    }
}

void ps3::buttonGlyphs::place(const Placement& placement, float* x, float* y, float* scaleX, float* scaleY) {
    if (placement.width) {
        *scaleX *= *placement.width;
        return;
    }
    if (!playStationStyle) {
        return;
    }
    const float amount = placement.raised ? 1.0f - *placement.raised : 1.0f;
    const float scale = std::lerp(1.0f, placement.scale, amount);
    *x += placement.x * amount;
    *y += placement.y * amount;
    *scaleX *= scale;
    *scaleY *= scale;
}

void ps3::buttonGlyphs::keepShape(J2DPane* pane, const float* width) {
    static Placement narrow{0, 0.0f, 0.0f, 1.0f, nullptr};
    narrow.width = width;
    pane->mPlacement = &narrow;
}

void ps3::buttonGlyphs::setRaised(Raised button, float amount) {
    (button == Raised::A ? raisedA : raisedB) = std::clamp(amount, 0.0f, 1.0f);
}

void ps3::buttonGlyphs::release(Looks* looks) {
    JKR_DELETE(looks);
}
