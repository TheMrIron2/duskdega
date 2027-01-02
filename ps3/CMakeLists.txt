cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_TOOLCHAIN_FILE)
    message(FATAL_ERROR "Set CMAKE_TOOLCHAIN_FILE to PS3DK's ps3-ppu-toolchain.cmake")
endif()

project(dusklight_ps3 LANGUAGES C CXX ASM)

include(ps3-self)

set(AURORA_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../dusklight/extern/aurora")
set(DUSKLIGHT_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../dusklight")
include("${DUSKLIGHT_SOURCE_DIR}/cmake/GameABIConfig.cmake")
include("${DUSKLIGHT_SOURCE_DIR}/extern/borealis/cmake/DetectVersion.cmake")
borealis_detect_version("${DUSKLIGHT_SOURCE_DIR}")
set(BOREALIS_PLATFORM_NAME ps3)
borealis_git_describe("${DUSKLIGHT_SOURCE_DIR}/extern/borealis" BOREALIS_LIB_DESCRIBE)
configure_file("${DUSKLIGHT_SOURCE_DIR}/extern/borealis/cmake/version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/borealis/version.h" @ONLY)

add_library(dusklight_ps3_compile_options INTERFACE)
target_link_libraries(dusklight_ps3_compile_options INTERFACE dusklight_game_headers)
target_compile_features(dusklight_ps3_compile_options INTERFACE cxx_std_20)
target_compile_options(dusklight_ps3_compile_options INTERFACE -fsigned-char -include global.h)
target_compile_definitions(dusklight_ps3_compile_options INTERFACE
    DUSK_BUILDING_GAME=1 DUSK_PLATFORM_PS3=1 BOREALIS_BUILD_TYPE="$<CONFIG>")
set(PS3_DEPENDENCIES "${CMAKE_CURRENT_SOURCE_DIR}/../.ps3-sdk" CACHE PATH "PS3 dependency source checkouts")
set(ABSL_PROPAGATE_CXX_STD ON)
add_subdirectory("${PS3_DEPENDENCIES}/abseil" abseil EXCLUDE_FROM_ALL)
target_compile_definitions(absl_base PRIVATE __PS3__=1)
target_compile_definitions(absl_time_zone PRIVATE __PS3__=1)
target_compile_definitions(absl_debugging_internal PRIVATE __PS3__=1)
add_subdirectory("${PS3_DEPENDENCIES}/fmt" fmt EXCLUDE_FROM_ALL)
target_include_directories(dusklight_ps3_compile_options SYSTEM INTERFACE
    "${PS3_DEPENDENCIES}/tracy/public"
    "${PS3_DEPENDENCIES}/fmt/include"
    "${PS3_DEPENDENCIES}/abseil"
    "${PS3_DEPENDENCIES}/json/include"
    "${PS3_DEPENDENCIES}/xxhash"
    "${PS3_DEPENDENCIES}/cxxopts/include"
    "${PS3_DEPENDENCIES}/sdl/include"
    "${PS3_DEPENDENCIES}/imgui"
    "${PS3_DEPENDENCIES}/webgpu-headers"
    "${PS3_DEPENDENCIES}/RmlUi-f00a0fee38391b2f927114e11bea18dc0a7dba1e/Include"
    "${DUSKLIGHT_SOURCE_DIR}/extern/borealis/include")

set(DUSKLIGHT_PS3_ENGINE_ONLY ON)
add_subdirectory("${DUSKLIGHT_SOURCE_DIR}" dusklight-engine EXCLUDE_FROM_ALL)

set(MELEE_PS3_SOURCE_DIR "${PS3_DEPENDENCIES}/melee-ps3" CACHE PATH "Melee PS3 renderer source")
if(EXISTS "${MELEE_PS3_SOURCE_DIR}/ps3/gx/backend.c")
    add_library(ps3_reference_gx STATIC EXCLUDE_FROM_ALL)
    foreach(source IN ITEMS
            gx/fifo.c gx/fpgen.c gx/gp.c gx/tevgen.c
            gx/texdec.c gx/vpgen.c gx/vtx.c gx/vxjob.c gx/vxjob_cell.c gx/xfgen.c
            os/globals.c os/intr.c os/mem.c os/ppcarch.c os/sync_cell.c)
        target_sources(ps3_reference_gx PRIVATE "${MELEE_PS3_SOURCE_DIR}/ps3/${source}")
    endforeach()
    # Fork of the melee backend: scaled EFB (internal resolution), no Melee widescreen hack.
    target_sources(ps3_reference_gx PRIVATE rsx_backend.c)
    # The 3D picture's last pass, in Cg.
    ps3_add_cg_shader_rsxcgc(ps3_reference_gx shaders/final_add.fcg)
    ps3_add_cg_shader_rsxcgc(ps3_reference_gx shaders/final_inverse.fcg)
    ps3_add_cg_shader_rsxcgc(ps3_reference_gx shaders/bright.fcg)
    # PS3DK emits adjacent 32-bit entry and TOC words in the PPU descriptor.
    set(reference_device "${MELEE_PS3_SOURCE_DIR}/ps3/gx/rsxdev_cell.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${reference_device}")
    file(READ "${reference_device}" reference_device_source)
    string(REPLACE "const u64* opd = (const u64*)" "const u32* opd = (const u32*)"
        reference_device_source "${reference_device_source}")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/reference_rsx_device.c" CONTENT "${reference_device_source}" @ONLY)
    target_sources(ps3_reference_gx PRIVATE reference_gx.c "${CMAKE_CURRENT_BINARY_DIR}/reference_rsx_device.c")
    target_include_directories(ps3_reference_gx PRIVATE
        "${MELEE_PS3_SOURCE_DIR}/ps3/include"
        "${MELEE_PS3_SOURCE_DIR}/ps3"
        "${MELEE_PS3_SOURCE_DIR}/ps3/gx"
        "${MELEE_PS3_SOURCE_DIR}/src"
        "${MELEE_PS3_SOURCE_DIR}/libs/doldecomp/include"
        "${MELEE_PS3_SOURCE_DIR}/libs/dolphin/include")
    set_target_properties(ps3_reference_gx PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES)
    target_compile_definitions(ps3_reference_gx PRIVATE TARGET_PC=1 TARGET_PS3=1
        OSCachedToPhysical=ps3_gx_cached_to_physical
        OSPhysicalToCached=ps3_gx_physical_to_cached
        OSPhysicalToUncached=ps3_gx_physical_to_uncached
        OSUncachedToPhysical=ps3_gx_uncached_to_physical
        OSCachedToUncached=ps3_gx_cached_to_uncached
        OSUncachedToCached=ps3_gx_uncached_to_cached
        OSDisableInterrupts=ps3_gx_disable_interrupts
        OSEnableInterrupts=ps3_gx_enable_interrupts
        OSRestoreInterrupts=ps3_gx_restore_interrupts
        __OSSetInterruptHandler=ps3_gx_set_interrupt_handler
        __OSUnmaskInterrupts=ps3_gx_unmask_interrupts
        OSClearContext=ps3_gx_clear_context
        OSSetCurrentContext=ps3_gx_set_current_context
        OSInitThreadQueue=ps3_gx_init_thread_queue
        OSSleepThread=ps3_gx_sleep_thread
        OSWakeupThread=ps3_gx_wake_thread)
    target_compile_options(ps3_reference_gx PRIVATE -fno-strict-aliasing)
    # Every vertex job of the SPU is also converted on the PPU and compared ("vx check:" log lines). Slow: to verify
    # a change of the vertex program on the console, never to ship.
    option(DUSKLIGHT_PS3_SPU_CHECK "Compare the vertex SPU's output with the PPU's" OFF)
    if(DUSKLIGHT_PS3_SPU_CHECK)
        target_compile_definitions(ps3_reference_gx PRIVATE GX_SPU_CHECK=1)
    endif()
    set_source_files_properties("${MELEE_PS3_SOURCE_DIR}/ps3/gx/vxjob_cell.c"
        PROPERTIES COMPILE_DEFINITIONS vx_spu_elf=vx_spu_bin)
    ps3_add_spu_image(ps3_reference_gx NAME vx_spu
        SOURCES "${MELEE_PS3_SOURCE_DIR}/ps3/gx/vxspu.c"
                "${MELEE_PS3_SOURCE_DIR}/ps3/gx/vxspu_cell.c"
                "${CMAKE_CURRENT_SOURCE_DIR}/spu/fastmem.c"
        LIBS sputhread)
else()
    message(FATAL_ERROR "Set MELEE_PS3_SOURCE_DIR to the PS3 GX renderer checkout")
endif()

# Aurora's display-list optimizer only needs GX enums; drop its WebGPU-backed state header.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AURORA_SOURCE_DIR}/lib/gx/dl.cpp")
file(READ "${AURORA_SOURCE_DIR}/lib/gx/dl.cpp" aurora_dl_source)
string(REPLACE "#include \"gx.hpp\"" "" aurora_dl_source "${aurora_dl_source}")
string(REPLACE "#include \"../internal.hpp\"" "#include \"lib/internal.hpp\"" aurora_dl_source "${aurora_dl_source}")
string(PREPEND aurora_dl_source "#include <dolphin/gx.h>\nnamespace aurora::gx { u8 comp_type_size(GXAttr, GXCompType) noexcept; u8 comp_cnt_count(GXAttr, GXCompCnt) noexcept; }\n")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/aurora_dl.cpp" CONTENT "${aurora_dl_source}" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${AURORA_SOURCE_DIR}/lib/gx/attr_fmt.cpp")
file(READ "${AURORA_SOURCE_DIR}/lib/gx/attr_fmt.cpp" aurora_attr_fmt_source)
string(REPLACE "#include \"gx.hpp\"" "#include <dolphin/gx.h>" aurora_attr_fmt_source "${aurora_attr_fmt_source}")
string(REPLACE "#include \"../internal.hpp\"" "#include \"lib/internal.hpp\"" aurora_attr_fmt_source "${aurora_attr_fmt_source}")
string(REPLACE "#include \"gx_fmt.hpp\"" "#include \"lib/gx/gx_fmt.hpp\"" aurora_attr_fmt_source "${aurora_attr_fmt_source}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/aurora_attr_fmt.cpp" CONTENT "${aurora_attr_fmt_source}" @ONLY)
add_library(dusklight_ps3_engine STATIC
    "${DUSKLIGHT_SOURCE_DIR}/src/helpers/string.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/game_clock.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/settings.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/config.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/audio/JASCriticalSection.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/mods/item_actor.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/extern/borealis/src/log.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/interp/frame_interpolation.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/interp/camera.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/interp/material.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/interp/particle.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/interp/vertex.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/interp/line.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/version.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/m_Do/m_Do_dvd_thread.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/SSystem/SComponent/c_counter.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/SSystem/SComponent/c_list.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/SSystem/SComponent/c_list_iter.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/SSystem/SComponent/c_node.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/SSystem/SComponent/c_node_iter.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/SSystem/SComponent/c_tag.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/SSystem/SComponent/c_tag_iter.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/SSystem/SComponent/c_tree.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/SSystem/SComponent/c_tree_iter.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/globals.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/OSReport.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/layout.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/trigger_viewer.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/dvd_asset.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/language.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/game_mode.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/speedrun.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/interp/samples.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/helpers/batch.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/helpers/offset_ptr.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/extras_c.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/audio/DspStub.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/d/actor/d_a_alink_dusk.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/commands.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/touch_camera.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/stubs.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/mods/svc/flow.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gd/GDLight.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/thp/THPAudio.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/thp/THPDec.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/dusk_platform.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/audio/DuskDsp.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/audio/DuskAudioSystem.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/sdl_audio_cell.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/dusk/audio/Adpcm.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/libs/freeverb/allpass.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/libs/freeverb/comb.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/libs/freeverb/revmodel.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/aurora_dl.cpp"
    "${CMAKE_CURRENT_BINARY_DIR}/aurora_attr_fmt.cpp")
target_link_libraries(dusklight_ps3_engine PRIVATE dusklight_ps3_compile_options absl::flat_hash_map fmt::fmt)
target_include_directories(dusklight_ps3_engine PRIVATE "${AURORA_SOURCE_DIR}" "${AURORA_SOURCE_DIR}/lib" "${DUSKLIGHT_SOURCE_DIR}/src" "${DUSKLIGHT_SOURCE_DIR}/libs/freeverb/include" "${DUSKLIGHT_SOURCE_DIR}/libs/freeverb/include/freeverb")
target_compile_definitions(dusklight_ps3_engine PRIVATE AURORA_PPU_GX=1 AURORA_RSX_GX=1)
target_precompile_headers(dusklight_ps3_engine PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:${DUSKLIGHT_SOURCE_DIR}/include/dusk_pch.hpp>")

add_library(dusklight_ps3_startup OBJECT EXCLUDE_FROM_ALL
    "${DUSKLIGHT_SOURCE_DIR}/src/m_Do/m_Do_main.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/m_Do/m_Do_machine.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/f_ap/f_ap_game.cpp"
    "${DUSKLIGHT_SOURCE_DIR}/src/d/d_s_logo.cpp")
target_link_libraries(dusklight_ps3_startup PRIVATE dusklight_ps3_compile_options)

add_library(aurora_ps3_mtx STATIC
    "${AURORA_SOURCE_DIR}/lib/dolphin/mtx/mtx.c"
    "${AURORA_SOURCE_DIR}/lib/dolphin/mtx/mtx44.c"
    "${AURORA_SOURCE_DIR}/lib/dolphin/mtx/mtxstack.c"
    "${AURORA_SOURCE_DIR}/lib/dolphin/mtx/mtxvec.c"
    "${AURORA_SOURCE_DIR}/lib/dolphin/mtx/quat.c"
    "${AURORA_SOURCE_DIR}/lib/dolphin/mtx/vec.c")
target_include_directories(aurora_ps3_mtx PUBLIC "${AURORA_SOURCE_DIR}/include")
# Aurora's fixed-width Dolphin types are required by the PPU's 64-bit ABI.
target_compile_definitions(aurora_ps3_mtx PUBLIC TARGET_PC=1)

set(ZSTD_SOURCE_DIR "${PS3_DEPENDENCIES}/zstd" CACHE PATH "Zstandard source checkout")
set(ZSTD_BUILD_PROGRAMS OFF)
set(ZSTD_BUILD_SHARED OFF)
set(ZSTD_BUILD_COMPRESSION OFF)
set(ZSTD_BUILD_DICTBUILDER OFF)
set(ZSTD_MULTITHREAD_SUPPORT OFF)
set(ZSTD_LEGACY_SUPPORT OFF)
add_subdirectory("${ZSTD_SOURCE_DIR}/build/cmake" zstd EXCLUDE_FROM_ALL)
add_library(ps3_rvz STATIC rvz_disc.cpp gamecube_disc.cpp dvd.cpp)
target_compile_features(ps3_rvz PUBLIC cxx_std_20)
target_compile_definitions(ps3_rvz PRIVATE TARGET_PC=1)
target_include_directories(ps3_rvz PRIVATE "${AURORA_SOURCE_DIR}/include")
target_link_libraries(ps3_rvz PRIVATE libzstd_static)

# Game-side helpers the PS3 front end calls (warp): built with the game's headers and flags.
add_library(ps3_warp_bridge STATIC warp_bridge.cpp game_profile.cpp xmb_icon.cpp png_write.cpp)
target_link_libraries(ps3_warp_bridge PRIVATE dusklight_ps3_compile_options)
target_compile_definitions(ps3_warp_bridge PRIVATE AVOID_UB=1 MTX_USE_PS=1 PARTIAL_DEBUG=1 TARGET_PC=1 VERSION=0
    WIDESCREEN_SUPPORT=1)
set_target_properties(ps3_warp_bridge PROPERTIES EXCLUDE_FROM_ALL TRUE)

# libspumars (ps3dev/PSL1GHT, MIT): job queues that several SPUs share. PS3DK's own copy has no job queue to speak of.
set(MARS_SOURCE_DIR "${PS3_DEPENDENCIES}/psl1ght/common/libspumars" CACHE PATH "libspumars source")
if(NOT EXISTS "${MARS_SOURCE_DIR}/ppu/jq/lib/jobqueue.c")
    message(FATAL_ERROR "libspumars is not there: run tools/setup.sh")
endif()
add_library(ps3_mars STATIC EXCLUDE_FROM_ALL)
foreach(source IN ITEMS base/lib/alloc base/lib/ea_cell base/lib/workload_queue base/lib/context base/lib/mpu_cell
        base/lib/mutex_cell base/lib/cond_cell base/lib/callback_cell base/lib/host_mutex_psl1ght
        jq/lib/jobqueue jq/lib/fence jq/lib/job_program)
    target_sources(ps3_mars PRIVATE "${MARS_SOURCE_DIR}/ppu/${source}.c")
endforeach()
target_include_directories(ps3_mars
    PUBLIC "${MARS_SOURCE_DIR}/include/common" "${MARS_SOURCE_DIR}/include/ppu"
    PRIVATE "${MARS_SOURCE_DIR}/ppu" "${MARS_SOURCE_DIR}/base/common" "${MARS_SOURCE_DIR}/jq/common")
# Its memory comes from spujob.c; bin2s names the SPU images after their files.
target_compile_definitions(ps3_mars PRIVATE LIBSPUMARS_INTERNAL
    malloc=ps3_mars_malloc memalign=ps3_mars_memalign free=ps3_mars_free
    mars_kernel_entry=mars_kernel_bin mars_jq_module_entry=mars_jq_module_bin)
target_compile_options(ps3_mars PRIVATE -mregnames)
# As its spu/Makefile builds them: the kernel at the bottom of local store, the queue's module above it.
# (PS3DK has older mars/ headers: named as a system folder, its own comes after ours.)
set(PS3_MARS_INCLUDES -isystem "${PS3DK}/spu/include" "-I${MARS_SOURCE_DIR}/include/common"
    "-I${MARS_SOURCE_DIR}/include/spu")
set(PS3_MARS_SPU_CFLAGS -fmodulo-sched -mfixed-range=80-127 -fschedule-insns -DLIBSPUMARS_INTERNAL
    ${PS3_MARS_INCLUDES} "-I${MARS_SOURCE_DIR}/spu"
    "-I${MARS_SOURCE_DIR}/base/common" "-I${MARS_SOURCE_DIR}/jq/common")
set(PS3_MARS_SPU_LDFLAGS -nostdlib -Wl,--sort-common -Wl,--sort-section=alignment -Wl,-s)
set(kernel "${MARS_SOURCE_DIR}/spu/base/kernel")
ps3_add_spu_image(ps3_mars NAME mars_kernel FREESTANDING NOSTARTFILES
    SOURCES "${kernel}/kernel_crt.S" "${kernel}/switch.S" "${kernel}/kernel.c" "${kernel}/dma.c" "${kernel}/mutex.c"
    CFLAGS ${PS3_MARS_SPU_CFLAGS} -mdual-nops -funroll-loops
    LDFLAGS ${PS3_MARS_SPU_LDFLAGS} -Wl,--defsym=__stack=0x29f0 -Wl,-N
    LIBS sputhread)
# The module keeps what it loaded from MARS_JQ_LS_META (jq_internal_types.h) on: it must end below that.
# (Without -mdual-nops: this compiler makes it 16 bytes too long.)
set(PS3_MARS_CHECK "${CMAKE_CURRENT_BINARY_DIR}/mars_module.ld")
file(WRITE "${PS3_MARS_CHECK}" "ASSERT(_end <= 0x5900, \"the job queue's module is too large\")\n")
ps3_add_spu_image(ps3_mars NAME mars_jq_module FREESTANDING NOSTARTFILES
    SOURCES "${MARS_SOURCE_DIR}/spu/jq/module/jq_switch.S" "${MARS_SOURCE_DIR}/spu/jq/module/jq_module.c"
            "${MARS_SOURCE_DIR}/spu/base/lib/module.S"
    CFLAGS ${PS3_MARS_SPU_CFLAGS}
    LDFLAGS ${PS3_MARS_SPU_LDFLAGS} -Wl,-Ttext-segment=0x2a00 -Wl,--entry,marsModuleEntry -Wl,-u,marsModuleEntry
            "${PS3_MARS_CHECK}"
    LIBS sputhread)

# The job SPUs (ps3/spujob.h): work moved off the PPU's two hardware threads. In a library of its own: the embedded
# SPU image must not be the first thing in the executable's .rodata, where the entry descriptor belongs (the game
# did not start at all with it there).
add_library(ps3_spujob STATIC EXCLUDE_FROM_ALL spujob.c)
target_link_libraries(ps3_spujob PUBLIC ps3_mars)
target_include_directories(ps3_spujob PRIVATE "${MARS_SOURCE_DIR}/ppu/base/lib" "${MARS_SOURCE_DIR}/jq/common")
# One kind of job each: linked at 0 with its relocations, for libspumars to move to where its module runs it.
function(ps3_add_job name define)
    cmake_parse_arguments(JOB "" "" "SOURCES;CFLAGS" ${ARGN})
    ps3_add_spu_image(ps3_spujob NAME ${name} NOSTARTFILES
        SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_main.c" ${JOB_SOURCES}
                "${CMAKE_CURRENT_SOURCE_DIR}/spu/fastmem.c"
        CFLAGS -fno-pic -D${define} ${PS3_MARS_INCLUDES} ${JOB_CFLAGS}
        LDFLAGS -Wl,-Ttext-segment=0 -Wl,--emit-relocs -Wl,--entry,marsJobMain -Wl,-u,marsJobMain
        LIBS sputhread m)
endfunction()
ps3_add_job(job_mtx JOB_MTX SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_mtx.c")
ps3_add_job(job_ptcl JOB_PTCL SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_ptcl.c")
ps3_add_job(job_grass JOB_GRASS SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_grass.c")
ps3_add_job(job_cull JOB_CULL SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_cull.c")
ps3_add_job(job_twin JOB_TWIN SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/spu/twin.c")
ps3_add_job(job_thp JOB_THP
    SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_thp.cpp" "${AURORA_SOURCE_DIR}/lib/dolphin/thp/THPDec.cpp"
    CFLAGS -DTARGET_PC=1 "-I${AURORA_SOURCE_DIR}/include")
foreach(object job_thp THPDec)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/spu/job_thp/${object}.cpp.o" APPEND DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/spujob.h" "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_spu.h"
        "${AURORA_SOURCE_DIR}/include/dolphin/thp.h")
endforeach()
# The audio mixer's SPU: most of its local store is the reverb's delay lines.
set(PS3_AUDIO_MAIN "${CMAKE_CURRENT_BINARY_DIR}/audio_main.c")
file(WRITE "${PS3_AUDIO_MAIN}" "#define AUDIO_SPU 1\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/spu/job_main.c\"\n")
ps3_add_spu_image(ps3_spujob NAME audio_spu
    SOURCES "${PS3_AUDIO_MAIN}"
            "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_audio.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/spu/fastmem.c"
    LIBS sputhread m)
# The images follow their headers too, shared with the PPU side.
foreach(object job_mtx/job_main job_mtx/job_mtx job_ptcl/job_main job_ptcl/job_ptcl job_grass/job_main job_grass/job_grass
        job_cull/job_main job_cull/job_cull job_twin/job_main job_twin/twin job_thp/job_main
        audio_spu/audio_main audio_spu/job_audio)
    add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/spu/${object}.c.o" APPEND DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/spujob.h" "${CMAKE_CURRENT_SOURCE_DIR}/twin.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_spu.h" "${CMAKE_CURRENT_SOURCE_DIR}/spu/job_main.c")
endforeach()

add_executable(dusklight_ps3_bootstrap
    bootstrap.cpp app_files.cpp debug_menu.cpp replay.cpp lab.cpp lab_link.c log_tee.c rsx_display.cpp aurora_gx_fifo.cpp gx_display_copy.cpp
    os_platform.cpp pad.cpp gcadapter.c vi.cpp gx_extra.cpp memcard.cpp present_trace.cpp thp_profile.cpp hud_layout.cpp button_glyphs.cpp menu_art.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../dusklight/src/dusk/OSContext.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../dusklight/src/dusk/OSMessage.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../dusklight/src/dusk/OSMutex.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../dusklight/src/dusk/OSThread.cpp"
    "${AURORA_SOURCE_DIR}/lib/time.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/AR.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/os/OSAddress.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/os/OSArena.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/os/OSCache.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/os/OSInit.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/os/OSTime.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gd/GDBase.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gd/GDGeometry.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXCull.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXBump.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXDispList.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXExtra.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXFifo.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXGeometry.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXLighting.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXManage.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXPixel.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXTev.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXTexture.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXTransform.cpp"
    "${AURORA_SOURCE_DIR}/lib/dolphin/gx/GXVert.cpp")
target_sources(dusklight_ps3_bootstrap PRIVATE "${AURORA_SOURCE_DIR}/lib/dolphin/pad/clamp.cpp")
set(PS3_BUTTON_GLYPH_DATA "${CMAKE_CURRENT_SOURCE_DIR}/glyphs/buttons.bti")
set(PS3_BUTTON_ORNAMENT "${CMAKE_CURRENT_SOURCE_DIR}/glyphs/ornament.bti")
set_source_files_properties(button_glyphs.cpp PROPERTIES
    COMPILE_DEFINITIONS "PS3_BUTTON_GLYPH_DATA=\"${PS3_BUTTON_GLYPH_DATA}\";PS3_BUTTON_ORNAMENT=\"${PS3_BUTTON_ORNAMENT}\""
    OBJECT_DEPENDS "${PS3_BUTTON_GLYPH_DATA};${PS3_BUTTON_ORNAMENT}")
# For the overlay's parts (rsxdev.h).
set_source_files_properties(debug_menu.cpp PROPERTIES INCLUDE_DIRECTORIES "${MELEE_PS3_SOURCE_DIR}/ps3/gx")
target_include_directories(dusklight_ps3_bootstrap PRIVATE "${AURORA_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../dusklight/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../dusklight/include"
    "${DUSKLIGHT_SOURCE_DIR}/libs/JSystem/include"
    "${AURORA_SOURCE_DIR}/include/dolphin")
target_compile_definitions(dusklight_ps3_bootstrap PRIVATE AURORA_PPU_GX=1 AURORA_RSX_GX=1 DUSK_PLATFORM_PS3=1)
set(DUSKLIGHT_BOOTSTRAP_FRAMES 120 CACHE STRING "Number of frames the PS3 bootstrap presents")
target_compile_definitions(dusklight_ps3_bootstrap PRIVATE DUSKLIGHT_BOOTSTRAP_FRAMES=${DUSKLIGHT_BOOTSTRAP_FRAMES})
option(DUSKLIGHT_PS3_RUN_GAME "Boot the full game instead of the logo bootstrap" ON)
if(DUSKLIGHT_PS3_RUN_GAME)
    target_compile_definitions(dusklight_ps3_bootstrap PRIVATE DUSKLIGHT_PS3_RUN_GAME=1)
endif()
target_compile_features(dusklight_ps3_bootstrap PRIVATE cxx_std_20)
target_link_libraries(dusklight_ps3_bootstrap PRIVATE
    "-Wl,--start-group" dusklight_ps3_engine JSystem_JFramework JSystem_JKernel JSystem_JUtility JSystem_JSupport JSystem_JGadget JSystem_J2DGraph
    dusklight_ps3_game ps3_warp_bridge ${JSYSTEM_LIBRARIES} aurora_ps3_mtx ps3_rvz "-Wl,--end-group"
    ps3_reference_gx ps3_spujob gcm_cmd gcm_sys rsx sysutil sysutil_stub fs_stub audio_stub net sysmodule io usbd_stub lv2 m)
target_link_options(dusklight_ps3_bootstrap PRIVATE "-Wl,--gc-sections" "-Wl,--undefined=vx_start" "-Wl,--undefined=_Z6main01v")
set_target_properties(dusklight_ps3_bootstrap PROPERTIES EXCLUDE_FROM_ALL TRUE)
set_source_files_properties(memcard.cpp PROPERTIES COMPILE_DEFINITIONS TARGET_PC=1)
ps3_add_self(dusklight_ps3_bootstrap)
# Installable package: /dev_hdd0/game/DUSK00001. The title id must match ps3/app_files.hpp and the
# save directory prefix in ps3/memcard.cpp.
ps3_add_pkg(dusklight_ps3_bootstrap
    TITLE "Duskdega"
    ICON "${CMAKE_CURRENT_SOURCE_DIR}/pkg/ICON0.png"
    CONTENTID "UP0001-DUSK00001_00-DUSKLIGHTPS30000")
set_target_properties(dusklight_ps3_bootstrap_pkg PROPERTIES EXCLUDE_FROM_ALL TRUE)
