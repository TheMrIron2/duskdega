#pragma once

#include <cstdint>

namespace ps3::thp {
enum class Step { Read, VideoPpu, VideoSpu, Audio, Draw, Count };

void sample(Step step, std::uint64_t elapsed);
void begin();
void picture(int frame);
void starved();
bool spuEnabled();
void setSpuEnabled(bool enabled);
int decode(const void* input, unsigned size, void* y, void* u, void* v, void* work, unsigned width, unsigned height);
}
