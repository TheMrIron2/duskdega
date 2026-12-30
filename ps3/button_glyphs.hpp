#pragma once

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
}
