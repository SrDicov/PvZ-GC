# PvZ GameCube Port

Unofficial open-source Plants vs. Zombies port for Nintendo GameCube.

## Requirements

- [devkitPro](https://devkitpro.org/) with devkitPPC
- `libogc`, `libfat-ogc`, `libjpeg`, `libpng`, `zlib`, `libvorbisidec`, `libogg`, `libasnd`, `libiso9660` (via `dkp-pacman`)

## Building

```bash
cmake -B build -DCMAKE_SYSTEM_NAME=GameCube
cmake --build build
```

Output: `build/pvz_gc.dol`

## Asset Packaging

Place game assets (images/, reanim/, particles/, etc.) in a media root directory, then:

```bash
python tools/build_pak.py /path/to/media_root -o main.pak
```

## Credits

- [PopCap Games](https://www.popcap.com/) — original Plants vs. Zombies
- [re-Plants-vs-Zombies](https://github.com/DeadCodePlants/re-Plants-vs-Zombies) — open-source reverse-engineered source
