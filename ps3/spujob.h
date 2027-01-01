// The work queues between the PPU and the port's SPU programs (ps3/spujob.c, ps3/spu/job_main.c). Jobs are work the
// PPU's two hardware threads have no time for. The audio mixer has an SPU of its own; the others share theirs through
// libspumars' job queues, so an SPU that finished one kind of job takes the next of any kind. Both sides are
// big-endian; stdint types only. Every address is below 4 GB and every block the SPU reads or writes is 16-byte
// aligned with a size that is a multiple of 16 (MFC transfers).
#ifndef PS3_SPUJOB_H
#define PS3_SPUJOB_H

#include <stdint.h>

#define SPUJOB_RING 256

enum {
    SPUJOB_NOP = 0,
    SPUJOB_GRASS = 1, // a[0]: a GrassJob's address
    SPUJOB_AUDIO = 2, // a[0]: an AudioJob's address (SPUQ_AUDIO only)
    SPUJOB_CULL = 3,  // a[0]: a CullJob's address
    SPUJOB_PTCL = 5,  // a[0]: a PtclJob's address
    SPUJOB_MTX = 6,   // a[0]: a MtxJob's address
    SPUJOB_THP = 7,   // a[0]: a ThpJob's address
    SPUJOB_TWIN = 4,  // a[0]: a TwinJob's address, a[1]: its TwinResult's (twin.h; SPUQ_TWIN only)
};

typedef struct SpuJob {
    uint32_t type;
    uint32_t a[15];
} __attribute__((aligned(64))) SpuJob;

enum { SPU_JOB_TRACE_DMA = 1, SPU_JOB_PREFETCH_PARTICLES = 2 };

typedef struct SpuDmaStats {
    uint32_t commands, get_bytes, put_bytes, wait_ticks;
} SpuDmaStats;

// The audio mixer's queue. The PPU writes the first 128 bytes, the SPU the second, so neither transfer overwrites the
// other's line.
typedef struct SpuJobShared {
    uint32_t ring_ea;
    uint32_t head; // jobs queued
    uint32_t options;
    uint32_t ppu_pad[29];

    uint32_t tail; // jobs finished
    uint32_t errors;
    uint32_t busy_us; // time spent in jobs
    uint32_t pad0;
    SpuDmaStats dma;
    uint32_t spu_pad[24];
} __attribute__((aligned(128))) SpuJobShared;

// What a shared SPU's job finds in its descriptor, and what it leaves when it is done: seq, written last.
typedef struct SpuJobCall {
    uint32_t a[4];
    uint32_t options, done_ea, seq, pad;
} SpuJobCall;

typedef struct SpuDone {
    uint32_t ticks, errors;
    uint32_t cull_in, cull_kept; // triangles
    SpuDmaStats dma;
    uint32_t pad[7];
    uint32_t seq;
} __attribute__((aligned(64))) SpuDone;

// Compressed movie frame in main memory and three GX I8 planes. The decoder writes one MCU row per DMA.
#define THP_SPU_INPUT_MAX (96u * 1024u)
#define THP_SPU_WIDTH_MAX 1024u
#define THP_SPU_HEIGHT_MAX 512u
enum { THP_JOB_QUEUED, THP_JOB_DESCRIPTOR, THP_JOB_INPUT, THP_JOB_FIRST_ROW, THP_JOB_DONE };
typedef struct ThpJob {
    uint32_t input_ea, input_size;
    uint32_t y_ea, u_ea, v_ea;
    uint32_t width, height;
    uint32_t result_ea;
} __attribute__((aligned(16))) ThpJob;

typedef struct ThpResult {
    int32_t status;
    uint32_t phase;
    uint32_t ticks;
    uint32_t pad;
} __attribute__((aligned(16))) ThpResult;

// ---- Grass ------------------------------------------------------------------------------------------------------
// One blade of grass: its model matrix and what its colour is made from (d_grass.inc blade_amb_color).
typedef struct GrassBlade {
    float model[3][4];
    // Grass: add_col is the blade's colour word. Flowers: the four bytes are the blade's RGBA.
    int16_t add_col;
    uint16_t pad0;
    float pos_x, pos_z;
    uint32_t pad1;
} __attribute__((aligned(16))) GrassBlade; // 64 bytes

#define GRASS_MAX_VTX 192
#define GRASS_MAX_POS_REFS 64
#define GRASS_MAX_POS 256
#define GRASS_VTX_BYTES 18 // position 3 x f32, normal index, colour RGBA8, texture coordinate index
// Flowers: position, normal index, colour 0 index, colour 1 RGBA8, texture coordinate index.
#define FLOWER_VTX_BYTES 19
#define GRASS_MODE_GRASS 0
#define GRASS_MODE_FLOWER 1

