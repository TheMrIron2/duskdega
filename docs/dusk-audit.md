# Duskdega PS3 performance audit

30 December 2026 · Full-game RSX path · Baseline `f215ea4`

## Follow-up

- **Allocation recovery.** Scanout setup restores direct-display IDs and unbinds the extra tiles before freeing them. The original EFB remains available for copy-based presentation. If the driver rejects cleanup, the affected allocation stays reserved. Twin now allocates history before mapping streams and releases it on mapping failure. PowerPC QEMU passed fault injection for every extra scanout allocation and bind, each registration, scratch setup and Twin setup. The injection used a mock RSX device.
- **Memory telemetry.** The GP now logs live and peak allocation requests for textures and EFB copies, texture retries, failures and waits, and the culling arena high-water mark. The main thread logs free space within the runtime heap alongside user memory. These figures exclude allocator overhead. The RSX allocator API exposes allocation and free operations only, so the largest free block remains unknown.
- **SPE telemetry and particle prefetch.** `opt spudma 1` logs per-queue DMA commands, transferred bytes and time spent waiting for tags during jobs. The vertex worker has separate counters. Both Twin reports now use the same sample of queue activity. `opt ptclprefetch 1` issues the next particle node read on tag 3 while processing the current node. It uses one extra 176-byte local buffer and keeps the existing GX layout. The big-endian PowerPC test compared the output and axis writes for all eight particle shapes, both list directions, short jobs and output exhaustion. Prefetch stays off by default pending console timing.
- **PPU register check.** I compiled Aurora's matrix translation unit with PS3DK GCC 16.1.0 at `-O2 -mcpu=cell -mhard-float -fmodulo-sched`. Both VMX guards were active. The concat kernel uses `v0–v19` without stack accesses. The envelope saves `v23–v31` and `r31` across the call and its inner loops have no stack spills. With modulo scheduling disabled, the envelope's text section shrank from 2,228 to 532 bytes and vector saves dropped from nine to four. Concat stayed at 316 bytes. The scheduling comparison is from object code and needs hardware timing before changing the build flags.
- **Native compile coverage.** PS3DK compiled the affected SPE workers, the PPU renderer, device layer, queue and profiler objects. The Docker image carried the cross-compilers but lacked the runtime archives and stubs needed to link. The WSL installation of PS3DK v0.39.0 linked and packaged the full-game Release build at `9ce25e1`. On-console validation and timing are pending.
- **Host test fixtures.** The Twin test now enables camera-space matching like the game. The existing Twin assertions and all 20,000 fragment-program cases pass on PowerPC QEMU. Fresh dependency setup also succeeds after excluding the two dirty-submodule markers from the game patch.

The remainder records the initial audit. File and patch line numbers refer to that snapshot.

**The clearest SIMD opportunity is particle input.** The worker follows a linked list with a blocking DMA per node. Grass already arrives in batches but still transforms one blade at a time. Vertex lighting shows how to keep the game’s existing layout and transpose small groups locally. Matrix processing already uses explicit SIMD and showed little exposed wait in the sample below.

**Measure memory before adding staging buffers.** A title/movie capture had only 8.35–8.54 MiB of free system user memory after startup. Six tiled colour surfaces alone occupied 60 MiB of RSX local memory. Neither figure tells us the largest allocation that will succeed.

## Evidence and limits

I traced the port sources and the patches applied by `tools/setup.sh:41–50` to Dusklight `77705f8`, Aurora `3227d76` and melee-ps3 `401e6a2`. Line numbers for patches refer to the patch files. The dependency trees, SDK, compiler command database and unstripped PPU/SPU ELFs were absent. This limits coverage of unchanged upstream code, automatic vectorisation and actual register allocation. The packaged SELF has readable ELF headers but no matching build provenance here.

Runtime observations come from the existing local `build-ps3-title-movie/log.txt`, not a fresh run or a representative gameplay benchmark. The log is outside version control. It contains 430 numbered performance reports, including movie playback. For example, report 3 (lines 1124–1140) recorded the following work.

| Worker | Observed work | Interpretation |
|---|---|---|
| Vertex | 1,365 jobs over two seconds, zero PPU fallbacks or GP waits | Dispatch worked. This count includes conversion without lighting. |
| Cull | 22,709 triangles in, 4,205 kept, 5,127 µs per frame | About 81% rejected. Measure the RSX work saved against worker time. |
| Matrix | 449 matrices in 78 jobs, 217 µs per frame, zero GP waits | Small jobs. The comparison counter was zero too, so this says nothing about accuracy. |
| Twin | 60 doubled frames, 2,049 µs on SPU and 6 µs reported GP wait per frame | The GP counter covers scan buffer acquisition through submission, including setup. It does not time the job to completion (`ps3/rsx_backend.c:6782–6835`). |
| General | Zero jobs | This window cannot establish the payoff of grass or particle optimisation. |

