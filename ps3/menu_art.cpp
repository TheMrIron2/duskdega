#include "menu_art.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string_view>
#include <vector>

#include "font_terminus16.h"

extern "C" const unsigned char ps3_button_glyph_data[]; // glyphs/buttons.bti

namespace {
using Bytes = std::span<const std::uint8_t>;
using ps3::menuArt::Height;
using ps3::menuArt::Width;

std::uint32_t be16(const std::uint8_t* p) { return p[0] << 8 | p[1]; }
std::uint32_t be32(const std::uint8_t* p) { return be16(p) << 16 | be16(p + 2); }

// ---- The disc's files -------------------------------------------------------------------------------------------

std::vector<std::uint8_t> unpack(Bytes in) {
    if (in.size() < 16 || std::memcmp(in.data(), "Yaz0", 4) != 0) {
        return {in.begin(), in.end()};
    }
    const std::size_t size = be32(in.data() + 4);
    if (size > 4u << 20) {
        return {};
    }
    std::vector<std::uint8_t> out;
    out.reserve(size);
    std::size_t at = 16;
    unsigned flags = 0, left = 0;
    while (out.size() < size) {
        if (left == 0) {
            if (at >= in.size()) {
                return {};
            }
            flags = in[at++];
            left = 8;
        }
        if (flags & 0x80) {
            if (at >= in.size()) {
                return {};
            }
            out.push_back(in[at++]);
        } else {
            if (at + 1 >= in.size()) {
                return {};
            }
            const std::size_t back = ((in[at] & 15u) << 8 | in[at + 1]) + 1;
            std::size_t count = in[at] >> 4;
            at += 2;
            if (count == 0) {
                if (at >= in.size()) {
                    return {};
                }
                count = in[at++] + 16u;
            }
            count += 2;
            if (back > out.size()) {
                return {};
            }
            for (; count != 0 && out.size() < size; --count) {
                out.push_back(out[out.size() - back]);
            }
        }
        flags <<= 1;
        --left;
    }
    return out;
}

// A file of an RARC archive, by name.
Bytes find(Bytes arc, std::string_view name) {
    if (arc.size() < 64 || std::memcmp(arc.data(), "RARC", 4) != 0) {
        return {};
    }
    const std::size_t data = be32(&arc[12]) + 32, files = be32(&arc[40]), entries = be32(&arc[44]) + 32,
                      names = be32(&arc[52]) + 32;
    for (std::size_t i = 0; i < files && entries + (i + 1) * 20 <= arc.size(); ++i) {
        const auto* entry = &arc[entries + i * 20];
        const std::size_t text = names + (be32(entry + 4) & 0xFFFFFF), from = data + be32(entry + 8), size = be32(entry + 12);
        if ((entry[4] & 1) && text + name.size() < arc.size() && from <= arc.size() && size <= arc.size() - from &&
            std::memcmp(&arc[text], name.data(), name.size()) == 0 && arc[text + name.size()] == 0) {
            return arc.subspan(from, size);
        }
    }
    return {};
}

// ---- Pictures ---------------------------------------------------------------------------------------------------

struct Picture {
    int w = 0, h = 0;
    std::vector<std::uint8_t> light, alpha;

    explicit operator bool() const { return w != 0; }
};

// The grey GX formats: I4, I8, IA4 and IA8. As on the GameCube, the I ones have their light for alpha too.
Picture decode(const std::uint8_t* in, std::size_t size, unsigned format, int w, int h) {
    constexpr int TileW[] = {8, 8, 8, 4}, TileH[] = {8, 4, 4, 4};
    if (format > 3 || w <= 0 || h <= 0 || w > 1024 || h > 1024) {
        return {};
    }
    const int tw = TileW[format], th = TileH[format];
    if (size < static_cast<std::size_t>((w + tw - 1) / tw * ((h + th - 1) / th)) * 32) {
        return {};
    }
    Picture out{w, h, std::vector<std::uint8_t>(w * h), std::vector<std::uint8_t>(w * h)};
    for (int ty = 0; ty < h; ty += th) {
        for (int tx = 0; tx < w; tx += tw, in += 32) {
            for (int i = 0; i < tw * th; ++i) {
                const int x = tx + i % tw, y = ty + i / tw;
                std::uint8_t light, alpha;
                switch (format) {
                case 0: light = alpha = (in[i / 2] >> (i & 1 ? 0 : 4) & 15) * 17; break;
                case 1: light = alpha = in[i]; break;
                case 2: light = (in[i] & 15) * 17; alpha = (in[i] >> 4) * 17; break;
                default: light = in[i * 2 + 1]; alpha = in[i * 2]; break;
                }
                if (x < w && y < h) {
                    out.light[y * w + x] = light;
                    out.alpha[y * w + x] = alpha;
                }
            }
        }
    }
    return out;
}

Picture picture(Bytes arc, std::string_view name) {
    const Bytes file = find(arc, name);
    if (file.size() < 32 || be32(&file[28]) >= file.size()) {
        return {};
    }
    const std::size_t from = be32(&file[28]);
    return decode(&file[from], file.size() - from, file[0], be16(&file[2]), be16(&file[4]));
}

struct Font {
    int cell = 0, across = 0, down = 0, sheet = 0; // its letters stand in square sheets of cells
    unsigned first = 0, last = 0, widthFirst = 0;
    std::vector<std::uint8_t> widths;              // the room before the ink and the width, of each letter
    std::vector<Picture> sheets;