// A batch of blades that share a leaf template. The SPU writes the display list at out_ea: draws of at most
// 65535 vertices (GX_TRIANGLES, vertex format 1), then zeros up to out_size.
typedef struct GrassJob {
    float view[3][4];
    uint32_t blades_ea, blade_count;
    uint32_t out_ea, out_size;
    uint16_t vtx_count; // per blade
    uint8_t pos_ref_count;
    uint8_t wolf;       // wolf power-up colours
    uint8_t amb[3];     // the room's ambient colour
    uint8_t mode;       // GRASS_MODE_*
    float bg_amb[3];    // g_env_light.bg_amb_col[0] / 255
    uint8_t prim;       // the draws' GX opcode: 0x91 triangles, 0x81 quads (vertex format 1); 0 is 0x91
    uint8_t pad0[3];
    uint32_t pad1[2];   // to 96 bytes
    uint8_t vtx[GRASS_MAX_VTX][4]; // pos, nrm, clr, tex indices
    uint8_t pos_refs[GRASS_MAX_POS_REFS];
    float pos[GRASS_MAX_POS][3];
    uint8_t alpha[GRASS_MAX_POS]; // the colour array's alphas
} __attribute__((aligned(128))) GrassJob;

// ---- Particles ---------------------------------------------------------------------------------------------------
enum {
    PTCL_BILLBOARD, PTCL_ROT_BILLBOARD, PTCL_Y_BILLBOARD, PTCL_ROT_Y_BILLBOARD, PTCL_D_BILLBOARD, PTCL_ROTATION,
    PTCL_DIRECTION, PTCL_ROT_DIRECTION, PTCL_SHAPES
};
// An emitter's particles as one draw: GX_QUADS, vertex format 1, position 3 x f32, colours RGBA8, texture ST 2 x f32.
// What gives way first when the RSX is behind, leaves and heat haze. Each has a limit of its own by its id: this many times
// the nearest (1 to 4), or 0 for the ones that always stay, kept of 256. Up to its limit a thing has its full size; from
// there it shrinks and is gone at THIN_END times that.
#define THIN_END 1.75f
#define PTCL_KEPT 64
#define LEAF_KEPT 128
static inline float thin_limit(uint32_t id, uint32_t kept)
{
    const uint32_t h = (id * 2654435761u) >> 24;

    return h < kept ? 0.0f : 1.0f + 3.0f * (float) (h - kept) / (float) (256 - kept);
}

// The size, 0 to 1, of a heat haze sprite; near: the nearest limit.
static inline float haze_size(uint32_t id, float at, float near)
{
    const float limit = near * thin_limit(id, PTCL_KEPT);
    const float s = limit == 0.0f ? 1.0f : (THIN_END - at / limit) * (1.0f / (THIN_END - 1.0f));

    return s > 1.0f ? 1.0f : s < 0.04f ? 0.0f : s;
}

typedef struct PtclJob {
    uint32_t node_ea, count, backwards; // the list's first (or last) node
    uint32_t out_ea, out_size;          // room for all of them behind a word, to 16 bytes
    uint32_t shape, dir, rot, plane;    // PTCL_*, mDirType, mRotType, mPlaneType
    uint32_t vtx_count, clr0, clr1, tex; // corners; which colours they have; texture coordinates moved by age
    uint32_t prm_from_ptcl, prm_anm, env_from_ptcl;
    uint32_t prm, env, global_prm, global_env; // RGBA
    float scale_x, scale_y, emtr_dir[3], emtr_pos[3];
    float cam[3][4], ybb[4]; // mPosCamMtx; mYBBCamMtx [1][1] [1][2] [2][1] [2][2]
    float tile[2], trans_x[2], trans_y[2], size_x[2], size_y[2], turn[2]; // per frame of age, at the start
    float vtx[8][5]; // x, y, z, s, t
    float thin; // not 0: particles shrink from this distance on (haze_size)
    uint32_t pad[7];
} __attribute__((aligned(128))) PtclJob;

// ---- Model matrices ----------------------------------------------------------------------------------------------
// Behind it, count words: a joint matrix's address, + 1 when its axes are as long as each other (the
// normal matrix is then the matrix itself). The SPU writes 96 bytes for each: 12 floats, and 9 for the normals.
typedef struct MtxJob {
    float base[3][4];
    uint32_t count, out_ea, pad[2];
} __attribute__((aligned(16))) MtxJob;

// ---- The audio mixer ---------------------------------------------------------------------------------------------
#define MIX_FRAMES 80 // DSP_SUBFRAME_SIZE
#define AUDIO_CHANNELS 64

