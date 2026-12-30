// Host check for the SPE particle reader. Link job_ptcl.c with -DPTCL_HOST -lm.
#include "../spujob.h"
#include "../spu/job_spu.h"

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { NODES = 110, FIRST = 1028, STRIDE = 176, OUTPUT = 20480, OUTPUT_SIZE = 16384 };
static uint8_t memory[OUTPUT + OUTPUT_SIZE] __attribute__((aligned(128)));
static uint8_t baseline[sizeof(memory)];
static void* pending;
static uint32_t pending_ea, pending_size, requests;

void job_get(void* ls, uint32_t ea, uint32_t size)
{
    assert(((uintptr_t) ls | ea | size) % 16 == 0 && ea + size <= sizeof(memory));
    memcpy(ls, memory + ea, size);
}

void job_put(const void* ls, uint32_t ea, uint32_t size)
{
    assert(((uintptr_t) ls | ea | size) % 16 == 0 && ea + size <= sizeof(memory));
    memcpy(memory + ea, ls, size);
}

void job_put_words(const void* ls, uint32_t ea, uint32_t count)
{
    assert(((uintptr_t) ls % 16) == ea % 16 && ea + count * 4 <= sizeof(memory));
    memcpy(memory + ea, ls, count * 4);
}

void job_dma_get(void* ls, uint32_t ea, uint32_t size, uint32_t tag)
{
    assert(tag == 3 && pending == NULL);
    pending = ls;
    pending_ea = ea;
    pending_size = size;
    requests++;
}

void job_dma_wait(uint32_t tag)
{
    assert(tag == 3 && pending != NULL);
    job_get(pending, pending_ea, pending_size);
    pending = NULL;
}

static void check(unsigned shape, bool backwards, uint32_t count, uint32_t out_size)
{
    PtclJob job = {0};
    job.node_ea = FIRST + (backwards ? NODES - 1 : 0) * STRIDE;
    job.count = count;
    job.backwards = backwards;
    job.out_ea = OUTPUT;
    job.out_size = out_size;
    job.shape = shape;
    job.dir = 4;
    job.vtx_count = 4;
    job.clr0 = job.clr1 = job.tex = 1;
    job.prm = 0xffaa8844u;
    job.global_prm = job.global_env = ~0u;
    job.scale_x = job.scale_y = 1;
    job.cam[0][0] = job.cam[1][1] = job.cam[2][2] = 1;
    job.vtx[1][0] = job.vtx[2][1] = job.vtx[3][2] = 1;
    memset(memory, 0, sizeof(memory));
    memcpy(memory, &job, sizeof(job));
    for (unsigned i = 0; i < NODES; i++) {
        uint32_t ea = FIRST + i * STRIDE;
        uint32_t links[2] = { i > 0 ? ea - STRIDE : 0, i + 1 < NODES ? ea + STRIDE : 0 };
        float pos[3] = { i + 1.0f, i * 0.1f, 0 };
        float axis_and_scale[5] = { 0, 0, 1, 1, 1 };
        uint32_t status = i % 23 == 5 ? 8 : 0;

        memcpy(memory + ea, links, sizeof(links));
        memcpy(memory + ea + 8, pos, sizeof(pos));
        memcpy(memory + ea + 23 * 4, axis_and_scale, sizeof(axis_and_scale));
        memcpy(memory + ea + 33 * 4, &status, sizeof(status));
    }

    uint8_t initial[sizeof(memory)];
    memcpy(initial, memory, sizeof(memory));
    int result = job_ptcl(0, 0);
    assert(pending == NULL);
    memcpy(baseline, memory, sizeof(memory));
    memcpy(memory, initial, sizeof(memory));
    requests = 0;
    assert(job_ptcl(0, 1) == result);
    assert(pending == NULL && memcmp(memory, baseline, sizeof(memory)) == 0);
    assert((requests != 0) == (count > 1));
    assert(result == (out_size == OUTPUT_SIZE));
}

int main(void)
{
    for (unsigned dir = 0; dir < 2; dir++) {
        for (unsigned shape = 0; shape < PTCL_SHAPES; shape++) {
            check(shape, dir, NODES + 1, OUTPUT_SIZE);
        }
        check(PTCL_DIRECTION, dir, 0, OUTPUT_SIZE);
        check(PTCL_DIRECTION, dir, 1, OUTPUT_SIZE);
        check(PTCL_DIRECTION, dir, 32, OUTPUT_SIZE);
        check(PTCL_DIRECTION, dir, NODES, 16);
    }
    puts("particle prefetch matches blocking traversal");
}