    explicit operator bool() const { return !sheets.empty(); }
};

Font font(Bytes file) {
    Font out;
    unsigned codes = 0;
    if (file.size() < 32 || std::memcmp(file.data(), "FONTbfn1", 8) != 0) {
        return {};
    }
    for (std::size_t at = 32; at + 32 <= file.size();) {
        const auto* block = &file[at];
        const std::size_t size = be32(block + 4);
        if (size < 16 || size > file.size() - at) {
            return {};
        }
        if (std::memcmp(block, "MAP1", 4) == 0 && be16(block + 8) == 0) {
            out.first = be16(block + 10);
            out.last = be16(block + 12);
        } else if (std::memcmp(block, "WID1", 4) == 0) {
            out.widthFirst = be16(block + 8);
            out.widths.assign(block + 12, block + size);
        } else if (std::memcmp(block, "GLY1", 4) == 0) {
            const std::size_t bytes = be32(block + 16);
            const int w = be16(block + 26), h = be16(block + 28);
            codes = be16(block + 10) + 1;
            out.cell = be16(block + 12);
            out.across = be16(block + 22);
            out.down = be16(block + 24);
            if (out.cell == 0 || out.across == 0 || out.down == 0 || out.across * out.cell > w || out.down * out.cell > h) {
                return {};
            }
            for (std::size_t from = 32; bytes != 0 && from + bytes <= size; from += bytes) {
                out.sheets.push_back(decode(block + from, bytes, be16(block + 20), w, h));
                if (!out.sheets.back()) {
                    return {};
                }
            }
        }
        at += size;
    }
    out.sheet = out.across * out.down;
    const bool whole = out.last >= '~' && out.first <= ' ' && out.widthFirst == 0 && out.sheet != 0 &&
                       codes <= out.sheets.size() * out.sheet && out.widths.size() >= ('~' - out.first + 1) * 2;
    return whole ? out : Font{};
}

struct {
    Font letters;
    Picture cracks, relief, scroll, trim, arrow;
    bool ready = false;
} art;

// ---- Painting ---------------------------------------------------------------------------------------------------

std::uint32_t* canvas;

struct Tint {
    std::uint32_t dark, light; // the colours of a picture's black and white, as J2D gives them
};

std::uint32_t mix(std::uint32_t a, std::uint32_t b, unsigned t) { // t: 0..256
    const std::uint32_t rb = ((a & 0xFF00FF) * (256 - t) + (b & 0xFF00FF) * t) >> 8;
    const std::uint32_t ag = (a >> 8 & 0xFF00FF) * (256 - t) + (b >> 8 & 0xFF00FF) * t;
    return (rb & 0xFF00FF) | (ag & 0xFF00FF00);
}

void put(std::uint32_t& to, std::uint32_t colour) {
    const unsigned a = colour >> 24, under = to >> 24;
    if (a == 255 || under == 0) {
        to = colour;
    } else if (a != 0) {
        const unsigned all = a + under * (255 - a) / 255;
        to = (mix(to, colour, a * 256 / all) & 0xFFFFFF) | all << 24;
    }
}

std::uint32_t fade(std::uint32_t colour, unsigned alpha) {
    return (colour & 0xFFFFFF) | (colour >> 24) * alpha / 255 << 24;
}

void fill(int x, int y, int w, int h, std::uint32_t top, std::uint32_t bottom) {
    for (int j = std::max(y, 0); j < std::min(y + h, Height); ++j) {
        const std::uint32_t colour = top == bottom ? top : mix(top, bottom, (j - y) * 256 / h);
        for (int i = std::max(x, 0); i < std::min(x + w, Width); ++i) {
            put(canvas[j * Width + i], colour);
        }
    }
}

void fill(int x, int y, int w, int h, std::uint32_t colour) {
    fill(x, y, w, h, colour, colour);
}

void frame(int x, int y, int w, int h, std::uint32_t light, std::uint32_t dark) {
    fill(x, y, w, 1, light);
    fill(x, y + 1, 1, h - 2, light);
    fill(x, y + h - 1, w, 1, dark);
    fill(x + w - 1, y + 1, 1, h - 2, dark);
}

// A part of a picture (in 1/256 of its pixels), smoothly scaled. Negative steps mirror it.
void draw(const Picture& from, int x, int y, int w, int h, int u0, int v0, int du, int dv, Tint tint, unsigned alpha = 255) {
    if (!from) {
        return;
    }
    const auto wrap = [](int i, int n) { return i < 0 ? i % n + (i % n != 0 ? n : 0) : i < n ? i : i % n; };
    for (int j = std::max(y, 0); j < std::min(y + h, Height); ++j) {
        const int v = v0 + dv * (j - y), fv = v & 255;
        const int row0 = wrap(v >> 8, from.h) * from.w, row1 = wrap((v >> 8) + 1, from.h) * from.w;
        for (int i = std::max(x, 0); i < std::min(x + w, Width); ++i) {
            const int u = u0 + du * (i - x), fu = u & 255, c0 = wrap(u >> 8, from.w), c1 = wrap((u >> 8) + 1, from.w);
            const auto sample = [&](const std::vector<std::uint8_t>& p) {
                return ((p[row0 + c0] * (256 - fu) + p[row0 + c1] * fu) * (256 - fv) +
                        (p[row1 + c0] * (256 - fu) + p[row1 + c1] * fu) * fv) >> 16;
            };
            const unsigned light = sample(from.light), a = sample(from.alpha);
            const std::uint32_t colour = mix(tint.dark, tint.light, light + (light >> 7));
            put(canvas[j * Width + i], fade(colour, a * alpha / 255));
        }
    }
}

// The whole of a picture, mirrored or not, in a rectangle.
void stamp(const Picture& from, int x, int y, int w, int h, Tint tint, bool flipX = false, bool flipY = false,
           unsigned alpha = 255) {
    if (from) {
        const int du = from.w * 256 / w, dv = from.h * 256 / h;
        draw(from, x, y, w, h, flipX ? (from.w - 1) * 256 : 0, flipY ? (from.h - 1) * 256 : 0, flipX ? -du : du,
             flipY ? -dv : dv, tint, alpha);
    }
}

// A picture that only says how light the surface is, repeated over a rectangle.
void surface(const Picture& from, int x, int y, int w, int h, int step, Tint tint) {
    if (!from) {
        fill(x, y, w, h, mix(tint.dark, tint.light, 80));
        return;
    }
    for (int j = std::max(y, 0); j < std::min(y + h, Height); ++j) {
        const auto* row = &from.light[(j - y) * step / 256 % from.h * from.w];
        for (int i = std::max(x, 0); i < std::min(x + w, Width); ++i) {
            const unsigned light = row[(i - x) * step / 256 % from.w];
            put(canvas[j * Width + i], mix(tint.dark, tint.light, light + (light >> 7)));
        }
    }
}

// The game's prompts ("Confirm" on the file select): letters 11/12 as wide as the font has them, and 1/20 of the size
// between them. In 1/256 pixels.
constexpr int WidthTop = 11, WidthBottom = 12;

int advance(unsigned ch, int size) {
    if (!art.letters) {
        return PS3_FONT_W * 256;
    }
    const int width = art.letters.widths[(ch - art.letters.first) * 2 + 1];
    return width * size * 256 * WidthTop / (art.letters.cell * WidthBottom) + size * 256 / 20;
}

unsigned printable(char c) {
    const unsigned ch = static_cast<unsigned char>(c);
    return ch < ' ' || ch > '~' ? '?' : ch;
}

void letters(int left, int y, const char* s, int size, std::uint32_t colour) {
    for (int pen = left * 256; *s; ++s) {
        const int x = pen >> 8;
        const unsigned ch = printable(*s);
        if (!art.letters) {
            const auto* glyph = ps3_font[ch - PS3_FONT_FIRST];
            const int top = y + (size - PS3_FONT_H) / 2;
            for (int i = 0; i < PS3_FONT_W * PS3_FONT_H; ++i) {
                if (glyph[i / PS3_FONT_W] & 0x80 >> i % PS3_FONT_W) {
                    fill(x + i % PS3_FONT_W, top + i / PS3_FONT_W, 1, 1, colour);
                }
            }
        } else {
            const auto& f = art.letters;
            const unsigned code = ch - f.first, cell = code % f.sheet;
            const int step = f.cell * 256 / size, across = step * WidthBottom / WidthTop, before = f.widths[code * 2];
            const int u = (cell % f.across * f.cell + before) * 256 - (pen & 255) * across / 256, v = cell / f.across * f.cell * 256;
            const int w = std::min((advance(ch, size) >> 8) + 1, (f.cell - before) * 256 / across);
            draw(f.sheets[code / f.sheet], x, y, w, size, u, v, across, step, {colour, colour});
        }
        pen += advance(ch, size);
    }
}

void shadowed(int x, int y, const char* s, int size, std::uint32_t colour) {
    letters(x + 1, y + 1, s, size, 0xD0000000);
    letters(x, y, s, size, colour);
}

// One of the PlayStation glyphs (glyphs/buttons.bti), from its 32-pixel level.
void button(int index, int x, int y, int size) {
    constexpr int Side = 32, Record = 32 + 4 * (64 * 64 + 32 * 32 + 16 * 16);
    const auto* level = ps3_button_glyph_data + index * Record + 32 + 4 * 64 * 64;
    const auto pixel = [&](int u, int v) {
        const auto* tile = level + ((v / 4) * (Side / 4) + u / 4) * 64;
        const int i = (v % 4 * 4 + u % 4) * 2;
        return std::uint32_t(tile[i]) << 24 | tile[i + 1] << 16 | tile[i + 32] << 8 | tile[i + 33];
    };
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            // The mean of the pixels under this one.
            unsigned sum[4] = {}, n = 0;
            for (int v = j * Side / size; v < std::max((j + 1) * Side / size, j * Side / size + 1); ++v) {
                for (int u = i * Side / size; u < std::max((i + 1) * Side / size, i * Side / size + 1); ++u, ++n) {
                    const std::uint32_t p = pixel(u, v);
                    sum[0] += p >> 24;
                    for (int k = 1; k < 4; ++k) {
                        sum[k] += (p >> (24 - 8 * k) & 255) * (p >> 24);
                    }
                }
            }
            if (sum[0] != 0 && x + i < Width && y + j < Height) {
                put(canvas[(y + j) * Width + x + i], sum[0] / n << 24 | sum[1] / sum[0] << 16 | sum[2] / sum[0] << 8 | sum[3] / sum[0]);
            }
        }
    }
}

