#include "present_trace.hpp"

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <memory>
#include <new>
#include <string>
#include <unistd.h>
#include <utility>

#include "app_files.hpp"
#include "reference_gx.h"

extern "C" {
extern volatile int ps3_opt_twin, ps3_twin_ready, ps3_twin_wanted, ps3_present_kind;
int ps3_scene_hold(void);
}

namespace {

constexpr unsigned MaxFlips = 36000;
constexpr unsigned QueueHeadroom = 32;

enum class State : unsigned { Stopped, Armed, Writing };
static_assert(std::atomic<State>::is_always_lock_free);

template <typename Row>
struct Samples {
    std::unique_ptr<Row[]> rows;
    std::atomic<State> state{State::Stopped};
    unsigned size = 0;
    unsigned limit = 0;

    void start(unsigned count) {
        size = 0;
        limit = count;
        state.store(State::Armed, std::memory_order_release);
    }

    bool beginRow() {
        State expected = State::Armed;
        return state.load(std::memory_order_relaxed) == State::Armed &&
               state.compare_exchange_strong(expected, State::Writing, std::memory_order_acquire);
    }

    void append(const Row& row) {
        rows[size++] = row;
        state.store(size == limit ? State::Stopped : State::Armed, std::memory_order_release);
    }

    void resume() { state.store(State::Armed, std::memory_order_release); }

    bool stopped() const { return state.load(std::memory_order_acquire) == State::Stopped; }

    bool stop() {
        State expected = State::Armed;
        if (state.compare_exchange_strong(expected, State::Stopped, std::memory_order_acq_rel)) {
            return true;
        }
        return expected == State::Stopped;
    }
};

struct Queued {
    uint64_t ticks;
    uint32_t flip, gxFrame;
    int kind, direct, vsync, sceneHold, twinEnabled, twinReady, twinWanted, twinReason;
};

struct Shown {
    uint64_t ticks;
    uint32_t flip;
};

Samples<Queued> queued;
Samples<Shown> shown;
bool capturing = false;
bool stopRequested = false;
uint64_t started;

unsigned long long elapsedUs(uint64_t ticks) {
    return (ticks - started) * 10 / 798; // PPU timebase at 79.8 MHz.
}

bool save() {
    const std::string base = ps3::app::gameDirectory() + "/presenttrace-" + std::to_string(started);
    std::string path = base + ".csv";
    int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    for (unsigned suffix = 1; file < 0 && errno == EEXIST && suffix < 1000; ++suffix) {
        path = base + "-" + std::to_string(suffix) + ".csv";
        file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    }
    if (file < 0) {
        std::printf("lab: could not create %s (errno %d)\n", path.c_str(), errno);
        return false;
    }
    auto* out = ::fdopen(file, "wb");
    if (out == nullptr) {
        ::close(file);
        ::unlink(path.c_str());
        std::printf("lab: could not open %s\n", path.c_str());
        return false;
    }
    std::fputs("flip,shown_us,queued_us,gx_frame,kind,direct,vsync,scene_hold,twin_enabled,twin_ready,twin_wanted,twin_reason\n",
               out);
    unsigned q = 0, s = 0;
    while (q != queued.size || s != shown.size) {
        const auto* submission = q != queued.size ? &queued.rows[q] : nullptr;
        const auto* completion = s != shown.size ? &shown.rows[s] : nullptr;
        const bool hasQueue = submission && (!completion || submission->flip <= completion->flip);
        const bool hasFlip = completion && (!submission || completion->flip <= submission->flip);
        std::fprintf(out, "%u,", hasFlip ? completion->flip : submission->flip);
        if (hasFlip) {
            std::fprintf(out, "%llu", elapsedUs(completion->ticks));
            ++s;
        }
        if (hasQueue) {
            std::fprintf(out, ",%llu,%u,%d,%d,%d,%d,%d,%d,%d,%d\n", elapsedUs(submission->ticks),
                         submission->gxFrame, submission->kind, submission->direct, submission->vsync,
                         submission->sceneHold, submission->twinEnabled, submission->twinReady,
                         submission->twinWanted, submission->twinReason);
            ++q;
        } else {
            std::fputs(",,,,,,,,,,\n", out);
        }
    }
    const bool writeFailed = std::ferror(out) != 0;
    if (std::fclose(out) != 0 || writeFailed) {
        std::printf("lab: present trace write failed (%s)\n", path.c_str());
        return false;
    }
    std::printf("lab: present trace saved %s (%u flips, %u submissions)\n", path.c_str(), shown.size, queued.size);
    return true;
}

} // namespace

extern "C" void ps3_present_trace_queued(uint32_t flip, uint32_t gxFrame, int direct, int vsync, int twinReason) {
    if (queued.beginRow()) {
        queued.append({ps3_perf_now(), flip, gxFrame, ps3_present_kind, direct, vsync, ps3_scene_hold(),
                       ps3_opt_twin != 0, ps3_twin_ready != 0, ps3_twin_wanted != 0, twinReason});
    }
}

extern "C" void ps3_present_trace_shown(uint32_t flip, uint64_t ticks) {
    if (shown.beginRow()) {
        // The handler may have read the clock just before the main thread armed the trace.
        if (ticks < started) {
            shown.resume();
            return;
        }
        shown.append({ticks, flip});
    }
}

namespace ps3::presentTrace {

void command(int count) {
    if (count < 0 || static_cast<unsigned>(count) > MaxFlips) {
        std::printf("lab: presenttrace expects 0 through %u flips\n", MaxFlips);
    } else if (count == 0) {
        stopRequested = capturing;
    } else if (capturing) {
        std::puts("lab: present trace already running");
    } else {
        auto submissions = std::unique_ptr<Queued[]>(new (std::nothrow) Queued[count + QueueHeadroom]);
        auto completions = std::unique_ptr<Shown[]>(new (std::nothrow) Shown[count]);
        if (!submissions || !completions) {
            std::puts("lab: could not allocate present trace");
            return;
        }
        queued.rows = std::move(submissions);
        shown.rows = std::move(completions);
        started = ps3_perf_now();
        stopRequested = false;
        capturing = true;
        queued.start(count + QueueHeadroom);
        shown.start(count);
        std::printf("lab: present trace started (%d flips)\n", count);
    }
}

bool active() { return capturing; }

Completion poll() {
    if (!capturing) {
        return Completion::None;
    }
    if (stopRequested) {
        shown.stop();
    }
    if (shown.stopped() && queued.stop()) {
        capturing = false;
        const bool saved = save();
        queued.rows.reset();
        shown.rows.reset();
        return saved ? Completion::Saved : Completion::Failed;
    }
    return Completion::None;
}

} // namespace ps3::presentTrace
