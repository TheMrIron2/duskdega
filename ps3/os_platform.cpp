#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>

#include <dolphin/os.h>
#include <sys/memory.h>

uintptr_t OSBaseAddress = 0;
void* MEM1Start = nullptr;
void* MEM1End = nullptr;
u32 __OSFpscrEnableBits = 0;

namespace {
// What m_Do_machine.cpp's heaps add up to (system 18, archives 17.8, play 18, 2D 1), and 3 to spare. What is not taken
// here is for the C heap and the RSX's buffers.
constexpr u32 MaxArenaBytes = 58 * 1024 * 1024;
constexpr u32 MinArenaBytes = 56 * 1024 * 1024;
constexpr u32 AramBytes = 16 * 1024 * 1024;
// RSX host buffers, texture staging, culling and the GP FIFO use about 25 MiB.
// Leave room for Twin streams and histories (about 10 MiB at 60 fps), plus
// allocator alignment, disc buffers and diagnostics.
constexpr u32 RuntimeReserveBytes = 48 * 1024 * 1024;
constexpr u32 ArenaStep = 1024 * 1024;
u32 MainArenaBytes = 0;
u32 AvailableAtBoot = 0;
}

void AuroraOSInitMemory() {
    sys_memory_info_t info{};
    u32 size = MaxArenaBytes;
    if (sys_memory_get_user_memory_size(&info) == 0) {
        const u32 reserved = AramBytes + RuntimeReserveBytes;
        const u32 available = info.available_user_memory;
        const u32 budget = available > reserved ? (available - reserved) & ~(ArenaStep - 1) : 0;
        size = budget < size ? budget : size;
    }
    sys_addr_t address = 0;
    s32 result = -1;
    for (; size >= MinArenaBytes; size -= ArenaStep) {
        // Keep ARAM past MEM1 so it cannot be consumed by JSystem or mapped as part of the GX arena.
        result = sys_memory_allocate(size + AramBytes, SYS_MEMORY_PAGE_SIZE_1M, &address);
        if (result == 0) {
            break;
        }
    }
    if (result != 0) {
        OSPanic(__FILE__, __LINE__, "PS3 MEM1 and ARAM reservation failed (%#x, %u bytes available)", result,
                info.available_user_memory);
    }
    MainArenaBytes = size;
    AvailableAtBoot = info.available_user_memory;
    std::printf("Dusklight PS3: %u MB arena (%u MB user memory was available)\n", size >> 20,
                info.available_user_memory >> 20);
    OSBaseAddress = address;
    MEM1Start = reinterpret_cast<void*>(OSBaseAddress);
    MEM1End = static_cast<u8*>(MEM1Start) + MainArenaBytes;
    std::memset(MEM1Start, 0, sizeof(OSBootInfo));
}

extern "C" u32 ps3_aram_size(void) { return AramBytes; }
extern "C" void* ps3_aram_memory(void) { return MEM1End; }

// The arena is taken before the log file is open: said again once it is (ps3/bootstrap.cpp).
extern "C" void ps3_report_memory(void) {
    sys_memory_info_t info{};
    sys_memory_get_user_memory_size(&info);
    std::printf("Dusklight PS3: memory: %u MB arena, %u MB ARAM; %u KB free before reservation, %u KB free now "
                "(%u KB in all)\n", MainArenaBytes >> 20, AramBytes >> 20, AvailableAtBoot >> 10,
                info.available_user_memory >> 10, info.total_user_memory >> 10);
}

extern "C" void ps3_report_runtime_memory(const char* phase) {
    sys_memory_info_t info{};
    const s32 result = sys_memory_get_user_memory_size(&info);
    const auto heap = mallinfo();
    if (result == 0) {
        std::printf("Dusklight PS3: memory %s: %u KiB system free, %zu KiB free in the %zu KiB runtime heap\n",
                    phase, info.available_user_memory >> 10, heap.fordblks >> 10, heap.arena >> 10);
    } else {
        std::printf("Dusklight PS3: memory %s: user memory query failed (%#x)\n", phase, result);
    }
}

extern "C" void ps3_report_memory_free(unsigned n) {
    // Every 20 s: a leak or a heap that keeps growing shows as this number falling.
    if (n % 10 == 0) {
        sys_memory_info_t info{};
        const s32 result = sys_memory_get_user_memory_size(&info);
        const auto heap = mallinfo();
        if (result == 0) {
            std::printf("perf %u: memory: %u KB of user memory free\n", n, info.available_user_memory >> 10);
        }
        std::printf("perf %u: runtime heap: %zu KiB free of %zu KiB\n", n,
                    static_cast<size_t>(heap.fordblks) >> 10, static_cast<size_t>(heap.arena) >> 10);
    }
}

void AuroraFillBootInfo() {
    static_cast<OSBootInfo*>(MEM1Start)->memorySize = MainArenaBytes;
}

u32 OSGetPhysicalMemSize() {
    return MEM1Start ? static_cast<OSBootInfo*>(MEM1Start)->memorySize : 0;
}

void OSReport(const char* format, ...) {
    std::va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
}

void OSPanic(const char* file, int line, const char* format, ...) {
    std::fprintf(stderr, "%s:%d: ", file, line);
    std::va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::abort();
}
