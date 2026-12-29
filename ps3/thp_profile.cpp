#include "thp_profile.hpp"
#include "reference_gx.h"
#include "spujob.h"
#include <dolphin/thp.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <mutex>

namespace {
struct Timing {
    std::uint32_t calls{};
    std::uint64_t ticks{}, peak{};
};

std::array<Timing, static_cast<unsigned>(ps3::thp::Step::Count)> timings;
std::mutex timingsMutex;
std::atomic<bool> useSpu{false};
unsigned pictures, skipped, empty;
int lastPicture = -1;
}

namespace ps3::thp {
void sample(Step step, std::uint64_t elapsed) {
    const std::lock_guard lock(timingsMutex);
    auto& timing = timings[static_cast<unsigned>(step)];
    ++timing.calls;
    timing.ticks += elapsed;
    timing.peak = std::max(timing.peak, elapsed);
}

void begin() {
    lastPicture = -1;
}

void picture(int frame) {
    if (frame == lastPicture) {
        return;
    }
    if (lastPicture >= 0 && frame > lastPicture + 1) {
        skipped += frame - lastPicture - 1;
    }
    lastPicture = frame;
    ++pictures;
}

void starved() {
    ++empty;
}

bool spuEnabled() {
    return useSpu.load(std::memory_order_relaxed);
}

void setSpuEnabled(bool enabled) {
    useSpu.store(enabled, std::memory_order_relaxed);
}

int decode(const void* input, unsigned size, void* y, void* u, void* v, void* work, unsigned width, unsigned height) {
    const auto address = [](const void* p) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p)); };
    const auto inputAddress = address(input);
    auto start = ps3_perf_now();
    if (spuEnabled() && size != 0 && size <= THP_SPU_INPUT_MAX - (inputAddress & 15u) && width <= THP_SPU_WIDTH_MAX) {
        ThpResult result{-1, {}};
        const ThpJob thpJob{inputAddress, size, address(y), address(u), address(v), width, height, address(&result)};
        const SpuJob job{SPUJOB_THP, {address(&thpJob)}};
        if (const auto seq = ps3_spujob_submit(SPUQ_MTX, &job)) {
            ps3_spujob_sleep(SPUQ_MTX, seq);
            sample(Step::VideoSpu, ps3_perf_now() - start);
            if (__atomic_load_n(&result.status, __ATOMIC_RELAXED) == 0) {
                return 0;
            }
            start = ps3_perf_now();
        }
    }
    const auto status = THPVideoDecode(input, y, u, v, work);
    sample(Step::VideoPpu, ps3_perf_now() - start);
    return status;
}
}

extern "C" void ps3_thp_profile_report(unsigned window, std::uint64_t span, std::uint64_t ticksPerMs) {
    decltype(timings) snapshot;
    {
        const std::lock_guard lock(timingsMutex);
        snapshot = timings;
        timings = {};
    }
    const auto& [read, ppu, spu, audio, draw] = snapshot;
    if (read.calls || ppu.calls || spu.calls || audio.calls || draw.calls || pictures || empty) {
        const auto mean = [ticksPerMs](const Timing& t) { return t.calls ? double(t.ticks) / ticksPerMs / t.calls : 0.0; };
        const auto peak = [ticksPerMs](const Timing& t) { return double(t.peak) / ticksPerMs; };
        std::printf("perf %u: THP: %.1f new pictures/s, %u skipped, %u empty video requests; "
                    "count and mean/max ms: disc %u %.2f/%.2f, video PPU %u %.2f/%.2f SPE %u %.2f/%.2f, audio %u %.2f/%.2f, "
                    "GX draw %u %.2f/%.2f\n", window, pictures * 1000.0 * ticksPerMs / span, skipped, empty,
                    read.calls, mean(read), peak(read), ppu.calls, mean(ppu), peak(ppu), spu.calls, mean(spu), peak(spu),
                    audio.calls, mean(audio), peak(audio), draw.calls, mean(draw), peak(draw));
    }
    pictures = skipped = empty = 0;
}
