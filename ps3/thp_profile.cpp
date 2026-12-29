#include "thp_profile.hpp"
#include "reference_gx.h"
#include "spujob.h"
#include <dolphin/thp.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sys/systime.h>

namespace {
struct Timing {
    std::uint32_t calls{};
    std::uint64_t ticks{}, peak{};
};

std::array<Timing, static_cast<unsigned>(ps3::thp::Step::Count)> timings;
std::mutex timingsMutex;
std::atomic<ps3::thp::Mode> selectedMode{ps3::thp::Mode::PPU};
ps3::thp::Mode movieMode;
// Persist after a timeout so a late DMA cannot write into freed movie buffers or a recycled thread stack.
constexpr unsigned MaxLuma = THP_SPU_WIDTH_MAX * THP_SPU_HEIGHT_MAX;
struct DecodeSlot {
    alignas(128) unsigned char input[THP_SPU_INPUT_MAX];
    alignas(128) unsigned char y[MaxLuma], u[MaxLuma / 4], v[MaxLuma / 4];
    alignas(128) ThpJob job;
    alignas(128) ThpResult result;
    std::uint64_t deadline;
    std::uint32_t sequence;
    bool failed;
};
std::array<DecodeSlot, 2> slots;
constexpr int workers[] = {SPUQ_MTX, SPUQ_MAIN};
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
    movieMode = mode();
    std::printf("THP: movie decoder requested %d SPE workers\n", static_cast<int>(movieMode));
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

Mode mode() {
    return selectedMode.load(std::memory_order_relaxed);
}

void setMode(Mode mode) {
    selectedMode.store(mode, std::memory_order_relaxed);
}

bool parallel() {
    return movieMode == Mode::Dual;
}

int start(const void* input, unsigned size, unsigned width, unsigned height) {
    if (size == 0 || size > THP_SPU_INPUT_MAX || width > THP_SPU_WIDTH_MAX || height > THP_SPU_HEIGHT_MAX) {
        return -1;
    }
    const auto address = [](const void* p) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p)); };
    for (int i = 0; i < static_cast<int>(movieMode); ++i) {
        auto& slot = slots[i];
        if (slot.sequence || slot.failed) {
            continue;
        }
        std::memcpy(slot.input, input, size);
        slot.result = {-1, THP_JOB_QUEUED, 0, 0};
        slot.job = {address(slot.input), size, address(slot.y), address(slot.u), address(slot.v), width, height,
                    address(&slot.result)};
        slot.deadline = sysGetSystemTime() + 150000;
        slot.sequence = ps3_spujob_start_thp(workers[i], &slot.job);
        if (slot.sequence) {
            return i;
        }
    }
    return -1;
}

bool ready(int ticket) {
    return ticket < 0 || ps3_spujob_done(workers[ticket], slots[ticket].sequence) ||
           sysGetSystemTime() >= slots[ticket].deadline;
}

static bool finish(int ticket) {
    auto& slot = slots[ticket];
    const int run = ps3_spujob_finish_thp(workers[ticket], slot.sequence, slot.deadline);
    slot.sequence = 0;
    if (run < 0) {
        slot.failed = true;
        const unsigned phase = __atomic_load_n(&slot.result.phase, __ATOMIC_RELAXED);
        std::printf("THP: SPE timeout on worker %d (phase %u, %u input bytes)\n", workers[ticket], phase,
                    slot.job.input_size);
        return false;
    }
    sample(ticket == 0 ? Step::VideoSpu : Step::VideoSpuSecond, slot.result.ticks);
    if (slot.result.status != 0) {
        slot.failed = true;
        std::printf("THP: SPE worker %d returned %d for %u input bytes\n", workers[ticket], slot.result.status,
                    slot.job.input_size);
        return false;
    }
    return true;
}

void discard(int ticket) {
    if (ticket >= 0) {
        finish(ticket);
    }
}

int decode(const void* input, unsigned size, void* y, void* u, void* v, void* work,
           unsigned width, unsigned height, int ticket) {
    if (ticket < 0) {
        ticket = start(input, size, width, height);
    }
    if (ticket >= 0 && finish(ticket)) {
        const auto& slot = slots[ticket];
        const auto luma = width * height;
        std::memcpy(y, slot.y, luma);
        std::memcpy(u, slot.u, luma / 4);
        std::memcpy(v, slot.v, luma / 4);
        return 0;
    }
    const auto started = ps3_perf_now();
    const auto status = THPVideoDecode(input, y, u, v, work);
    sample(Step::VideoPpu, ps3_perf_now() - started);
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
    const auto& [read, ppu, first, second, audio, draw] = snapshot;
    const Timing spu{first.calls + second.calls, first.ticks + second.ticks, std::max(first.peak, second.peak)};
    if (read.calls || ppu.calls || spu.calls || audio.calls || draw.calls || pictures || empty) {
        const auto mean = [ticksPerMs](const Timing& t) { return t.calls ? double(t.ticks) / ticksPerMs / t.calls : 0.0; };
        const auto peak = [ticksPerMs](const Timing& t) { return double(t.peak) / ticksPerMs; };
        std::printf("perf %u: THP: %.1f new pictures/s, %u skipped, %u empty video requests; "
                    "count and mean/max ms: disc %u %.2f/%.2f, video PPU %u %.2f/%.2f SPE %u %.2f/%.2f, audio %u %.2f/%.2f, "
                    "GX draw %u %.2f/%.2f\n", window, pictures * 1000.0 * ticksPerMs / span, skipped, empty,
                    read.calls, mean(read), peak(read), ppu.calls, mean(ppu), peak(ppu), spu.calls, mean(spu), peak(spu),
                    audio.calls, mean(audio), peak(audio), draw.calls, mean(draw), peak(draw));
        if (ps3::thp::parallel()) {
            std::printf("perf %u: THP workers (jobs, mean/max ms): matrix %u %.2f/%.2f, general %u %.2f/%.2f\n",
                        window, first.calls, mean(first), peak(first), second.calls, mean(second), peak(second));
        }
    }
    pictures = skipped = empty = 0;
}
