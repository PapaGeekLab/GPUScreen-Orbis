# PS4 GPU Screen (SNES): a libretro frontend whose picture is scaled and filtered by the PS4 GPU (Vulkan, Mesa RADV
# from the Crema toolchain), with Snes9x as the core. See README.md for how to build.
cmake_minimum_required(VERSION 3.13)
project(gpuscreen C CXX ASM)
set(CMAKE_CXX_STANDARD 20)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif ()
set(PS4_PORT_DIR "$ENV{HOME}/cemups4" CACHE PATH "Crema")
include(${PS4_PORT_DIR}/toolchain/ps4-love-style.cmake)

# ---- cœur Super Nintendo : Snes9x (file list from libretro/Makefile.common) ----
set(SNES9X_DIR "$ENV{HOME}/snes9x" CACHE PATH "Snes9x (libretro/snes9x), see build.sh")
set(SN "${SNES9X_DIR}")
set(LC "${SN}/libretro/libretro-common")
set(SN_C c4emu.c msu1.c zipfile.c srtc.c obc1.c bsflash.c tile.c bsx.c spc7110.c fxemu.c sdd1.c seta.c sa1hw.c dsp.c filter/snes_ntsc.c)
set(LC_C compat/compat_posix_string.c compat/compat_strcasestr.c compat/compat_snprintf.c compat/compat_strl.c compat/fopen_utf8.c
    encodings/encoding_utf.c encodings/encoding_crc32.c encodings/encoding_deflate.c features/features_cpu.c file/file_path.c
    file/file_path_io.c streams/file_stream.c streams/file_stream_transforms.c string/rstrtod.c string/stdstring.c time/rtime.c
    vfs/vfs_hybrid.c file/retro_dirent.c)
list(APPEND LC_C_EXTRA "${CMAKE_CURRENT_SOURCE_DIR}/compat/snes9x_vfs_ps4.c")
set(SN_CXX apu/apu.cpp apu/bapu/dsp/sdsp.cpp apu/bapu/smp/smp.cpp apu/bapu/smp/smp_state.cpp cheats2.cpp clip.cpp controls.cpp
    cpu.cpp cpuexec.cpp cpuops.cpp crosshairs.cpp dma.cpp gfx.cpp globals.cpp loadzip.cpp memmap.cpp ppu.cpp sa1.cpp sa1cpu.cpp
    snapshot.cpp sha256.cpp bml.cpp fscompat.cpp libretro/libretro.cpp)
list(TRANSFORM SN_C PREPEND "${SN}/")
list(TRANSFORM LC_C PREPEND "${LC}/")
list(TRANSFORM SN_CXX PREPEND "${SN}/")
add_library(coeur STATIC ${SN_C} ${LC_C} ${LC_C_EXTRA} ${SN_CXX})
target_include_directories(coeur PRIVATE "${SN}/libretro" "${LC}/include" "${SN}" "${SN}/apu" "${SN}/apu/bapu" "${LC}")
target_compile_definitions(coeur PRIVATE __LIBRETRO__ ALLOW_CPU_OVERCLOCK SKIP_STDIO_REDEFINES HAVE_STRINGS_H NDEBUG)
target_compile_options(coeur PRIVATE -O2 -w)

# ---- le lanceur ----
add_executable(gpuscreen ${PS4_RUNTIME_SOURCES} main.cpp ecran_ps4.cpp "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz/miniz.c")
set_target_properties(gpuscreen PROPERTIES LINKER_LANGUAGE CXX)
set(VULKAN_HEADERS "$ENV{HOME}/ps4sx2/3rdparty/vulkan/include" CACHE PATH "en-tetes Vulkan")
target_include_directories(gpuscreen PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${VULKAN_HEADERS} "${SN}/libretro" "${LC}/include" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz")
foreach (sym ps4_jit_owner ps4_jit_dump_function)
    string(APPEND CMAKE_EXE_LINKER_FLAGS " --defsym=${sym}=0")
endforeach ()
string(APPEND CMAKE_EXE_LINKER_FLAGS " -u gethostbyname -u getaddrinfo --error-limit=0")
ps4_link_mesa(gpuscreen)
target_link_libraries(gpuscreen PRIVATE coeur ${PS4_SYSROOT}/lib/libsmb2.a ${PS4_SYSROOT}/lib/libnfs.a
                      z SceSysmodule SceSystemService SceUserService SceVideoOut SceAudioOut ScePad SceNet SceNetCtl
                      SceRandom SceSsl SceHttp pthread)
ps4_add_eboot(gpuscreen)
