#pragma once

#include <dolphin/types.h>

struct ResTIMG;
class J2DPane;
class J2DPicture;

// Button prompts in PlayStation or GameCube style. Layouts load their stock art; each picture that differs between
// the styles keeps both looks, and a screen changes over when it is next drawn.
namespace ps3::buttonGlyphs {
struct Looks;

bool playStation();
void setPlayStation(bool on);

// A named texture was loaded: remembers which button, if any, it shows.
void loaded(const char* textureName, const ResTIMG* texture);

// Works out both looks for a screen that was just loaded.
void arrange(J2DPane* screen);
// The same for an icon in the text, drawn at the size of its letter.
void adopt(J2DPicture* icon, const char* textureName);

// Bring a screen, or one icon, to the chosen style.
void refresh(J2DPane* screen);
void refresh(J2DPicture* icon);

void release(Looks* looks);

// The PlayStation prompts stand in a diamond on the main screen. A pane there keeps the game's own position, and its
// matrix is made for the diamond's.
struct Placement {
    u64 tag;
    float x, y, scale; // from the stock position
    const float* raised;
    const float* width = nullptr; // set: only narrows the pane, in both styles (keepShape)
};
// Keeps a box at its 4:3 shape inside a layout that is widened to the screen, whatever scale its animation gives it: `width` is
// the (one) factor that undoes the widening.
void keepShape(J2DPane* pane, const float* width);
void place(const Placement& placement, float* x, float* y, float* scaleX, float* scaleY);

// The game raises the A and B prompts over a conversation: 0 in the diamond, 1 at the stock place there.
enum class Raised { A, B };
void setRaised(Raised button, float amount);
}