// ---- The window -------------------------------------------------------------------------------------------------

constexpr std::uint32_t Gold = 0xFF9A8B4E, DarkGold = 0xFF4A4122, Bright = 0xFFF6E27A, Cream = 0xFFE6DFC8, Faded = 0xFFC0B79C,
                        Chosen = 0xFFFFC23C, Alarm = 0xFFFF8A5A, Ink = 0xFF0B0A05;
constexpr int X0 = 170, W0 = 620, Y0 = 74, RowH = 31, Rows = 9;
constexpr int PanelX = X0 + 40, PanelW = W0 - 80, PanelY = Y0 + 28, PanelH = Rows * RowH + 12;
constexpr int FootY = PanelY + PanelH + 10, H0 = FootY + 66 - Y0;

// Light stone with a dark line on both sides, as the Options screen's rails.
void rail(int x, int y, int w, int h) {
    fill(x, y, w, h, Ink);
    if (art.trim) {
        draw(art.trim, x, y + 1, w, h - 2, 0, 0, 200, 14 * 256 / (h - 2), {0xFF2A2716, 0xFFD2C9A0});
        fill(x, y + 1, w, h - 2, 0xFF6F6748);
        for (int i = x; i < x + w; ++i) {
            for (int j = y + 1; j < y + h - 1; ++j) {
                const int light = art.trim.light[(j - y + 1) * 11 / h * art.trim.w + i % art.trim.w];
                put(canvas[j * Width + i], mix(0xFF2F2B19, 0xFFC4BA92, light));
            }
        }
    } else {
        fill(x, y + 1, w, h - 2, 0xFFB0A67C, 0xFF5C5434);
    }
}

