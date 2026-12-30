// The job SPU: runs the jobs of ps3/spujob.h in order (spu-gcc only).
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <sys/spu_thread.h>

#include "../spujob.h"
#include "job_spu.h"

// memcpy, memmove and memset: spu/fastmem.c, linked into every SPU image.

#define TAG 1
#define MAX_DMA 16384
// The decrementer counts at the 79.8 MHz timebase.
#define TICKS_PER_US 80

static int trace_dma;
static struct {
    uint32_t tail, errors, busy_us, cull_in, cull_kept;
    SpuDmaStats dma;
    uint32_t pad[23];
} sh_out __attribute__((aligned(128)));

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
        switch (job.type) {
        case SPUJOB_NOP:
            break;
#ifdef TWIN_SPU
        case SPUJOB_TWIN:
            if (!job_twin(job.a[0], job.a[1])) {
                sh_out.errors++;
            }
            break;
#elif defined(CULL_SPU)
        case SPUJOB_CULL:
            if (!job_cull(job.a[0])) {
                sh_out.errors++;
            }
            break;
#elif defined(AUDIO_SPU)
        case SPUJOB_AUDIO:
            if (!job_audio(job.a[0])) {
                sh_out.errors++;
            }
            break;
#else
        case SPUJOB_GRASS:
            if (!job_grass(job.a[0])) {
                sh_out.errors++;
            }
            break;
        case SPUJOB_PTCL:
            if (!job_ptcl(job.a[0], (sh_in.options & SPU_JOB_PREFETCH_PARTICLES) != 0)) {
                sh_out.errors++;
            }
            break;
        case SPUJOB_MTX:
            if (!job_mtx(job.a[0])) {
                sh_out.errors++;
            }
            break;
        case SPUJOB_THP:
            if (!job_thp(job.a[0])) {
                sh_out.errors++;
            }
            break;
#endif
        default:
            sh_out.errors++;
            break;
        }
        uint32_t ticks = t0 - spu_read_decrementer() + remainder_ticks;
        sh_out.busy_us += ticks / TICKS_PER_US;
        remainder_ticks = ticks % TICKS_PER_US;
        tail++;
        sh_out.tail = tail;
#ifdef CULL_SPU
        sh_out.cull_in = cull_in;
        sh_out.cull_kept = cull_kept;
#endif
        // After the job's own transfers: each is complete before the next one starts.
        trace_dma = 0;
        job_put(&sh_out, shared_ea + 128, 128);
    }
    spu_thread_exit(0);
    return 0;
}