Across all 430 reports, 175 reported nonzero culling time and 109 reported nonzero general job counts. Only 19 of 214 separate 120-frame lighting summaries reported any lit SPU draws. These are counts of reports with activity, not utilisation percentages. Capture dense foliage, many emitters and a crowded level separately before ranking changes by frame-time benefit.

## PPU VMX and registers

The explicit AltiVec paths are concentrated in patched game and math code. `tools/build.bat:15–17` requests Release. `ps3/CMakeLists.txt:21–34, 312–324` sets platform definitions and relies on the external toolchain for target flags. Check the effective flags and predefined macros per translation unit before assuming all code can use VMX.

| Path | How the lanes and registers are used |
|---|---|
| Aurora `C_MTXConcat` and `ps3_mtx_envelope` (`patches/aurora.patch:1205–1293`) | Guarded by `__ALTIVEC__ && __PPU__`. Three float4 rows per matrix. Paired left/right loads and stores handle unaligned rows. Inline `vspltw` with vector constraints broadcasts directly from a VMX register. Multiply-adds and a lane select handle translation. Both inputs are loaded before writing the result. Envelopes retain three running row sums across indexed joints. `ps3_opt_mtxvec` defaults to 1. |
| J3D animation (`patches/dusklight.patch:576–630, 790–835`) | The key search is scalar. Eight signed shorts are unpacked and converted in two vectors, then stored to an aligned float array for scalar Hermite interpolation. The envelope caller uses the Aurora routine. Mode 2 compares with the original paths. |
| Interpolated matrices (`patches/dusklight.patch:7595–7596, 7643–7651, 7699–7726`) | Separate aligned matrix storage, 48-byte stride. Three vector loads per source and three row results for `a + (b - a) * step`. A cached result avoids recomputing a blend. The four-copy step array and the key conversion above are places to check for stack traffic. |

**Register pressure remains unmeasured.** The concat source names six input rows, three output rows, masks and splats. Their lifetimes overlap differently after scheduling. Counting those variables cannot establish a physical register count. The envelope adds index and pointer arithmetic in general-purpose registers and three persistent vector accumulators. The scalar key consumer crosses from VMX to floating-point work through an array in source. Inspect whether stores are immediately reloaded, especially in the inner loop. Aurora’s explicit splat already addresses one such compiler issue.

I found no port-wide reservation of PPU registers in the checked-in build rules. The inline `mftb` reads in the matrix test request a general register. `or 1,1,1` and `or 2,2,2` in `ps3/spujob.c:211–219` are hardware thread priority hints during polling and restoration. They preserve the register values. The `sync` at `ps3/rsx_backend.c:6812` orders publication of a command stream. The register compaction in `patches/melee-ps3.patch` targets RSX fragment programs and gives no PPU spill information.

For a reproducible register audit, save the Release compiler commands, link map and symbolised ELF. Use the SDK PPU objdump with `-drC` on the linked functions and inlined callers. Record peak live GPR, FPR and VMX values separately around loops, stack-relative stores followed by reloads, and saves around calls. Separate prologue saves from loop spills. Check for `vspltw`, `vmaddfp` and vector load/store pairs. Run the existing 100,000-case matrix test (`ps3/debug_menu.cpp:1213–1216`), animation comparisons and `interpcheck` alongside timings. No disassembly or console comparisons were performed for this audit.

## SPE work and data layout

`ps3/CMakeLists.txt:102–107, 226–273` builds a separate vertex image and four job images. Five job queues run the general image twice, for main and matrix work, plus audio, cull and Twin (`ps3/spujob.c:57–85`). The capture confirms all five starts and the vertex worker at lines 16–27. Movie decode borrows idle matrix/general workers. It does not add another SPE.

The queue design is sound for bulk transfers. Each ring has 256 × 64-byte descriptors, with producer and consumer counters on separate 128-byte lines. Five rings cost 80 KiB plus shared state. The PPU publishes with release ordering and reads completion with acquire ordering. The common `job_get` and `job_put` split transfers into at most 16 KiB commands and wait on tag 1 before returning (`ps3/spujob.h:10–39`, `ps3/spujob.c:116–164`, `ps3/spu/job_main.c:11–43`). Asynchronous PPU submission can therefore coexist with serial DMA inside a worker.

An array of structures (AoS) keeps one object’s fields together. A structure of arrays (SoA) keeps, for example, four different objects’ X values together. A float4 can be excellent for one matrix row or point without being SoA. The important question is what each lane computes.

