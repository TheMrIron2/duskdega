#pragma once

struct ResTIMG;
class J2DPane;

namespace ps3::buttonGlyphs {
// The PS3 texture for a stock button texture, or the original. A coloured button base becomes clear.
ResTIMG* replace(const char* textureName, ResTIMG* original);
bool isGlyph(const ResTIMG* texture);

// Lay out the replaced buttons of a loaded screen: square, as large as the stock button and in their own colours.
void arrange(J2DPane* screen);
}
