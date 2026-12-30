#include "button_glyphs.hpp"

#include <cstddef>
#include <cstring>

extern "C" unsigned char ps3_button_glyph_data[];

namespace {
enum class Glyph {
    Cross, Circle, Square, Triangle, L2, R2, R1, Start, LeftStick, RightStick, Dpad,
};

constexpr std::size_t GlyphBytes = 32 + 4 * (64 * 64 + 32 * 32 + 16 * 16);

// BTI headers and tile data are stored in the disc format expected by JUTTexture.
asm(".pushsection .data.ps3_button_glyphs,\"aw\",@progbits\n"
    ".balign 32\n"
    "ps3_button_glyph_data:\n"
    ".incbin \"" PS3_BUTTON_GLYPH_DATA "\"\n"
    ".popsection\n");

struct Replacement {
    const char* name;
    Glyph glyph;
};

// The remaining stock texture layers carry button borders, item art and effects.
// Keep directional variants that share an animated or rotated texture.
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
    {"cross_key_00.bti", Glyph::Dpad},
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
}

ResTIMG* ps3::buttonGlyphs::replace(const char* textureName, ResTIMG* original) {
    if (original) {
        for (const auto& entry : Replacements) {
            if (std::strcmp(textureName, entry.name) == 0) {
                return reinterpret_cast<ResTIMG*>(
                    ps3_button_glyph_data + static_cast<std::size_t>(entry.glyph) * GlyphBytes);
            }
        }
    }
    return original;
}
