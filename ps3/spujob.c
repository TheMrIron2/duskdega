// PPU side of the job SPUs (ps3/spujob.h): the audio mixer's own SPU thread, and libspumars, which runs the jobs of all
// other queues on the SPUs they share.
#include "spujob.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <lv2/spu.h>
#include <sys/spu.h>
#include <sys/systime.h>

#include <mars/context.h>
#include <mars/jq.h>

#include <mars/workload_queue.h>

#include "context_internal.h" // the SPU thread group, for the way out
#include "jq_internal_types.h" // which modules sleep, for a job that does not start

// The console gives a game six SPUs: one mixes audio, one converts vertices (melee-ps3's vxjob_cell.c).
#define SHARED_SPUS 4

static sys_spu_group_t audio_group;
static SpuJobShared audio_shared;
static SpuJob audio_ring[SPUJOB_RING];

// ---- The shared SPUs ----------------------------------------------------------------------------------------------
MARS_JOB_TYPE(JobDesc, 80);
_Static_assert(MARS_JOB_HEADER_SIZE + sizeof(SpuJobCall) == 80, "a job's descriptor");

enum { RUN_SHORT, RUN_TWIN, RUN_MOVIE, RUN_COUNT };
static const struct { const char* name; marsJqParams p; } run_params[RUN_COUNT] = {
    // A job starts behind a running one only when no SPU is free: one at a time, nothing taken ahead.
    [RUN_SHORT] = { "short", { .depth = 512, .num_spus = SHARED_SPUS, .priority = 128 } },
    // Each needs what the last one left.
    [RUN_TWIN] = { "twin", { .depth = 16, .num_spus = 1, .priority = 200, .jobs_per_take = 1, .flags = MARS_JQ_FLAG_NO_PREFETCH } },
    [RUN_MOVIE] = { "movie", { .depth = 16, .num_spus = 2, .priority = 64, .jobs_per_take = 1, .flags = MARS_JQ_FLAG_NO_PREFETCH } },
};
static marsContext* mars;
static marsJqId runs[RUN_COUNT];

#define PROGRAM(name) extern const unsigned char name##_bin[], name##_bin_end[]
PROGRAM(job_mtx);
PROGRAM(job_ptcl);
PROGRAM(job_grass);
PROGRAM(job_cull);
PROGRAM(job_twin);
PROGRAM(job_thp);
extern const unsigned char audio_spu_bin[];

static const struct { const unsigned char *elf, *end; uint32_t scratch, stack; } programs[] = {
    [SPUJOB_GRASS] = { job_grass_bin, job_grass_bin_end, 0, 16384 },
    [SPUJOB_CULL] = { job_cull_bin, job_cull_bin_end, CULL_SCRATCH, 8192 },
    [SPUJOB_TWIN] = { job_twin_bin, job_twin_bin_end, 0, 16384 },
    [SPUJOB_PTCL] = { job_ptcl_bin, job_ptcl_bin_end, 0, 16384 },
    [SPUJOB_MTX] = { job_mtx_bin, job_mtx_bin_end, 0, 16384 },
    [SPUJOB_THP] = { job_thp_bin, job_thp_bin_end, 0, 16384 },
};
#define PROGRAMS (sizeof(programs) / sizeof(programs[0]))
static uint64_t program_ea[PROGRAMS];

typedef struct Queue {
    int state; // 0 not started, 1 running, -1 failed, -2 given up until its jobs are done (still_waiting)
    uint32_t options;
    uint32_t head, tail; // jobs submitted; done, with all before them
    int lock;            // tail and what follows
    uint64_t ticks;
    uint32_t errors, cull_in, cull_kept;
    SpuDmaStats dma;
} Queue;
static Queue queues[SPUQ_COUNT]; // (of the audio's: state only)
static struct JobDesc descs[SPUQ_COUNT][SPUJOB_RING];
static SpuDone done_q[SPUQ_COUNT][SPUJOB_RING];
static uint32_t twin_state[4] __attribute__((aligned(16)));

// libspumars allocates here, once and for good, instead of from the game's runtime heap (ps3/CMakeLists.txt).
static uint8_t mars_memory[384 << 10] __attribute__((aligned(128)));
static uint32_t mars_used;

