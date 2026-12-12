# 🐄 Barnyard-NX

## ⚠️ Disclaimer

Barnyard-NX is an unofficial, fan-made Nintendo Switch homebrew port of Barnyard (2006). It is not affiliated with,
authorized by or endorsed by Nintendo, THQ Nordic, Paramount, Nickelodeon, Blue Tongue Entertainment or any other
rights holder of the original game.

All original game assets, characters, trademarks and intellectual property belong to their respective owners. No game
files are included in this repository, its releases or the installer website. You must provide your own lawfully
obtained copy of the Windows PC version of Barnyard (2006).

**BARNYARD-NX IS FREE AND NOT FOR SALE.**

---

**Native Nintendo Switch port of Barnyard (2006)**, built on the [OpenBarnyard](https://github.com/InfiniteC0re/OpenBarnyard)
decompilation: 30 FPS gameplay at native 1080p docked and 720p handheld, Nintendo Switch controls, and optional graphics
settings.

## 📥 Install with the web installer

**➡️ [Barnyard-NX Installer](https://johnjames29.github.io/Barnyard-NX/)** (community site, not an official product)

1. Open the installer in Chrome, Edge, Firefox or Safari on a computer.
2. Select the folder of your Barnyard PC installation (the one containing `Data`), or the `Data` folder itself.
3. The installer checks your files and builds the package **in your browser**. Nothing is uploaded.
4. Download the ZIP and extract it to the root of your microSD card, or use **Write to SD card** in Chrome or Edge.
5. Hold **R** while starting a game to open the Homebrew Menu (title takeover, needed for enough memory), then start Barnyard-NX.

The result on the SD card:

```
switch/
└── Barnyard-NX/
    ├── Barnyard-NX.nro
    ├── Data/            your game files, plus Data/Textures/Misc (Switch button glyphs)
    ├── licenses/
    ├── Save/            created by the game
    └── graphics.ini     created when you change graphics settings
```

Regional and patched PC copies are accepted. The installer checks the essential files and file formats rather than exact
checksums, separates warnings from real problems, and lists the languages found.

## 🔄 Updating

Use the installer again. Choose **Update the program only** if your `Data` folder is already on the SD card; the package
then holds only the program and its small extra files. Saves (`Save`) and graphics settings (`graphics.ini`) are never
part of a package, so updating keeps them.

## 🎮 Features

- Original Barnyard gameplay, graphics, music, dialogue and sound effects.
- Native ARM64 execution, OpenGL rendering.
- Nintendo Switch controls and Switch button prompts.
- Saving and loading, compatible with PC saves.
- Automatic switching between 1080p docked and 720p handheld.
- **Options → Language** (title screen): English (UK), English (US), Nederlands, Deutsch, Italiano, Español, Français,
  as found in your game data. Voices and the attract movie fall back to English where the PC data has no localised version.
- **Options → Graphics** (title screen and pause menu):
  - Presets: Performance, Original (default), Enhanced and Custom; Restore Defaults.
  - Frame rate limit: 30 FPS (default) or 60 FPS.
  - FPS counter, render distance (75–150%) and grass detail.
  - Internal resolution: 100%, 83% or 67%.
  - Anisotropic texture filtering (up to 16x) and 4x MSAA.

## 🚀 Performance

Tested on a Nintendo Switch OLED at stock clocks. **No overclocking required.**

- **Original preset (default): 30 FPS** at native 1080p docked and 720p handheld, with original graphical quality.
- **Enhanced preset:** mostly 30 FPS, with drops to 20–25 FPS in more demanding areas.
- **60 FPS limit:** optional. It may not hold 60 FPS, and 60 FPS is not a performance target.

Enhanced, the 60 FPS limit and the higher individual settings may reduce performance. Original is the recommended
setting.

## 📝 Known issues

- Some loading cards show faint traces where the original keyboard prompts were replaced.
- Render distance above 100% adds only a little, because the game's fog hides distant objects.
- Russian is not supported yet (the game's fonts have no Cyrillic characters).

More: [`docs/known-issues.md`](docs/known-issues.md).

## 📋 Changelog

See [`docs/CHANGELOG.md`](docs/CHANGELOG.md). Latest: **0.92.0**, with the Graphics and Language options and a web installer.

## 🔧 Building from source

The Switch build needs devkitPro (devkitA64, libnx, `switch-cmake`, `switch-sdl2`, `switch-mesa`, `switch-glad`):

```sh
cmake -S nx -B build-switch-final -G 'Unix Makefiles' -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release -DBNX_FINAL=ON
make -C build-switch-final Barnyard-NX_nro
```

Details: [`docs/building.md`](docs/building.md). The installer site is in [`web/`](web/README.md).

This repository holds source code only. Some files from upstream OpenBarnyard are left out:
- prebuilt third-party binaries: the Bink, FMOD and DirectX redistributables and libraries, and the Windows developer tools;
- the DirectX 8.1 and Bink SDKs;
- the BYWinterMod content;
- the decompilation progress data.

The Windows PC reference build needs these from [OpenBarnyard](https://github.com/InfiniteC0re/OpenBarnyard). The Switch
build does not.

## 🗺️ Roadmap

- Native deko3d renderer (planned, not started).

## ❤️ Credits

- **Barnyard** (2006) by Blue Tongue Entertainment, published by THQ. The TOSHI engine is owned by THQ Nordic.
- **[OpenBarnyard](https://github.com/InfiniteC0re/OpenBarnyard)** decompilation by InfiniteC0re, AdventureT and contributors:
  the foundation of this port, including its portable FMOD and Bink implementations.
- **Switch button glyphs:** [Kenney](https://kenney.nl) Input Prompts (CC0).
- **Homebrew tools:** devkitPro, libnx, SDL2 and Mesa for Switch, and the Switch homebrew community.
- The installer website takes ideas from Chansey's installer for its Switch ports. It shares no code with it.
- **Nintendo Switch port:** JohnJames.

## 📜 License

Barnyard-NX keeps the OpenBarnyard license ([`License.md`](License.md)): **non-commercial use only**, credit to the
original developers and decompilation authors, and no distribution of game assets. Third-party components keep their own
licenses. The installer website (`web/`) is MIT licensed.

The upstream OpenBarnyard README is kept in [`docs/OpenBarnyard-README.md`](docs/OpenBarnyard-README.md).