void scrolls(int x, int y, int w, int h, int sw, int sh, Tint tint, unsigned alpha) {
    for (int k = 0; k < 4; ++k) {
        stamp(art.scroll, k & 1 ? x + w - sw : x, k & 2 ? y + h - sh : y, sw, sh, tint, k & 1, k & 2, alpha);
    }
}

void window() {
    // Its shadow, then the brown weave with darker edges.
    for (int i = 1; i <= 8; ++i) {
        frame(X0 - i, Y0 - i, W0 + 2 * i, H0 + 2 * i, fade(0x80000000, 255 - i * 28), fade(0x80000000, 255 - i * 28));
    }
    surface(art.cracks, X0, Y0, W0, H0, 200, {0xFF191608, 0xFF3B3519});
    for (int i = 0; i < 14; ++i) {
        frame(X0 + i, Y0 + i, W0 - 2 * i, H0 - 2 * i, fade(0xFF000000, 150 - i * 11), fade(0xFF000000, 150 - i * 11));
    }
    rail(X0 - 6, Y0 - 1, W0 + 12, 9);
    rail(X0 - 6, Y0 + H0 - 9, W0 + 12, 9);
    frame(X0 + 7, Y0 + 12, W0 - 14, H0 - 26, DarkGold, DarkGold);
    frame(X0 + 10, Y0 + 15, W0 - 20, H0 - 32, Gold, DarkGold);
    scrolls(X0 + 12, Y0 + 17, W0 - 24, H0 - 36, 26, 60, {0xFF2A2411, 0xFFB5A35C}, 200);

    // The dark field the lines stand on.
    fill(PanelX - 2, PanelY - 2, PanelW + 4, PanelH + 4, Ink);
    surface(art.relief, PanelX, PanelY, PanelW, PanelH, 200, {0xFF242008, 0xFF0E0C04});
    frame(PanelX - 1, PanelY - 1, PanelW + 2, PanelH + 2, DarkGold, Gold);
}

