#pragma once

#include <cstdint>

namespace ps3::thp {
enum class Step { Read, VideoPpu, VideoSpu, VideoSpuSecond, Audio, Draw, Count };
enum class Mode { PPU, Single, Dual, Count };

void sample(Step step, std::uint64_t elapsed);
void begin();
void picture(int frame);
void starved();
Mode mode();
void setMode(Mode mode);
bool parallel();
// The movie video thread owns both slots. A negative ticket means no SPE accepted the frame.
int start(const void* input, unsigned size, unsigned width, unsigned height);
bool ready(int ticket);
void discard(int ticket);
int decode(const void* input, unsigned size, void* y, void* u, void* v, void* work,
           unsigned width, unsigned height, int ticket = -1);
}
