// Shared by the job SPU's sources.
#ifndef PS3_JOB_SPU_H
#define PS3_JOB_SPU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
// Blocking transfers between local store and main memory; 16-byte aligned addresses, sizes multiples of 16.
void job_get(void* ls, uint32_t ea, uint32_t size);
void job_put(const void* ls, uint32_t ea, uint32_t size);
// Words, at the same place within 16 bytes on both sides.
void job_put_words(const void* ls, uint32_t ea, uint32_t count);
// One nonblocking transfer followed later by a wait on the same tag. Tag 8 is for blocking helpers; 1, 2 and 29 to
// 31 are the job queue's.
void job_dma_get(void* ls, uint32_t ea, uint32_t size, uint32_t tag);
void job_dma_record_get(uint32_t commands, uint32_t bytes);
void job_dma_wait(uint32_t tag);

// 1 when the job ran.
int job_grass(uint32_t job_ea);
int job_ptcl(uint32_t job_ea, int prefetch);
int job_audio(uint32_t job_ea);
int job_cull(uint32_t job_ea);
int job_mtx(uint32_t job_ea);
int job_thp(uint32_t job_ea);
int job_twin(uint32_t job_ea, uint32_t res_ea);
extern uint32_t cull_in, cull_kept;
extern uint32_t twin_bad_recs;
// The job's room beside its own variables (CULL_SCRATCH): not cleared, as 200 KB would be for every list.
extern uint8_t* job_scratch;

#ifdef __cplusplus
}
#endif

#endif