// The game's bracket: a bright line with thick corners and a glow.
void bracket(int x, int y, int w, int h) {
    for (int i = 1; i <= 4; ++i) {
        frame(x - i, y - i, w + 2 * i, h + 2 * i, fade(0x60E8C840, 255 - i * 55), fade(0x60E8C840, 255 - i * 55));
    }
    frame(x, y, w, h, Bright, Gold);
    for (int k = 0; k < 4; ++k) {
        const int cx = k & 1 ? x + w - 12 : x - 2, cy = k & 2 ? y + h - 9 : y - 2;
        fill(cx, k & 2 ? y + h : y - 2, 14, 2, Bright);
        fill(k & 1 ? x + w : x - 2, cy, 2, 11, Bright);
    }
}

void line(const ps3::menuArt::Line& line, int y, bool chosen) {
    constexpr int X = PanelX + 12, W = PanelW - 24, FieldW = 258, FieldX = X + W - FieldW - 26, FieldH = RowH - 11;
    const int h = RowH - 5;
    if (chosen) {
        fill(X, y, W, h, 0xFF5A4F2A, 0xFF2A2410);
        fill(X, y, W, h / 2, 0x20FFF0B0, 0x00FFF0B0);
    } else {
        fill(X, y, W, h, 0xB02E2915, 0xB0191608);
        frame(X, y, W, h, 0x80605530, 0x80302A14);
    }
    const std::uint32_t colour = line.warn ? Alarm : chosen ? Chosen : Faded;
    shadowed(X + 14, y + (h - 20) / 2, line.name, 20, colour);
    if (line.value[0]) {
        fill(FieldX, y + 3, FieldW, FieldH, chosen ? 0xFF2A2705 : 0xFF1C1A05, chosen ? 0xFF565010 : 0xFF38340B);
        frame(FieldX, y + 3, FieldW, FieldH, 0xFF0D0C04, chosen ? Gold : DarkGold);
        int size = 18;
        while (size > 10 && ps3::menuArt::textWidth(line.value, size) > FieldW - 12) {
            --size;
        }
        shadowed(FieldX + (FieldW - ps3::menuArt::textWidth(line.value, size)) / 2, y + (h - size) / 2, line.value, size,
                 chosen ? Cream : Faded);
        if (chosen) {
            for (const bool right : {false, true}) {
                const int ax = right ? FieldX + FieldW + 5 : FieldX - 21;
                if (art.arrow) {
                    stamp(art.arrow, ax, y + (h - 16) / 2, 16, 16, {0xFF000000, Cream}, right);
                } else {
                    letters(ax + 4, y + (h - 16) / 2, right ? ">" : "<", 16, Cream);
                }
            }
        }
    } else if (line.opens) {
        const int ax = X + W - 24;
        if (art.arrow) {
            stamp(art.arrow, ax, y + (h - 14) / 2, 14, 14, {0xFF000000, chosen ? Chosen : Faded}, true);
        } else {
            letters(ax, y + (h - 16) / 2, ">", 16, colour);
        }
    }
    if (chosen) {
        bracket(X - 2, y - 2, W + 4, h + 4);
    }
}
}

