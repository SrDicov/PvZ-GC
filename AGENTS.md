# AGENTS.md

Fork of re-plants-vs-zombies (PvZ GOTY decompilation) focused on **PS2 and Wii console ports**. Game code spans `Lawn/`, `Sexy.TodLib/`, `SexyAppFramework/`; per-platform code lives in `SexyAppFramework/platform/{pc,ps2,wii,switch,3ds}`. Entry points: `main.cpp` (PC), `SexyAppFramework/platform/ps2/main_pvz_ps2.cpp`, `SexyAppFramework/platform/wii/pvz_wii_main.cpp`.

## Hard rules — read CODESTYLE.MD (`AGENT.MD` points to it; it is authoritative)

- Everything in English: code comments and function definitions. (Existing code comments are a Spanish/English mix; keep them, don't translate.)
- Comments: technical only, only when necessary. Don't improve comments/formatting of unrelated code.
- Keep the existing style of the code you touch — do not reformat or restyle.
- Don't create giant CPP files. Keep things well-factored.
- **If you notice dead code, do NOT delete it.**
- **NO COMPILES** — do not compile. Toolchains are Windows-only anyway (`build ps2.bat`/`build wii.bat` need C:\devkitPro or bundled `psdevwindows/` PS2SDK, native Windows CMake). Verify by reading, not building.

## Build (Windows, via presets)

- PS2: `build ps2.bat` (log level 0), `build ps2 log.bat` (log level 2), `build ps2.bat clean` (wipe `build/ps2-release`), `build ps2.bat iso`.
- Wii: `build wii.bat` with keywords `clean`, `game` (no-op, kept for habits), `data` (stages `data/assets` + `data/resources` to `bin/wii/sd/apps/BetaPlusPlus/data`). Extra args are forwarded to the configure step: `build wii.bat -DFOO=ON`. `strip elf wii.bat` strips the Wii ELF.
- Linux PC build: `cmake -G Ninja -B build && cmake --build build` (SDL2 desktop build; `configure.sh` is the mingw cross-compile variant).
- `ps2dev/` is empty — the PS2 toolchain is the bundled `psdevwindows/` (PS2DEV/PS2SDK env vars set by the preset). `ps2sdk` samples/READMEs under `psdevwindows/ps2sdk/` are third-party, don't touch.

## Build gotchas

- Sources are collected via plain `file(GLOB ...)` — a NEW `.cpp` in a globbed dir is NOT picked up by an existing build dir; re-configure (or `clean`) for it to appear. `DefinitionStreaming.cpp` is listed explicitly for this reason.
- `Sexy.TodLib/TodDrawTriangle.cpp` and `TodDrawTriangleInc.cpp` are included into each other — never build them; never add them to any source list.
- `SEXY_LOG_LEVEL` (cmake cache, 0/1/2) is the one logging switch for every target; PS2 defaults to 0. Never set `IMG_DOWNSCALE` > 1 on PS2 (halves logical image dims with no global coordinate scaling; renderer scatters).
- Wii builds with OpenGX (no SDL2); PS2 uses its own GS renderer (`Ps2GsRenderer.cpp`, `Ps2GsTexture.cpp`, `Ps2VramAllocator.cpp`) plus `-include SDL.h` shims in the platform dirs.
- On PS2, `printf/puts/putchar/__cxa_throw/new/free` are link-wrapped: all logging goes to `<save prefix>/userdata/log.txt`, not stdout. `pvz_ps2_syms.elf` (unstripped) is kept next to the stripped `pvz_ps2.elf`; resolve crash addresses with `mips64r5900el-ps2-elf-addr2line -f -C -e pvz_ps2_syms.elf 0x<pc>`.
- `LOW_MEMORY` and `WII_TEXTURE_RGB5A3` (Wii) / `PS2_GS_TEXTURE_SHRINK_SHIFT`, `PS2_TRACE_ENABLE` in `Ps2Trace.h` (PS2) are the console tuning switches.

## Game data & testing

- The original game's `main.pak` + `properties/` are NOT in the repo (proprietary; no `data/` dir). PS2 boots from a FAT32 USB (`usb:/`), disc, or ISO; Wii loads from SD. `tools/build_pak.py` builds `main.pak` from assets.
- Run in PCSX2 (PS2 ELF) or Dolphin (Wii: open `bin/wii/BetaPlusPlus.elf` directly, or copy `bin/wii/sd/*` to SD root).

## Code conventions (SexyAppFramework style)

- Public member data over accessors; prefix: `m` = class member, `the` = parameter, `a` = local.
- Contributor markings: `@Contributor`, `@Contributor todo: ...`, and `@Contributor GOTY: 0xADDRESS` when reversing addresses.

CI: `.github/workflows/` only covers Windows x86 (MSYS2 mingw32) and Switch; no PS2/Wii CI.