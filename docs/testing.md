# Testing

## PC reference

- `runtime\pc-dx8\OpenBarnyard.exe` (DX8, x86 Release) and `runtime\pc-gl\OpenBarnyard.exe` (GL, x86 Release), each next to a copy of the original `Data`.
- DX8 verified by hand: title, main menu, new game slot, chapter card, intro cutscene with subtitles, cow/skin creation, gameplay, movement, camera, NPC chat prompt. Reference screenshot outside Git: `reference\screenshots\pc-dx8-gameplay-miles.jpg`.

## Switch

- Build checks: normal build, `-DBNX_DIAG=ON` (pointer truncation diagnostics), `-DBNX_LAYOUT_DIAG=ON` (every `TSTATICASSERT` of the game, finds LP64 layout differences).
- Runtime (emulator): Ryujinx 1.4.0 portable, `tools\ryujinx-1.4.0\publish`. SD root `portable\sdcard\switch\Barnyard-NX\` holds the NRO, a real copy of `Data` (Ryujinx does not follow junctions) and `Save`. Game log: `Barnyard-NX.log` there; guest crashes: `portable\Logs\*.log` (read after the last `Loading content`), symbolise with `aarch64-none-elf-addr2line -f -C -i -e build-switch/Barnyard-NX.elf <offsets>`.
- Keyboard: A=Z, B=X, X=C, Y=V, Plus='=', left stick WASD, right stick IJKL, D-pad arrows. Hold keys ~0.3 s; taps are often missed during loads.
- Debug menu (dev builds): Minus ('-') opens and closes it, D-pad moves, A selects, B goes back. Quests > Save game saves the current game; Quests > Current lists the active quests.
- Audio check: sample the Windows default output with `IAudioMeterInformation` (a short PowerShell script) while the game runs; a peak above 0 confirms sound reaches the host.
- PC save files are compatible: copy `Save\savedata.by` between `runtime\pc-dx8\Save` and the SD `Save` folder to compare the same game state.
- Emulator FPS is not a performance measurement for the console.
- Physical Switch: only with the user's approval.
