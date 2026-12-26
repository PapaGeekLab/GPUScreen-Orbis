#!/bin/bash
# Builds eboot.bin in WSL (Ubuntu 24.04) with the Crema toolchain (https://github.com/iHaiDeeZ/Crema), cloned to
# ~/cemups4 and set up as its README says, and PS4SX2 (https://github.com/iHaiDeeZ/PS4SX2) cloned to ~/ps4sx2
# (only for its Vulkan headers). Snes9x is fetched to ~/snes9x at the commit this release was tested with.
# Needs glslangValidator (apt install glslang-tools).
set -e
export PS4_SYSROOT=/root/cemups4-build/sysroot
source /root/cemups4/scripts/ps4-env.sh
SRC="$(cd "$(dirname "$0")" && pwd)"
B=/root/gpuscreen-build
SNES9X_COMMIT=af870e0e46e02c64818d02db221040cc06d4aafc
if [ ! -d ~/snes9x ]; then git clone https://github.com/libretro/snes9x ~/snes9x; fi
git -C ~/snes9x checkout -q $SNES9X_COMMIT
rm -rf $B; mkdir -p $B
glslangValidator -V --vn vs_spv -o $B/vs.h "$SRC/plein.vert"
glslangValidator -V --vn fs_spv -o $B/fs.h "$SRC/ecran.frag"
cat $B/vs.h $B/fs.h | grep -v "pragma once" > $B/shaders.h
ps4_cmake -S "$SRC" -B $B -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE=/root/cemups4/toolchain/ps4-cemu.cmake -DPS4_PORT_DIR=/root/cemups4 -DPS4_PAID=0x3800000000000035 > $B/configure.log 2>&1 || { tail -30 $B/configure.log; exit 1; }
make -C $B -j"$(nproc)" > $B/build.log 2>&1 || { grep -E "error|undefined" $B/build.log | head -30; exit 1; }
ls -la $B/gpuscreen_eboot/eboot.bin
