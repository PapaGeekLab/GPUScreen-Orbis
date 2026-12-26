# Credits / Crédits

Our own code is released under the MIT license (see `LICENSE`).

**The PKG is free and non-commercial.** It contains Snes9x, whose license allows use, copying and distribution
in binary and source form **for non-commercial purposes only**. Do not sell this PKG, bundle it with a paid
product, or use it to promote one.

| Component | Author | License | Use |
|---|---|---|---|
| [Snes9x](https://github.com/snes9xgit/snes9x), libretro port [libretro/snes9x](https://github.com/libretro/snes9x) (commit `af870e0`) | Snes9x team | Snes9x license (non-commercial) | SNES core, compiled unmodified (fetched by `build.sh`); license text in `third_party/snes9x/LICENSE` |
| libretro-common (inside libretro/snes9x) | libretro team | MIT | file and string helpers used by the core |
| [Crema](https://github.com/iHaiDeeZ/Crema) | iHaiDeeZ and contributors | MPL-2.0 | toolchain and PS4 runtime, linked unmodified |
| [Mesa](https://mesa3d.org) 26.0.8, RADV with Crema's GNM back end | Mesa contributors | MIT and per-file | Vulkan driver, linked through Crema's `ps4_link_mesa` |
| Vulkan headers (from [PS4SX2](https://github.com/iHaiDeeZ/PS4SX2) `3rdparty/vulkan`) | The Khronos Group | Apache-2.0 / MIT | build only |
| [miniz](https://github.com/richgel999/miniz) 3.1.2 (`third_party/miniz`) | Rich Geldreich, RAD Game Tools, Valve Software | MIT | opening zipped games |
| [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) | OpenOrbis team | GPL-3.0 (tools) | packaging (PkgTool), `right.sprx` and modules copied from its samples |

No code from PS4SX2 is included: the display layer (`ecran_ps4.cpp`) was written for this project.

No game, BIOS or copyrighted Sony software is included. Use only games you own.

PlayStation is a trademark of Sony Interactive Entertainment. Super Nintendo is a trademark of Nintendo.
This project is not affiliated with or endorsed by Sony or Nintendo.
