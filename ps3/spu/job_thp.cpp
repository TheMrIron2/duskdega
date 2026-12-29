#include "../spujob.h"
#include "job_spu.h"

#include <dolphin/thp.h>
#include <cstdint>
#include <spu_intrinsics.h>
#include <spu_mfcio.h>

namespace {
alignas(128) std::uint8_t input[THP_SPU_INPUT_MAX];
alignas(128) std::uint8_t y[THP_SPU_WIDTH_MAX * 16];
alignas(128) std::uint8_t u[THP_SPU_WIDTH_MAX * 4];
alignas(128) std::uint8_t v[THP_SPU_WIDTH_MAX * 4];

void report(const ThpJob& job, int status, unsigned phase, unsigned ticks = 0) {
    const ThpResult result{status, phase, ticks, 0};
    job_put(&result, job.result_ea, sizeof(result));
}

void writeRow(void* context, u32 row, u32 lines) {
    const auto& job = *static_cast<const ThpJob*>(context);
    const auto width = job.width;
    job_put(y, job.y_ea + row * width, lines * width);
    job_put(u, job.u_ea + row * width / 4, lines * width / 4);
    job_put(v, job.v_ea + row * width / 4, lines * width / 4);
    if (row == 0) {
        report(job, -1, THP_JOB_FIRST_ROW);
    }
}
}

int job_thp(uint32_t job_ea) {
    const auto started = spu_read_decrementer();
    ThpJob job;
    job_get(&job, job_ea, sizeof(job));
    report(job, -1, THP_JOB_DESCRIPTOR);
    const auto lead = job.input_ea & 15u;
    const auto dmaSize = (lead + job.input_size + 15u) & ~15u;
    int status = -1;
    if (job.input_size != 0 && dmaSize <= sizeof(input) && job.width != 0 &&
        job.width <= THP_SPU_WIDTH_MAX && job.width % 16 == 0 && job.height != 0 &&
        job.height <= THP_SPU_HEIGHT_MAX && job.height % 8 == 0) {
        job_get(input, job.input_ea - lead, dmaSize);
        report(job, -1, THP_JOB_INPUT);
        status = THPVideoDecodeRows(input + lead, job.input_size, y, u, v, job.width, job.height, writeRow, &job);
    }
    report(job, status, THP_JOB_DONE, started - spu_read_decrementer());
    return status == 0;
}
