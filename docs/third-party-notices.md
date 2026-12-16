# Barnyard-NX third-party notices

The Switch build links these libraries. Their notices apply alongside the Barnyard-NX and OpenBarnyard license.

- **deko3d 0.5.0** by fincs and contributors, zlib. [License text](third-party/deko3d-zlib.txt) · [Upstream](https://github.com/devkitPro/deko3d/tree/v0.5.0)
- **libnx 4.12.0** by the libnx authors, ISC. [License text](third-party/libnx-ISC.md) · [Upstream](https://github.com/switchbrew/libnx/tree/v4.12.0)
- **SDL 2.28.5** by Sam Lantinga and contributors, zlib. [License text](third-party/SDL2-zlib.txt) · [Upstream](https://github.com/libsdl-org/SDL/tree/release-2.28.5)
- **Kenney Input Prompts** (CC0) supplies the Switch glyphs. [Upstream](https://kenney.nl/assets/input-prompts)

The native backend draws on JohnJames's WOTW-NX renderer for resource pools, frame uploads, presentation and tiled textures.
Plume's deko3d backend informed ZCull, multisampling and resolve handling. [Plume MIT notice](third-party/plume-MIT.txt) · [Upstream](https://github.com/renderbag/plume)

The renderer assessment credits independently implemented techniques and measurements from Chansey's Switch ports,
LM-NX, SwitchWakerHD and Thorhax's deko3d case study. The development build compiles shaders offline with devkitPro's
uam. [Barnyard-NX source and renderer assessment](https://github.com/JohnJames29/Barnyard-NX) · [uam](https://github.com/devkitPro/uam)