namespace ps3::menuArt {
bool load(std::span<const std::uint8_t> fonts, std::span<const std::uint8_t> options) {
    const auto fontArc = unpack(fonts), arc = unpack(options);
    art.letters = font(find(fontArc, "rodan_b_24_22.bfn"));
    art.cracks = picture(arc, "tt_yakushima.bti");
    art.relief = picture(arc, "tt_kazari_kani_00.bti");
    art.scroll = picture(arc, "tt_gold_uzu_long2.bti");
    art.trim = picture(arc, "tt_horiwaku_top_rr.bti");
    art.arrow = picture(arc, "tt_ia4_yaji.bti");
    art.ready = art.letters && art.cracks && art.relief && art.scroll && art.trim && art.arrow;
    return art.ready;
}

bool ready() { return art.ready; }

Box windowBox() { return {X0 - 8, Y0 - 8, W0 + 16, H0 + 16}; }
Box bodyBox() { return {X0, Y0, W0, H0}; }

int textWidth(const char* s, int size) {
    int w = 0;
    for (; *s; ++s) {
        w += advance(printable(*s), size);
    }
    return (w + 255) >> 8;
}

void text(std::uint32_t* to, int x, int y, const char* s, int size, std::uint32_t colour) {
    canvas = to;
    letters(x, y, s, size, colour);
}

void label(std::uint32_t* to, int x, int y, const char* s, std::uint32_t colour) {
    canvas = to;
    letters(x - 1, y, s, 20, 0x90000000);
    letters(x + 1, y + 1, s, 20, 0xFF000000);
    letters(x, y, s, 20, colour);
}

Box plate(std::uint32_t* to, const char* s) {
    canvas = to;
    constexpr int Size = 40;
    const int w = textWidth(s, Size) + 60, h = Size + 28, x = (Width - w) / 2, y = (Height - h) / 2;
    surface(art.cracks, x, y, w, h, 256, {0xE814160A, 0xE8343A16});
    frame(x, y, w, h, Gold, DarkGold);
    frame(x + 3, y + 3, w - 6, h - 6, DarkGold, Gold);
    shadowed(x + 30, y + 14, s, Size, Cream);
    return {x, y, w, h};
}

void page(std::uint32_t* to, const Page& page) {
    canvas = to;
    window();
    const int count = static_cast<int>(page.lines.size());
    const int first = std::clamp(page.selected - Rows / 2, 0, std::max(count - Rows, 0));
    for (int i = 0; i < std::min(count, Rows); ++i) {
        line(page.lines[first + i], PanelY + 9 + i * RowH, first + i == page.selected);
    }

    // What the line is for, and the buttons.
    fill(PanelX, FootY, PanelW, 24, 0xFF000000);
    frame(PanelX, FootY, PanelW, 24, DarkGold, Gold);
    int size = 18;
    while (size > 13 && textWidth(page.help, size) > PanelW - 20) {
        --size;
    }
    letters(PanelX + 12, FootY + (24 - size) / 2, page.help, size, Cream);
    struct {
        Button button;
        const char* text;
        bool on;
    } const prompts[] = {{Button::Dpad, "Change", page.changes}, {Button::Cross, "Confirm", page.acts}, {Button::Circle, page.nested ? "Back" : "Close", true}};
    int x = PanelX + PanelW;
    for (int i = 2; i >= 0; --i) {
        if (prompts[i].on) {
            constexpr int Glyphs[] = {0, 1, 10}; // Cross, Circle, D-pad
            x -= 22;
            button(Glyphs[static_cast<int>(prompts[i].button)], x, FootY + 28, 22);
            x -= textWidth(prompts[i].text, 18) + 6;
            shadowed(x, FootY + 30, prompts[i].text, 18, Cream);
            x -= 20;
        }
    }
}
}
