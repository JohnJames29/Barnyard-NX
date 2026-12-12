# v0.92.0 hardware testing checklist

Stock clocks, no overclocking. Before starting, delete `sdmc:/switch/Barnyard-NX/graphics.ini` if it exists, so the
defaults are tested first. Send `sdmc:/switch/Barnyard-NX/Barnyard-NX.log` with any report.

## Defaults (most important)

- [ ] Boot: legal notice, intros, title screen. Log starts with `Barnyard-NX 0.92.0`.
- [ ] Options > Graphics shows Original, 30 FPS, Off, 100%, High, 1080p docked / 720p handheld, Off, Off.
- [ ] Docked 1080p: a long gameplay session holds a steady 30 FPS (turn the FPS counter on to read it, then off).
- [ ] Handheld 720p: same.
- [ ] Docking and undocking during gameplay and in menus: picture resizes, no crash.
- [ ] Sleep and resume, HOME menu and back.

## Previous fixes

- [ ] Loading cards: no black tiles over several loads.
- [ ] Button glyphs on loading cards, minigame instructions and HUD prompts match the buttons.
- [ ] New game, save, quit, load: progress is kept; old saves from 0.90.x load.

## Languages

- [ ] Options > Language lists seven languages; German applies at once and after a restart.
- [ ] German new game: first cutscene plays (German subtitles, English voices), no hang.
- [ ] Spanish and French: first cutscene plays.
- [ ] Back to English (UK).

## Graphics options (report FPS for each)

- [ ] 60 FPS limit: gameplay speed, animation, music and dialogue sync look normal; walk speed unchanged.
- [ ] 60 FPS: a minigame (e.g. Whack-a-Rac) and the coin trail timer run at normal speed.
- [ ] Back to 30 FPS: pacing is even again.
- [ ] FPS counter on and off.
- [ ] Render distance 150% (start or load a game after changing it): more distant detail, FPS docked and handheld.
- [ ] Render distance 75%: FPS.
- [ ] Grass detail Low (after a load): flatter grass, FPS.
- [ ] Internal resolution 83% and 67%: softer 3D, sharp menus/HUD, FPS; dock and undock with it set.
- [ ] Texture filtering 16x: sharper ground at a distance, FPS.
- [ ] Anti-aliasing 4x MSAA: smoother edges, FPS docked and handheld.
- [ ] Enhanced preset: FPS docked and handheld (may not hold 30; please report numbers).
- [ ] Performance preset: FPS.
- [ ] Restore Defaults, then confirm: back to Original / 30 FPS.
- [ ] Settings survive a restart; B leaves the menu without changing anything.
- [ ] Pause menu > Options > Graphics shows the note about render distance and grass detail.