void* ps3_mars_memalign(size_t align, size_t size)
{
    const uint32_t at = (uint32_t) ((mars_used + align - 1) & ~(align - 1));

    if (align > 128 || size > sizeof(mars_memory) || at > sizeof(mars_memory) - size) {
        printf("spujob: no room for %u bytes of libspumars\n", (unsigned) size);
        return NULL;
    }
    mars_used = at + (uint32_t) size;
    return mars_memory + at;
}

void* ps3_mars_malloc(size_t size)
{
    return ps3_mars_memalign(16, size);
}

void ps3_mars_free(void* p)
{
    (void) p;
}

// Every SPU thread group the game starts (ours, the vertex program's): the way out to the XMB stops them all, as a
// process that exits with SPU groups still running never gets back to the XMB.
static sys_spu_group_t all_groups[16];
static int all_count;

void ps3_spu_group_add(sys_spu_group_t group)
{
    if (all_count < 16) {
        all_groups[all_count++] = group;
    }
}

void ps3_spu_stop_all(void)
{
    int i;

    for (i = 0; i < all_count; i++) {
        const s32 r = sysSpuThreadGroupTerminate(all_groups[i], 0);
        const s32 d = sysSpuThreadGroupDestroy(all_groups[i]);

        printf("spujob: SPU group %d of %d stopped (%08x, %08x)\n", i + 1, all_count, (unsigned) r, (unsigned) d);
    }
    all_count = 0;
}

static bool start_audio(void)
{
    static sysSpuImage image;
    static sys_spu_thread_t thread;
    sysSpuThreadGroupAttribute gattr;
    sysSpuThreadAttribute tattr;
    sysSpuThreadArgument arg;
    s32 r;

    audio_shared.ring_ea = (uint32_t) (uintptr_t) audio_ring;
    r = sysSpuImageImport(&image, audio_spu_bin, SPU_IMAGE_PROTECT);
    sysSpuThreadGroupAttributeInitialize(gattr);
    sysSpuThreadGroupAttributeName(gattr, "audio_spu");
    r = r != 0 ? r : sysSpuThreadGroupCreate(&audio_group, 1, 100, &gattr);
    sysSpuThreadAttributeInitialize(tattr);
    sysSpuThreadAttributeName(tattr, "audio_spu");
    sysSpuThreadArgumentInitialize(arg);
    arg.arg0 = (u64) (uintptr_t) &audio_shared;
    r = r != 0 ? r : sysSpuThreadInitialize(&thread, audio_group, 0, &image, &tattr, &arg);
    r = r != 0 ? r : sysSpuThreadGroupStart(audio_group);
    if (r != 0) {
        printf("spujob: audio SPU setup failed (%08x)\n", (unsigned) r);
        return false;
    }
    ps3_spu_group_add(audio_group);
    return true;
}

static bool start_shared(void)
{
    int r = marsContextCreate(&mars, SHARED_SPUS, 100, 2000), i;
    uint32_t t;

    if (r == MARS_SUCCESS) {
        ps3_spu_group_add(mars->mpu_context->spu_thread_group);
    }
    for (i = 0; i < RUN_COUNT && r == MARS_SUCCESS; i++) {
        r = marsJqCreate(mars, &runs[i], run_params[i].name, &run_params[i].p);
    }
    for (t = 0; t < PROGRAMS && r == MARS_SUCCESS; t++) {
        if (programs[t].elf != NULL) {
            r = marsJobProgramCreate(programs[t].elf, (uint32_t) (programs[t].end - programs[t].elf), &program_ea[t]);
        }
    }
    if (r != MARS_SUCCESS) {
        printf("spujob: libspumars setup failed (%d, at queue %d)\n", r, i);
        return false;
    }
    printf("spujob: %d shared SPUs, %u KB for libspumars\n", SHARED_SPUS, (unsigned) mars_used >> 10);
    return true;
}

void ps3_spujob_init(void)
{
    int q;

    // Several SPU users share one process; an error here only means it is set up already.
    sysSpuInitialize(6, 0);
    queues[SPUQ_AUDIO].state = start_audio() ? 1 : -1;
    const int state = start_shared() ? 1 : -1;
    for (q = 0; q < SPUQ_COUNT; q++) {
        if (q != SPUQ_AUDIO) {
            queues[q].state = state;
        }
    }
}

