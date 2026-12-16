# Building

## PC reference (Windows x86)

```powershell
cd "D:\Switch Ports\Barnyard\Barnyard-NX"
.\Vendor\premake\premake5.exe vs2026 --arch=x86 --renderer=DX8   # or --renderer=GL
& "C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" OpenBarnyard\OpenBarnyard.vcxproj /p:Configuration=Release /p:Platform=Win32 "/p:SolutionDir=D:/Switch Ports/Barnyard/Barnyard-NX/" /m
```

Notes: `msbuild OpenBarnyard.slnx /t:OpenBarnyard` fails (MSB4057) — build the vcxproj. `SolutionDir` must end with `/`.
Output: `bin\Release_Win32_x86_<DX8|GL>\OpenBarnyard\`. Run with cwd containing `Data\` (copy of game `Data`). Saves: `<exe dir>\Save`.
Runtime dirs used: `D:\Switch Ports\Barnyard\runtime\pc-dx8`, `...\runtime\pc-gl` (copies; original `Game\` untouched).

## Switch

Requires devkitPro (`devkitA64`, `libnx`, `switch-cmake`, `switch-sdl2`, `deko3d`). To regenerate the bundled
shader binaries, also install `uam`. The optional `-DBNX_RENDERER=gl` reference build needs `switch-mesa` and `switch-glad`.
Build from the devkitPro MSYS shell (`C:\devkitPro\msys2\usr\bin\bash.exe -lc "..."`):

```sh
cd '/d/Switch Ports/Barnyard/Barnyard-NX'
cmake -S nx -B build-switch -G 'Unix Makefiles' -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release -DBNX_FINAL=OFF
make -C build-switch -j12 Barnyard-NX_nro
```

Output: `build-switch/Barnyard-NX.nro` and `build-switch/Barnyard-NX.elf` (symbols).

### Development and release builds

Two configurations are kept in separate build directories:

| Build | Directory | Configure flag | Contents |
|---|---|---|---|
| Development | `build-switch` | `-DBNX_FINAL=OFF -DBNX_DEV_ROOT=sdmc:/switch/Barnyard-NX-dev` | PrimeDebug, console commands and optional benchmark tools. Writes user data and logs to the specified development folder. |
| Release | `build-switch-final` | `-DBNX_FINAL=ON` | Defines `TOSHI_FINAL`. Keeps startup, warning, error and fatal logging. Disables the developer menu, automated play and runtime benchmark options. |

```sh
cmake -S nx -B build-switch-final -G 'Unix Makefiles' -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake -DCMAKE_BUILD_TYPE=Release -DBNX_FINAL=ON
make -C build-switch-final -j12 Barnyard-NX_nro
```

The two configurations use the same sources and read the same base PC `Data` folder. A separate development write root
keeps its saves and settings separate from the public installation. Saves use the original PC format. Keep the ELF from
the same build to symbolize crash reports.
`OpenBarnyard/Source/APooledStrings.cpp` is generated from `APooledStrings.txt` by the PC build (`DevTools/PooledStrings/PooledStrings.exe`, from upstream OpenBarnyard). The generated file is committed so the Switch build works without the PC build; regenerate it when `APooledStrings.txt` changes.

Diagnostic configurations (separate build dirs):
- `-DBNX_DIAG=ON`: keeps `-fpermissive` warnings (pointer truncations on LP64).
- `-DBNX_LAYOUT_DIAG=ON`: enables every `TSTATICASSERT` of the game, to find structures whose layout differs on LP64.
