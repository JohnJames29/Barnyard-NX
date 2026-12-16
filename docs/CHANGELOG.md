# Barnyard-NX changelog

## v1.0.0

**Stable 60 FPS in both docked and handheld modes at stock clocks, including the Enhanced graphics preset. No overclocking required.**

- Native deko3d renderer with significantly improved rendering performance at 1080p docked and 720p handheld.
- Improved frame pacing and controller responsiveness, with less stuttering during gameplay.
- Improved audio streaming and synchronization.
- Fixed missing terrain and optimized daytime and nighttime rendering.
- Improved stability across the campaign and minigames.
- The web installer supports fresh installations and upgrades from v0.92.0. Updates preserve existing saves and graphics settings.

## v0.92.0 (2026-12-12)

A major update introducing graphics customization, language selection, improved Nintendo Switch controls and a new
web installer.

### New

- **Graphics settings menu** (Options → Graphics, from the title screen and the pause menu):
  - Performance, Original, Enhanced and Custom presets, and Restore Defaults.
  - Selectable 30 FPS (default) and 60 FPS limits.
  - Optional FPS counter.
  - Adjustable render distance (75–150%), grass detail and internal resolution (100, 83 or 67%).
  - Anisotropic filtering up to 16x and 4x MSAA.
  - Settings are kept in `sdmc:/switch/Barnyard-NX/graphics.ini`, separate from your saves.
- **Seven selectable languages** (Options → Language, from the title screen), depending on your installed game files:
  English (UK), English (US), Nederlands, Deutsch, Italiano, Español and Français. Where the game files have no
  localised voices or attract movie, the English ones are used.
- **Web installer:** builds the installation from your own PC game files, locally in your browser. It accepts
  regional and modified PC copies and keeps your saves when updating.

### Improved

- Nintendo Switch button prompts throughout the game, including the HUD, menus and dialogue.
- 166 localized loading and instruction cards updated with Switch button prompts.
- Stability and error logging: problems are written to `sdmc:/switch/Barnyard-NX/Barnyard-NX.log`.
- Legal notice at startup and the Barnyard-NX icon.

### Fixed

- The campaign progression issue affecting the Pig's apple pie mission.

### Performance

Tested on Nintendo Switch OLED.

| Graphics preset | GPU clock | Performance |
|---|---|---|
| Original (30 FPS limit) | Stock | Stable 30 FPS |
| Original (60 FPS limit) | Stock | 40–52 FPS, occasionally 60 |
| Original | 537 MHz | Stable 60 FPS |
| Enhanced | Stock | Mostly 30 FPS, occasional drops to 20–25 FPS |
| Enhanced | 614 MHz | Stable 30 FPS |

CPU and RAM remained at stock frequencies during the GPU-only overclock tests.

Overclocking is optional. Original graphics at 30 FPS remains the recommended default.

Existing saves are compatible.

## v0.90.0 (2026-12-07)

First public release.

- Original Barnyard gameplay on Nintendo Switch, native ARM64, based on OpenBarnyard.
- OpenGL rendering at 30 FPS, native 1080p docked and 720p handheld, at stock clocks.
- Automatic switching between docked and handheld resolution.
- Nintendo Switch controller support and Switch-style button prompts.
- Original game graphics, music, dialogue and sound effects.
- Saving and loading game progress.
