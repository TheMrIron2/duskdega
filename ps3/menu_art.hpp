#pragma once

#include <cstdint>
#include <span>

// The SELECT menu's look: the game's own Options screen, painted on the overlay's canvas. The program holds none of the
// game's pictures: they come from the disc's archives.
namespace ps3::menuArt {
constexpr int Width = 960, Height = 540;

struct Line {
    const char* name;
    const char* value;  // empty: none
    bool opens;         // another page
    bool warn;
};

struct Box {
    int x, y, w, h;
};
// The menu's window, and the part of it that nothing shows through.
Box windowBox(), bodyBox();

enum class Button { Cross, Circle, Dpad };

struct Page {
    std::span<const Line> lines;
    int selected;
    const char* help;   // what the selected line is for
    bool nested;        // Circle goes back instead of closing the menu
    bool changes, acts; // what Left/Right and Cross do here
};

// The archives as they are on the disc (Yaz0-packed): the message font's and the Options screen's.
bool load(std::span<const std::uint8_t> fonts, std::span<const std::uint8_t> options);
bool ready();

void page(std::uint32_t* canvas, const Page& page);

int textWidth(const char* text, int size);
void text(std::uint32_t* canvas, int x, int y, const char* text, int size, std::uint32_t colour);
// A message or a counter over the game, readable without a panel.
void label(std::uint32_t* canvas, int x, int y, const char* text, std::uint32_t colour);
// The same in the middle of the screen, on a plate. Returns where.
Box plate(std::uint32_t* canvas, const char* text);
}
