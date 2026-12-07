# 🐄 Barnyard-NX

**Unofficial Nintendo Switch homebrew port of Barnyard (2006)**, featuring **30 FPS gameplay, native 1080p docked and 720p handheld resolution, and Nintendo Switch controls!**

## ⚠️ Disclaimer

Barnyard-NX is an unofficial fan-made Nintendo Switch port and is not affiliated with, authorized by, or endorsed by Nintendo or the original game's rights holders.

All original game assets, characters, trademarks, and intellectual property belong to their respective owners.

Users must provide their own lawfully obtained original PC game files.

**BARNYARD-NX IS FREE AND NOT FOR SALE.**

## 🎮 Features

- Original Barnyard gameplay on Nintendo Switch.
- Native ARM64 execution based on OpenBarnyard.
- Nintendo Switch controller support.
- Switch-style button prompts.
- Original game graphics, music, dialogue, and sound effects.
- Saving and loading game progress.
- Automatic resolution switching between docked and handheld modes.
- OpenGL rendering.

## 🚀 Performance

Barnyard-NX runs natively on Nintendo Switch using the OpenBarnyard decompilation and OpenGL renderer.

- **30 FPS** at native 720p handheld and 1080p docked.
- **No overclocking required!**
- Smooth gameplay with original graphical quality.
- Automatic docked and handheld resolution switching.

**Tested on a Nintendo Switch OLED at stock clocks, with no noticeable graphical issues during hardware testing.**

## 📥 Installation

**You must provide your own original Windows PC game files of Barnyard (2006). Game assets are not included in this release.**

1. Download the latest Barnyard-NX release from the Releases page.
2. Extract the ZIP file.
3. Copy the `switch` folder to your Nintendo Switch microSD card.
4. Copy the `Data` folder from your original PC game installation into `/switch/Barnyard-NX/`.
5. Merge the folders, preserving the included replacement textures.
6. Open the Homebrew Menu by holding R while launching a game.
7. Launch Barnyard-NX.

### Folder Structure

```
switch/
└── Barnyard-NX/
    ├── Barnyard-NX.nro
    └── Data/
        └── Textures/
            └── Misc/
```

**Important:** 
\- Put in your game files inside the 'Data' folder.
\- Launch through title override, not the Album, to ensure sufficient memory is available.

## 🔄 Updating

1. Download the latest Barnyard-NX release.
2. Extract the ZIP file.
3. Copy the updated files to your existing installation.

**Important:** Preserve your original game files and save progress when updating.

## 🔧 Building from Source

The source code, dependencies, and build instructions are available with the release.

Refer to `docs/building.md` for detailed compilation instructions.

## 📝 Known Issues

- Some original keyboard or controller prompts may remain.

## ❤️ Credits

This project uses [OpenBarnyard](https://github.com/InfiniteC0re/OpenBarnyard) as the foundation for the Nintendo Switch version.

Full credit for the original decompilation goes to the OpenBarnyard developers and contributors.

Special thanks to the Nintendo Switch homebrew community and everyone who contributed to the tools and resources that made this project possible.

## 📜 License

Barnyard-NX retains the original OpenBarnyard non-commercial licensing terms and applicable third-party licenses.

---

**Enjoy Barnyard on Nintendo Switch! 🐄🐷**
