# DualShock 3 glyphs

Kenney's CC0 Input Prompts artwork, using the DualShock 3 glyphs prepared
by fzgx-ps3. See [LICENSE.txt](LICENSE.txt).

`buttons.bti` contains eleven aligned BTI records in the order of the
`Glyph` enum in `../button_glyphs.cpp`. Each has a 32-byte BTI header and
GX-tiled RGBA8 mip levels of 64, 32, and 16 pixels. The image data comes
from fzgx-ps3's `tools/glyphs.py`, run on the corresponding PNGs in
`ps3/pad/glyphs/`. The PS3 build embeds the packed file directly.

`ornament.bti` is the scrollwork behind the four face buttons on the main
screen: original artwork for this port, drawn by `ornament.py`.
