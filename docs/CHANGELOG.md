# Barnyard-NX changelog

## 0.92.0 (2026-12-12)

### New

- **Options > Graphics** (title screen and pause menu, original menu style, all seven languages):
  - Frame rate limit: 30 FPS (default) or 60 FPS. Applies at once.
  - FPS counter: off (default) or on, shown at the top of the screen.
  - Render distance: 75, 100 (default), 125 or 150%. Applies when a world is loaded; the in-game menu says so.
  - Grass detail: High (default) or Low. Applies when a world is loaded.
  - Internal resolution: 100 (default), 83 or 67% of the native size (1080p/900p/720p docked,
    720p/600p/480p handheld). The 3D scene is scaled up; menus and HUD stay native. Follows docking.
  - Texture filtering: off (default), 2x, 4x, 8x or 16x anisotropic.
  - Anti-aliasing: off (default) or 4x MSAA.
  - Presets: Performance, Original (default), Enhanced, Custom; Restore Defaults.
  - Settings are saved in `sdmc:/switch/Barnyard-NX/graphics.ini`. Save files are unchanged.
- **Options > Language** (title screen only): English (UK), English (US), Nederlands, Deutsch, Italiano,
  Español and Français, as found in the installed game data. Saved with the options. Hidden in the pause menu,
  because minigames release their localised textures by the current language's name.

### Fixes

- German, Spanish and French no longer hang at the first cutscene on PC data, which has only English voices:
  missing localised voice streams, voice banks and the attract movie fall back to the English files.
- The coin trail timer counted down a fixed 1/30 s per update. It now counts down the frame time (at most 1/30 s),
  so it lasts the same at 30 and 60 FPS and is unchanged at 30 FPS.

### Unchanged

- Defaults: Original graphics, 30 FPS, native 1080p docked and 720p handheld.
- Release logging, developer menu disabled, legal notice, BNX icon, publisher JohnJames.
- All v0.90.1 fixes: black loading-card tile, property decoding, Switch prompts and loading cards.
- Save format.

### Performance

- Tested on a Switch OLED at stock clocks: everything tested works well with the defaults. Enhanced runs mostly at
  30 FPS with drops to 20-25 FPS in demanding areas. Enhanced and the 60 FPS limit are optional and may reduce
  performance.

### Not included

- Russian: deferred, see `docs/russian-localization.md`. The shipped fonts have no Cyrillic glyphs, and no
  Russian PC files were available.
- 2x MSAA: Ryujinx draws it in half of the screen, so it could not be verified.

## 0.90.1 (private test builds, 2026-12-08 to 2026-12-12)

- Black 256x256 tile on loading cards fixed: a new card is loaded before the old one is released.
- Button mapping audited against the runtime input bindings; no mismatches.
- Switch button glyphs (Kenney) on loading cards, minigame instructions and the HUD, in every language;
  loading-card glyphs aligned with their captions.
- Property decoding fix (by Codex).
- Lightweight release logging to `sdmc:/switch/Barnyard-NX/Barnyard-NX.log` (startup, warnings, errors).
- Legal notice splash at startup, before the original intros.
- Original BNX icon.

## 0.90.0 (2026-12-07)

- First release: native ARM64 Switch port based on OpenBarnyard, OpenGL renderer, Switch controls and prompts,
  saving and loading, automatic docked/handheld resolution, 30 FPS target at stock clocks.