| Worker and source | Input and SIMD assessment |
|---|---|
| Vertex conversion and lighting, `patches/melee-ps3.patch:4454–4558, 4711–4940` | Indexed gathers or local tables feed byte shuffles, masks and widening. Lighting loads four interleaved vertices and transposes positions and normals into four-wide component vectors, then transposes results back. This is the best example of local SoA. The tail repeats the last vertex. Eligibility requires at least 1,024 vertices and specific formats and lighting state (`ps3/rsx_backend.c:3925–3955`). |
| Culling, `ps3/rsx_backend.c:4544–4577`, `ps3/spu/job_cull.c:13–145` | PPU expands cached positions to contiguous XYZW float4 records with W = 1 and separate 16-bit indices. Blocks of 1,024 positions and 8,160 indices feed vector transforms, clip comparisons and shuffled determinant terms. SIMD works within a point or triangle. Indexed lookups, horizontal sums, compaction and sorting limit cross-triangle parallelism. |
| Matrices, `ps3/spu/job_mtx.c:8–110` | A list of tagged addresses drives up to 64 separate 64-byte reads on tag 2 before a completion wait. Each supplies a potentially misaligned 48-byte matrix. Shifts realign rows. Even/odd double lanes and explicit rounding preserve PPU arithmetic intent. Float vectors handle normal cofactors. Output is contiguous at 96 bytes per matrix. Good row SIMD, scattered input. |
| Twin, `ps3/spu/twin.c:19–77, 107–137, 239–283` | Packed command words, separate records, offsets, checkpoints and change logs. Four-lane comparisons and row blends suit the constants. Stream parsing, hash walks and history seeks remain irregular. A wholesale SoA conversion would add work at the RSX boundary. |
| Grass and flowers, `ps3/spujob.h:59–104`, `ps3/spu/job_grass.c:73–134` | Up to 64 contiguous 64-byte blades per read. Each contains a matrix and metadata. Template positions are float triples. Scalar-source loops compose and transform one blade at a time, then emit packed 18/19-byte vertices. Good DMA locality, little explicit arithmetic SIMD. |
| Particles, `ps3/spu/job_ptcl.c:13–66, 263–295` | Each next/previous pointer depends on a blocking read of a 160-byte node plus alignment padding. The reciprocal-square-root refinement extracts lane zero. This uses vector instructions for one scalar. The 8 KiB output buffer batches writes but leaves input latency exposed. |
| Mixer, `ps3/spu/job_audio.c:10–43, 327 onward` | Bulk 64-channel AoS, separate filter and result arrays, persistent voice state, planar dry/send buffers and interleaved stereo output. Decode and filter histories are recurrent. No explicit four-voice kernel found. Try independent mix accumulation first. |
| THP, `ps3/thp_profile.cpp:20–32, 57–104`, `ps3/spu/job_thp.cpp:10–47` | Contiguous compressed input, 96 KiB including DMA padding, then separate tiled Y/U/V row writes. The wrapper uses intrinsics for timing. The visible decoder patch (`patches/aurora.patch:2620–2705`) establishes row streaming, not four-block SIMD. |

All images link `ps3/spu/fastmem.c` for vector copies and fills. This does not imply vector arithmetic in each caller. Local store limits overlap too. The cull arrays alone total about 219 KiB of 256 KiB before code, stack and alignment. THP reserves 96 KiB input and 24 KiB row buffers in the general image. Check each image’s map and stack high-water mark before double buffering.

## Main memory

The root `EBOOT.BIN` (SHA-256 prefix `cbf232e1045b10eb`) has 46,731,164 bytes (44.57 MiB) of summed ELF `PT_LOAD` memory sizes. One writable segment alone has 24,717,720 bytes in memory versus 146,076 bytes of file content. This explains why package size is a poor guide to static memory demand. Segment sizes include zero-filled storage and exclude subsequent heap allocations. They do not measure physical residency.

`ps3/os_platform.cpp:16–78` budgets from available user memory, subtracts 16 MiB ARAM and a 48 MiB runtime allowance, rounds down to MiB and caps MEM1 at 128 MiB. Allocation retries down to 80 MiB. ARAM follows MEM1 outside the GX arena. The runtime allowance is headroom, not a separate allocation.

