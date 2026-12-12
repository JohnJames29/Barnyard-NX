# Options > Graphics

Switch only (`TOSHI_SKU_SWITCH`). Opened from Options in the title screen and in the pause menu. Rows use the
original options style (label and a ◀ value ▶ selector, like Controls). A applies the changes and closes, B closes
without them, A on Restore Defaults sets the defaults and keeps the menu open.

## Storage

`sdmc:/switch/Barnyard-NX/graphics.ini` (`key=value`). Saves are not touched, so every save stays compatible. A
missing file, an unknown key or a value outside the menu's list keeps the default.

## Settings

| Setting | Values | Default | Applies | How |
|---|---|---|---|---|
| Frame rate limit | 30, 60 FPS | 30 | at once | Swap interval 2/1 (`Switch_SetSwapInterval`; SDL and the libnx native window) |
| FPS counter | Off, On | Off | at once | Frames presented over each half second, top centre, over menus |
| Render distance | 75, 100, 125, 150% | 100% | next world load | Scales the instance, grass (regrowth) and tree distances (`AOptions::GetRenderDistanceScale`) |
| Grass detail | High, Low | High | next world load | High: grass meshes; Low: grass drawn as a world mesh (`AOptions::IsHighDetailGrassEnabled`) |
| Internal resolution | 100, 83, 67% | 100% | at once | 3D scene drawn into an off-screen target at 1/1, 5/6 or 2/3 of the native size, then scaled up; the GUI stays native |
| Texture filtering | Off, 2x, 4x, 8x, 16x | Off | at once | Anisotropic filtering on every mipmapped sampler (limited to what the GPU reports) |
| Anti-aliasing | Off, 4x MSAA | Off | at once | Multisampled off-screen target, resolved before the GUI |

The resolution row shows the height it gives in the current mode (1080p/900p/720p docked, 720p/600p/480p handheld).
The off-screen target follows docking and undocking.

## Presets

The preset row sets every quality setting; the frame rate limit and the FPS counter are kept. Any other combination
shows Custom.

| Preset | Render distance | Grass | Resolution | Texture filtering | Anti-aliasing |
|---|---|---|---|---|---|
| Performance | 75% | Low | 83% | Off | Off |
| Original (default) | 100% | High | 100% | Off | Off |
| Enhanced | 150% | High | 100% | 16x | 4x MSAA |

## Timing at 60 FPS

The game updates with the frame time, so movement, physics, animation and audio keep their speed. Checked:
vehicle physics and the bike camera springs step at fixed rates from accumulated time; steering kinematics step at
1/30 s from accumulated time. One retail per-frame timer was found: the coin trail counted down 1/30 s per update,
so at 60 FPS it would have lasted half as long. It now counts down the frame time (at most 1/30 s), the same at 30
FPS. Purely visual per-frame effects (the honey meter refill, the character mesh draw order) run faster at 60, as
on the original PC game.

## Verification (Ryujinx, 2026-12-12)

- 60 FPS limit: Ryujinx reports 60 FPS in the menus and 44-60 in gameplay (emulator bound); back to 30 when set
  in the pause menu. The first try did not change the rate (SDL alone kept the EGL surface's interval); setting the
  native window's interval fixed it.
- Movement speed: the same 2 s walk from the same start covers the same distance at 30 and 60 FPS.
- FPS counter, persistence across restarts, Restore Defaults, cancel with B, wrapping navigation.
- Internal resolution: `Scene target: 853x480` handheld at 67%, resized to `1280x720` on docking; visibly softer.
- Anisotropic filtering: oblique textures (barn wall grain, trunks) sharper at 16x than off (native screenshots).
- 4x MSAA: stair-stepping on edges smoothed (native screenshots); alpha-tested foliage is not antialiased.
- Grass detail: tufted grass at High, flat grass at Low after a new game.
- Render distance above 100%: works (more distant detail at 150%), but the gain is small: fog ends at about
  150-160 units, so distances past about 150% only add objects hidden in fog. 150% is the maximum offered.
- All seven languages: labels fit (English UK/US, Dutch, German, Italian, Spanish, French).
- Release build boots with the defaults at 30 FPS.

## Switch hardware

Switch OLED, stock clocks (user test, 2026-12-12): v0.92.0 approved for release. Defaults and every other tested item work. The Enhanced preset runs mostly at 30 FPS with drops to 20-25 FPS in more demanding areas.
The defaults (Original preset, 30 FPS) are the supported configuration. Enhanced, the 60 FPS limit and the higher
individual settings are optional and may reduce performance; 60 FPS is not a target.
