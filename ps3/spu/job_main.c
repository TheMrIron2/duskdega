// What every SPU program of ps3/spujob.h starts from (spu-gcc only). The audio mixer (AUDIO_SPU) has an SPU of its
// own: a loop that runs its queue in order. All the others are jobs of libspumars' job queue, one program for each
// kind (JOB_MTX, JOB_CULL...): loaded on whichever SPU is free, run once, and their memory cleared before each run.
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <sys/spu_thread.h>

#include "../spujob.h"
#include "job_spu.h"
#ifndef AUDIO_SPU
#include <mars/job.h>
#endif

// memcpy, memmove and memset: spu/fastmem.c, linked into every SPU image.

#define TAG 8 // 1, 2 and 29 to 31 are the job queue's
#define MAX_DMA 16384
// The decrementer counts at the 79.8 MHz timebase.
#define TICKS_PER_US 80

static int trace_dma;
#ifdef AUDIO_SPU
static struct {
    uint32_t tail, errors, busy_us, pad0;
    SpuDmaStats dma;
    uint32_t pad[24];
} sh_out __attribute__((aligned(128)));
#else
static SpuDone sh_out __attribute__((aligned(128)));
uint8_t* job_scratch;
#endif

void job_dma_get(void* ls, uint32_t ea, uint32_t size, uint32_t tag)
{
    mfc_get(ls, ea, size, tag, 0, 0);
    job_dma_record_get(1, size);
}

void job_dma_record_get(uint32_t commands, uint32_t bytes)
{
    if (trace_dma) {
        sh_out.dma.commands += commands;
        sh_out.dma.get_bytes += bytes;
    }
}

void job_dma_wait(uint32_t tag)
{
    mfc_write_tag_mask(1 << tag);
    if (trace_dma) {
        uint32_t start = spu_read_decrementer();

        mfc_read_tag_status_all();
        sh_out.dma.wait_ticks += start - spu_read_decrementer();
    } else {
        mfc_read_tag_status_all();
    }
}

static void dma(void* ls, uint32_t ea, uint32_t size, int put)
{
    uint8_t* p = ls;

    while (size != 0) {
        uint32_t n = size < MAX_DMA ? size : MAX_DMA;

        if (put) {
            mfc_put(p, ea, n, TAG, 0, 0);
            if (trace_dma) {
                sh_out.dma.commands++;
                sh_out.dma.put_bytes += n;
            }
        } else {
            job_dma_get(p, ea, n, TAG);
        }
        p += n;
        ea += n;
        size -= n;
    }
    job_dma_wait(TAG);
}

void job_get(void* ls, uint32_t ea, uint32_t size)
{
    dma(ls, ea, size, 0);
}

void job_put(const void* ls, uint32_t ea, uint32_t size)
{
    dma((void*) ls, ea, size, 1);
}

void job_put_words(const void* ls, uint32_t ea, uint32_t count)
{
    uint32_t i;

    for (i = 0; i < count; i++) {
        mfc_put((void*) ((const uint8_t*) ls + 4 * i), ea + 4 * i, 4, TAG, 0, 0);
    }
    if (trace_dma) {
        sh_out.dma.commands += count;
        sh_out.dma.put_bytes += count * 4;
    }
    job_dma_wait(TAG);
}

#ifdef AUDIO_SPU
static void wait_us(uint32_t us)
{
    uint32_t start = spu_read_decrementer();

    while (start - spu_read_decrementer() < us * TICKS_PER_US) {
    }
}

static SpuJobShared sh_in __attribute__((aligned(128)));
static SpuJob job __attribute__((aligned(128)));

_Static_assert(sizeof(sh_out) == 128 && sizeof(SpuJobShared) == 256, "job DMA lines");

int main(uint64_t arg)
{
    uint32_t shared_ea = (uint32_t) arg, tail = 0, remainder_ticks = 0;

    spu_write_decrementer(0xFFFFFFFF);
    for (;;) {
        uint32_t t0;

        job_get(&sh_in, shared_ea, 128);
        if (sh_in.head == tail) {
            wait_us(5);
            continue;
        }
        job_get(&job, sh_in.ring_ea + (tail % SPUJOB_RING) * sizeof(SpuJob), sizeof(SpuJob));
        trace_dma = (sh_in.options & SPU_JOB_TRACE_DMA) != 0;
        t0 = spu_read_decrementer();
        if (job.type != SPUJOB_NOP && (job.type != SPUJOB_AUDIO || !job_audio(job.a[0]))) {
            sh_out.errors++;
        }
        uint32_t ticks = t0 - spu_read_decrementer() + remainder_ticks;
        sh_out.busy_us += ticks / TICKS_PER_US;
        remainder_ticks = ticks % TICKS_PER_US;
        tail++;
        sh_out.tail = tail;
        // After the job's own transfers: each is complete before the next one starts.
        trace_dma = 0;
        job_put(&sh_out, shared_ea + 128, 128);
    }
    spu_thread_exit(0);
    return 0;
}

#else

_Static_assert(sizeof(SpuDone) == 64 && __builtin_offsetof(SpuDone, seq) == 60, "job records");

static int run(const SpuJobCall* c)
{
#if defined(JOB_MTX)
    return job_mtx(c->a[0]);
#elif defined(JOB_PTCL)
    return job_ptcl(c->a[0], (c->options & SPU_JOB_PREFETCH_PARTICLES) != 0);
#elif defined(JOB_GRASS)
    return job_grass(c->a[0]);
#elif defined(JOB_CULL)
    const int ok = job_cull(c->a[0]);

    sh_out.cull_in = cull_in;
    sh_out.cull_kept = cull_kept;
    return ok;
#elif defined(JOB_TWIN)
    // What one job leaves for the next: they run one at a time, in order.
    static uint32_t state[4] __attribute__((aligned(16)));
    int ok;

    job_get(state, c->a[2], sizeof(state));
    twin_bad_recs = state[0];
    ok = job_twin(c->a[0], c->a[1]);
    state[0] = twin_bad_recs;
    job_put(state, c->a[2], sizeof(state));
    return ok;
#elif defined(JOB_THP)
    return job_thp(c->a[0]);
#endif
}

void marsJobMain(const marsJobEnv* env, const marsJob* job)
{
    const SpuJobCall* c = MARS_JOB_USER_DATA(job);
    const uint32_t t0 = spu_read_decrementer();

    job_scratch = env->scratch;
    trace_dma = (c->options & SPU_JOB_TRACE_DMA) != 0;
    sh_out.errors = !run(c);
    sh_out.ticks = t0 - spu_read_decrementer();
    sh_out.seq = c->seq;
    // The job's own transfers are complete. The number goes out last: the PPU takes the rest when it sees it.
    mfc_put(&sh_out, c->done_ea, 48, env->dma_tag, 0, 0);
    mfc_putf((uint8_t*) &sh_out + 48, c->done_ea + 48, 16, env->dma_tag, 0, 0);
}
#endif