| Allocation or observation | Size and accounting |
|---|---|
| Capture lines 2–19 | 218,112 KiB total user memory, 169,472 KiB initially free. MEM1 101 MiB plus ARAM 16 MiB left 49,656 KiB. From before RSX init to before GP FIFO, system free fell from 48,312 to 23,400 KiB. The latter also reported 992 KiB free inside a 26,048 KiB runtime heap. |
| Game heaps and static storage | Game heap sizing is six times the base plus 4 MiB inside the game budget (`patches/dusklight.patch:8922–8933`). Static buffers include a 6 MiB GX copy pool, 384 KiB matrix, 512 KiB particle and 1 MiB grass arenas, and two THP slots with 864 KiB of input and planes each (`ps3/aurora_gx_fifo.cpp:239–266`, patch lines 1124, 2018, 3696, `ps3/thp_profile.cpp:20–32`). Do not subtract these again from post-load free memory. |
| Runtime graphics allocations | Texture scratch 4 MiB plus about 5.33 MiB, vertex staging 1 MiB and cull arena 5 MiB (`ps3/rsx_backend.c:6049–6102`). The 1 MiB GP FIFO follows (`ps3/reference_gx.c:227–230`). These figures exclude device host buffers and allocation overhead. |
| Twin on demand | Three 1 MiB input and three output streams mapped for RSX reads, plus 3.36 MiB for records, positions, logs and checkpoints. Uncapped mode can add three more 1 MiB outputs. See `ps3/twin.h:9–14`, `ps3/rsx_backend.c:6455–6493, 6697–6719` and `patches/melee-ps3.patch:2069–2081`. |
| Later samples | All 43 lines matching `memory: … KB of user memory free` fell between 8,552 and 8,744 KiB. Sampling every 20 seconds misses transient peaks and fragmentation. JSystem heap exhaustion can still occur independently. |

## RSX local memory

The active path calls `gx_rsx_init` through `ps3/reference_gx.c:205–229`. Counting the bootstrap display implementation as well would double-count unrelated targets. The following reconstruction uses the 1080p log at lines 10–15 and 92–99, `DEV_SCAN_BUFS` in `patches/melee-ps3.patch:1165` and `ps3/rsx_backend.c:5581–5618, 6058–6065, 6231–6247`.

| Local allocation | MiB | Basis |
|---|---:|---|
| Six tiled colour surfaces | 60 | 8,192-byte pitch, 10,240 KiB each. Scan slot zero reuses the EFB colour allocation. |
| Shared tiled depth | 10.875 | 11,136 KiB, tall enough for display copies. |
| Scratch picture | 5 | Half a colour surface, confirmed ready. |
| Display-list vertex cache | 16 | Requested size if allocation succeeds. The 1 MiB staging area is in main memory. |
| **Subtotal with cache** | **91.875** | Excludes display buffers, textures, programs, additional XFB copies and allocator padding. |

The device also logged three display offsets. Three tightly packed 1920 × 1080 × 4 images would add 23.73 MiB if retained. Their actual pitch and lifetime must be verified before adding them to a resident total. Tiled EFB allocations use maximum dimensions, so reducing internal resolution can reduce work without reclaiming these bytes. Copy-backed XFBs allocate `EFB_PITCH × xfb_max_h` on demand (`ps3/rsx_backend.c:5715`).

Texture cache capacity is 512 entries, not a byte budget. An in-use eviction can idle the RSX. On allocation failure, `tex_alloc` finishes outstanding work, frees non-EFB textures and retries (`ps3/rsx_backend.c:2471–2506`). Fragment microcode also uses local allocations. No measured local free-space minimum follows from the system-memory counter.

## Recommended order

1. **Track and recover allocation failures.** In `scan_make`, partial tile allocation or registration failure sets a sticky failed state without unwinding earlier allocations. In `twin_alloc`, successful stream mapping followed by failed history allocation loses the local stream pointer. These are possible one-time losses, not observed recurring leaks. Test injected failures, unwind in reverse order after safe unbinding, and verify fallback presentation. Track live and peak bytes by pool, largest free block where available, texture waits and arena resets across scene changes.
2. **Measure exposed waits before changing kernels.** Record per-worker DMA bytes, calls and wait ticks alongside GP stalls and frame-time percentiles on the same replay. Separate Twin buffer, flip and stream waits. Compare culling on/off with identical camera motion and verify visibility for both frames.
3. **Prototype small batches.** First prefetch the next particle node while computing the current one. Compare with packing four particles per block, including PPU traversal and copy time. Preserve list direction, neighbour-dependent orientation and output order. For grass, transpose four blades locally and retain the existing GX writer. Check short tails, colours, normals and output bytes. Keep matrix rounding until comparisons justify a change.
4. **Use the sibling port selectively.** At `fzgx-ps3` revision `e6580ebad`, `ps3/gx/backend.c:3779` uses VMX selection to preserve exact quad corners and `ps3/gx/texspu.c:100–125` shares a worker with JPEG. The latter is a useful scheduling comparison if texture conversion proves costly. Duskdega already borrows workers for movies. Measure queue contention before moving another workload.