// JASDsp::TChannel as the game lays it out (DuskDsp.cpp checks it): the SPU reads the game's own table.
typedef struct AudioChannel {
    uint16_t active, finished, pitch, reset;
    int16_t pause;
    struct { uint16_t bus, target, current, progress; } out[6];
    uint16_t pan_dolby, fx_mix, init_volume, volume, mixer_set;
    uint16_t samples_per_block, pad0;
    uint32_t sample_position, stream_position, samples_left;
    uint16_t bytes_per_block, loop_flag;
    int16_t loop_last, loop_penult;
    uint16_t filter_mode, forced_stop;
    uint32_t pad1, loop_start, end_sample, wave_address, sample_count;
    int16_t fir[8], iir[8];
    uint32_t base_ea;
} AudioChannel;

#define AUDIO_PLAYED 1
#define AUDIO_FINISHED 2
typedef struct AudioResult {
    uint32_t samples_left, sample_position, stream_position, flags;
} AudioResult;

// One subframe. The SPU keeps the voices' and the reverb's state from job to job; first: it starts anew.
typedef struct AudioJob {
    uint32_t channels_ea, filters_ea, results_ea, out_ea; // out: MIX_FRAMES pairs of floats
    uint32_t storage_ea, first, reverb_on, pad0;
    uint32_t reset[2]; // the voices that start again, a bit each
    float level, master_from, master_to;
    float rev_gain, rev_feedback, rev_damp1, rev_damp2, rev_wet1, rev_wet2;
} __attribute__((aligned(128))) AudioJob;

// ---- Triangle culling -----------------------------------------------------------------------------------------------
#define CULL_MAX_VERTS 8704
#define CULL_SCRATCH 216320 // spu/job_cull.c Room
typedef struct CullJob {
    uint32_t pos_ea, nverts; // four floats each: x, y, z, 1; the first is vertex base
    uint32_t idx_ea, nidx;   // 16-bit, three a triangle
    uint32_t out_ea;         // nidx of them, rounded up to 16 bytes
    float face;              // 1 drops triangles with a positive determinant, -1 a negative one, 0 neither
    uint32_t twin;           // a triangle stays when m or m2 shows it
    uint32_t sort;           // nearest first, 2720 at a time: for a solid draw the RSX skips the pixels they hide
    float m[3][4];           // model to clip: the rows x, y, w
    float m2[3][4];          // the same for the in-between frame
    uint32_t base;           // the indices count from here: a list of more than CULL_MAX_VERTS goes in parts
    float thin;              // not 0: leaves shrink from so many times their size (the nearest limit) on, and then go
    float unproj[2];         // clip x and y to lengths as w has them
    uint32_t leaf_ea;        // for each vertex the middle of its leaf, and the leaf's size times its limit
    uint32_t leaf_out_ea;    // the vertices' places then: x, y, z, 1, each times leaf_scale
    float leaf_scale;
} __attribute__((aligned(128))) CullJob;

// Each queue numbers its jobs and counts them done in that order, on whichever SPU and in whichever order they ran.
// Jobs of one queue may run side by side, except the twin's. One thread submits to a queue.
enum {
    SPUQ_MAIN = 0, // grass, particles
    SPUQ_AUDIO = 1,
    SPUQ_GP = 2, // culling
    SPUQ_TWIN = 3,
    SPUQ_MTX = 4,
    SPUQ_MOVIE = 5, // two pictures at a time, a queue each
    SPUQ_MOVIE2 = 6,
    SPUQ_COUNT
};

#ifdef __cplusplus
extern "C" {
#endif
// Starts the SPUs. Once, before the threads that use them.
void ps3_spujob_init(void);
// The way out to the XMB: stops every SPU thread group the game started.
void ps3_spu_stop_all(void);
// PPU side. 0 when there is none (the caller does the work itself).
// Returns the job's sequence number for ps3_spujob_wait.
uint32_t ps3_spujob_submit(int q, const SpuJob* job);
// Waits until the job is done or the system time is deadline_us. 1 when it is done; if not, the queue takes no more jobs.
int ps3_spujob_wait_until(int q, uint32_t seq, uint64_t deadline_us);
// Until the job with that number has finished.
void ps3_spujob_wait(int q, uint32_t seq);
// The same for a thread that should give its time away: asleep for as long as the last job took, then in short steps.
void ps3_spujob_sleep(int q, uint32_t seq);
int ps3_spujob_done(int q, uint32_t seq);
// Microseconds the SPU spent in jobs since the last call, and how many jobs it ran.
// Triangles the culling read and kept since the last call.
void ps3_spujob_cull_stats(uint32_t* in, uint32_t* kept);
void ps3_spujob_stats(int q, uint32_t* busy_us, uint32_t* jobs, uint32_t* errors);
// PPU microseconds spent handing jobs to the shared SPUs since the last call.
uint32_t ps3_spujob_submit_us(void);
void ps3_spujob_dma_stats(int q, SpuDmaStats* stats);
void ps3_spujob_set_option(int q, uint32_t option, int enabled);
#ifdef __cplusplus
}
#endif

#endif