// Counts the jobs that are done, up to the first that is not. Any thread; one at a time.
static void collect(int q)
{
    Queue* const u = &queues[q];
    uint32_t tail;

    if (__atomic_exchange_n(&u->lock, 1, __ATOMIC_ACQUIRE)) {
        return;
    }
    for (tail = u->tail;; tail++) {
        const SpuDone* d = &done_q[q][tail % SPUJOB_RING];

        if (__atomic_load_n(&d->seq, __ATOMIC_ACQUIRE) != tail + 1) {
            break;
        }
        u->ticks += d->ticks;
        u->errors += d->errors;
        u->cull_in += d->cull_in;
        u->cull_kept += d->cull_kept;
        u->dma.commands += d->dma.commands;
        u->dma.get_bytes += d->dma.get_bytes;
        u->dma.put_bytes += d->dma.put_bytes;
        u->dma.wait_ticks += d->dma.wait_ticks;
        __atomic_store_n(&u->tail, tail + 1, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&u->lock, 0, __ATOMIC_RELEASE);
}

static uint32_t tail_of(int q)
{
    return __atomic_load_n(q == SPUQ_AUDIO ? &audio_shared.tail : &queues[q].tail, __ATOMIC_ACQUIRE);
}

static int is_done(int q, uint32_t seq)
{
    if ((int32_t) (tail_of(q) - seq) >= 0) {
        return 1;
    }
    if (q == SPUQ_AUDIO) {
        return 0;
    }
    collect(q);
    return (int32_t) (tail_of(q) - seq) >= 0;
}

static int run_of(int q);
static uint32_t submit_ticks; // PPU time

static uint32_t submit_shared(int q, const SpuJob* job)
{
    const uint32_t start = (uint32_t) __builtin_ppc_get_timebase();
    Queue* const u = &queues[q];
    struct JobDesc* const d = &descs[q][u->head % SPUJOB_RING];
    SpuJobCall* c;
    int r;

    if (job->type >= PROGRAMS || program_ea[job->type] == 0) {
        return 0;
    }
    memset(d, 0, sizeof(*d));
    d->header.program_ea = program_ea[job->type];
    d->header.size = sizeof(*d);
    d->header.scratch_size = programs[job->type].scratch;
    d->header.stack_size = programs[job->type].stack;
    c = MARS_JOB_USER_DATA(d);
    c->a[0] = job->a[0];
    c->a[1] = job->a[1];
    c->a[2] = q == SPUQ_TWIN ? (uint32_t) (uintptr_t) twin_state : 0;
    c->options = __atomic_load_n(&u->options, __ATOMIC_RELAXED);
    c->done_ea = (uint32_t) (uintptr_t) &done_q[q][u->head % SPUJOB_RING];
    c->seq = u->head + 1;
    r = marsJqSubmit(&runs[run_of(q)], (const marsJob*) d, 0, 0,
                     MARS_JQ_SUBMIT_NONE);
    if (r != MARS_SUCCESS) {
        static int told;

        if (told++ < 20) {
            printf("spujob: job %u refused (%d)\n", (unsigned) job->type, r);
        }
        return 0;
    }
    __atomic_fetch_add(&submit_ticks, (uint32_t) __builtin_ppc_get_timebase() - start, __ATOMIC_RELAXED);
    return ++u->head;
}

static int run_of(int q)
{
    return q == SPUQ_TWIN ? RUN_TWIN : q >= SPUQ_MOVIE ? RUN_MOVIE : RUN_SHORT;
}

// Where the queues stand, for a wait that does not end and for the stall report.
void ps3_spujob_report(void)
{
    int q;

    for (q = 0; q < SPUQ_COUNT; q++) {
        const uint32_t tail = tail_of(q), head = q == SPUQ_AUDIO ? audio_shared.head : queues[q].head;

        if (q == SPUQ_AUDIO) {
            printf("spujob: queue %d (audio): %u jobs in, %u done\n", q, (unsigned) head, (unsigned) tail);
        } else {
            const struct JobDesc* d = &descs[q][tail % SPUJOB_RING];
            uint32_t type;

            for (type = 0; type < PROGRAMS && (program_ea[type] == 0 || d->header.program_ea != program_ea[type]); type++) {
            }
            printf("spujob: queue %d: state %d, %u jobs in, %u done; the next is of type %u, its mark %u\n", q,
                   queues[q].state, (unsigned) head, (unsigned) tail, (unsigned) type,
                   (unsigned) done_q[q][tail % SPUJOB_RING].seq);
        }
    }
    for (q = 0; q < RUN_COUNT; q++) {
        const struct mars_jq* jq = (const struct mars_jq*) (uintptr_t) runs[q].jq_ea;

        if (jq != NULL) {
            printf("spujob: %s: %u submitted, %u taken, SPUs asleep %x\n", run_params[q].name, (unsigned) jq->tail.tail,
                   (unsigned) jq->head.head, (unsigned) jq->head.idle);
        }
    }
}

// Every SPU of the queue looks at it again. One that is awake finds the signal before it next sleeps, and goes on.
static void wake_all(int q)
{
    struct mars_jq* jq = (struct mars_jq*) (uintptr_t) runs[run_of(q)].jq_ea;
    int i;

    __atomic_exchange_n(&jq->head.idle, 0, __ATOMIC_SEQ_CST);
    for (i = 0; i < jq->config.num_spus; i++) {
        marsWorkloadQueueSignalSend(mars, jq->config.workload_id[i]);
    }
}

// A wait for a job that has gone on since *since: a PS3 once stopped for good in one (2027-01-02). After 50 ms the SPUs are
// woken, in case the job lies in the queue and they sleep. After a second the queue is given up: its work goes to the PPU,
// and a job lost leaves a picture with something missing instead of a game that stands still. Should its jobs come to an end
// after all (an emulator that stood still), it is used again. False: given up.
#define WAKE_US 50000u
#define LOST_US 1000000u
static uint32_t rescued;
static int still_waiting(int q, uint32_t seq, uint64_t* since, int* woken)
{
    const uint64_t now = sysGetSystemTime();

    if (*since == 0) {
        *since = now;
    } else if (!*woken && now - *since >= WAKE_US) {
        *woken = 1;
        if (rescued < 20) {
            printf("spujob: queue %d: job %u not done after 50 ms; waking the SPUs\n", q, (unsigned) seq);
            ps3_spujob_report();
        }
        if (q != SPUQ_AUDIO) {
            wake_all(q);
        }
    } else if (now - *since >= LOST_US) {
        printf("spujob: queue %d: job %u lost; its work goes to the PPU\n", q, (unsigned) seq);
        ps3_spujob_report();
        __atomic_store_n(&queues[q].state, -2, __ATOMIC_RELEASE);
        return 0;
    }
    return 1;
}

static void wait_ended(int q, uint32_t seq, uint64_t since, int woken)
{
    if (woken && rescued++ < 20) {
        printf("spujob: queue %d: job %u done after %u us\n", q, (unsigned) seq, (unsigned) (sysGetSystemTime() - since));
    }
}

uint32_t ps3_spujob_submit(int q, const SpuJob* job)
{
    uint64_t since = 0;
    int woken = 0;

    const int state = __atomic_load_n(&queues[q].state, __ATOMIC_ACQUIRE);
    const uint32_t head = q == SPUQ_AUDIO ? audio_shared.head : queues[q].head;
    if (state == -2 && is_done(q, head)) {
        printf("spujob: queue %d: all its jobs are done after all; it is used again\n", q);
        __atomic_store_n(&queues[q].state, 1, __ATOMIC_RELEASE);
    } else if (state != 1) {
        return 0;
    }
    // The rings hold jobs that are not done.
    while (!is_done(q, head + 1 - SPUJOB_RING)) {
        sysUsleep(20);
        if (!still_waiting(q, head + 1 - SPUJOB_RING, &since, &woken)) {
            return 0;
        }
    }
    if (q != SPUQ_AUDIO) {
        return submit_shared(q, job);
    }
    audio_ring[head % SPUJOB_RING] = *job;
    __atomic_store_n(&audio_shared.head, head + 1, __ATOMIC_RELEASE);
    return head + 1;
}

int ps3_spujob_done(int q, uint32_t seq)
{
    return seq != 0 && is_done(q, seq);
}

int ps3_spujob_wait_until(int q, uint32_t seq, uint64_t deadline_us)
{
    int done;

    while (!(done = ps3_spujob_done(q, seq)) && sysGetSystemTime() < deadline_us) {
        sysUsleep(50);
    }
    if (!done) {
        __atomic_store_n(&queues[q].state, -1, __ATOMIC_RELEASE);
    }
    return done;
}

void ps3_spujob_wait(int q, uint32_t seq)
{
    // The audio thread gives its hardware thread away at once; the main thread expects short waits.
    unsigned spins = q == SPUQ_AUDIO ? 2000 : 0;
    uint64_t since = 0;
    int woken = 0;

    if (__atomic_load_n(&queues[q].state, __ATOMIC_ACQUIRE) != 1) {
        return;
    }
    while (!is_done(q, seq)) {
        if (++spins < 2000) {
            // Low SMT priority while spinning: the other hardware thread gets the core.
            __asm__ volatile("or 1,1,1");
        } else {
            sysUsleep(30);
            if (!still_waiting(q, seq, &since, &woken)) {
                break;
            }
        }
    }
    wait_ended(q, seq, since, woken);
    __asm__ volatile("or 2,2,2");
}

static uint32_t busy_of(int q)
{
    return q == SPUQ_AUDIO ? audio_shared.busy_us : (uint32_t) (queues[q].ticks * 10 / 798); // of the 79.8 MHz timebase
}

void ps3_spujob_sleep(int q, uint32_t seq)
{
    static uint32_t last_us[SPUQ_COUNT];
    const uint32_t before = busy_of(q);
    uint64_t since = 0;
    int woken = 0;

    if (__atomic_load_n(&queues[q].state, __ATOMIC_ACQUIRE) != 1) {
        return;
    }
    if (last_us[q] > 20 && last_us[q] < 2000 && !ps3_spujob_done(q, seq)) {
        sysUsleep(last_us[q]);
    }
    while (!ps3_spujob_done(q, seq)) {
        sysUsleep(30);
        if (!still_waiting(q, seq, &since, &woken)) {
            return;
        }
    }
    wait_ended(q, seq, since, woken);
    last_us[q] = busy_of(q) - before;
}

uint32_t ps3_spujob_submit_us(void)
{
    return __atomic_exchange_n(&submit_ticks, 0, __ATOMIC_RELAXED) / 80;
}

void ps3_spujob_cull_stats(uint32_t* in, uint32_t* kept)
{
    static uint32_t last_in, last_kept;
    uint32_t i = queues[SPUQ_GP].cull_in, k = queues[SPUQ_GP].cull_kept;

    *in = i - last_in;
    *kept = k - last_kept;
    last_in = i;
    last_kept = k;
}

void ps3_spujob_stats(int q, uint32_t* busy_us, uint32_t* jobs, uint32_t* errors)
{
    static uint32_t last_busy[SPUQ_COUNT], last_tail[SPUQ_COUNT];
    uint32_t busy = busy_of(q), tail = tail_of(q);

    *busy_us = busy - last_busy[q];
    *jobs = tail - last_tail[q];
    *errors = q == SPUQ_AUDIO ? audio_shared.errors : queues[q].errors;
    last_busy[q] = busy;
    last_tail[q] = tail;
}

void ps3_spujob_dma_stats(int q, SpuDmaStats* stats)
{
    static SpuDmaStats previous[SPUQ_COUNT];
    const SpuDmaStats* source = q == SPUQ_AUDIO ? &audio_shared.dma : &queues[q].dma;
    SpuDmaStats current = {
        __atomic_load_n(&source->commands, __ATOMIC_RELAXED),
        __atomic_load_n(&source->get_bytes, __ATOMIC_RELAXED),
        __atomic_load_n(&source->put_bytes, __ATOMIC_RELAXED),
        __atomic_load_n(&source->wait_ticks, __ATOMIC_RELAXED),
    };

    *stats = (SpuDmaStats) {
        current.commands - previous[q].commands,
        current.get_bytes - previous[q].get_bytes,
        current.put_bytes - previous[q].put_bytes,
        current.wait_ticks - previous[q].wait_ticks,
    };
    previous[q] = current;
}

void ps3_spujob_set_option(int q, uint32_t option, int enabled)
{
    uint32_t* const options = q == SPUQ_AUDIO ? &audio_shared.options : &queues[q].options;

    if (enabled) {
        __atomic_fetch_or(options, option, __ATOMIC_RELEASE);
    } else {
        __atomic_fetch_and(options, ~option, __ATOMIC_RELEASE);
    }
}
