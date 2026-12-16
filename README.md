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
decompilation, with native deko3d rendering at 1080p docked and 720p handheld, Nintendo Switch controls, and adjustable
graphics settings.

## 📥 Install with the web installer

**➡️ [Barnyard-NX Installer](https://johnjames29.github.io/Barnyard-NX/)**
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
part of a package, so updating from v0.92.0 keeps them.

## 🎮 Features

- Original Barnyard gameplay, graphics, music, dialogue and sound effects.
- Native ARM64 execution and native deko3d rendering.
- Nintendo Switch controls and Switch button prompts throughout the game.
- Saving and loading, compatible with existing saves.
- Automatic switching between 1080p docked and 720p handheld.
- Seven selectable languages, depending on your installed game files: English (UK), English (US), Nederlands, Deutsch,
  Italiano, Español and Français.
- Graphics settings menu:
  - Performance, Original, Enhanced and Custom presets.
  - Selectable 30 FPS and 60 FPS limits.
  - Optional FPS counter.
  - Adjustable render distance up to 150%, high grass detail and internal resolution.
  - Anisotropic filtering up to 16x and 4x MSAA.

## 🚀 Performance

**Stable 60 FPS in both docked and handheld modes at stock clocks, including the Enhanced graphics preset. No overclocking required.**

Tested on Nintendo Switch OLED. Choose **Options → Graphics → Frame Rate Limit → 60 FPS** to enable native 60 FPS gameplay.
The 30 FPS setting remains available, and existing installations keep their chosen limit.

## 📋 Changelog

See [`docs/CHANGELOG.md`](docs/CHANGELOG.md). **v1.0.0** adds native deko3d rendering, more responsive controls, smoother
frame pacing, improved audio streaming and terrain fixes.

## 🔧 Building from source

The Switch build needs devkitPro (devkitA64, libnx, `switch-cmake`, `switch-sdl2` and `deko3d`).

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

## ❤️ Credits

- **Barnyard** (2006) by Blue Tongue Entertainment, published by THQ. The TOSHI engine is owned by THQ Nordic.
- **[OpenBarnyard](https://github.com/InfiniteC0re/OpenBarnyard)** decompilation by InfiniteC0re, AdventureT and contributors:
  the foundation of this port, including its portable FMOD and Bink implementations.
- **Switch button glyphs:** [Kenney](https://kenney.nl) Input Prompts (CC0).
- **Homebrew tools:** devkitPro, libnx, SDL2, deko3d and uam. See the [third-party notices](docs/third-party-notices.md)
  for renderer references and attribution.
- **ChanseyIsTheBest** provided valuable technical references for rendering, performance optimization and frame pacing.
  [Renut Ultimate Base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) · [Switch porting documentation](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base/tree/main/docs)
- The installer website takes ideas from Chansey's installer for its Switch ports. It shares no code with it.
- **Nintendo Switch port:** JohnJames.

## 📜 License

Barnyard-NX keeps the OpenBarnyard license ([`License.md`](License.md)): **non-commercial use only**, credit to the
original developers and decompilation authors, and no distribution of game assets. Third-party components keep their own
licenses. The installer website (`web/`) is MIT licensed.

The upstream OpenBarnyard README is kept in [`docs/OpenBarnyard-README.md`](docs/OpenBarnyard-README.md).
