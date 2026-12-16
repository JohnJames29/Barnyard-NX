# ARM64 / LP64 notes

Target: AArch64, LP64 (`void*`=8, `long`=8, `wchar_t`=4 under GCC). Original: x86 ILP32, MSVC (`long`=4, `wchar_t`=2).

## Audit summary (upstream 4026cbb)

| Hazard | Finding | Resolution |
|---|---|---|
| TRB pointer slots | All `.trb/.ttl/.tkl` data contains 4-byte pointers patched by RELC (`TTRB::ProcessForm`). Structs cast directly onto section memory. | `TPtr32<T>` fields + 32-bit offsets from a pointer base (below). |
| `TSIZE`/`size_t` in TRB structs | e.g. `PBPropertyValueArray::m_iSize` | `TUINT32` in TRB layouts. |
| Win32 typedefs | WASM compat uses `DWORD = unsigned long` (8 B on LP64) | Switch `TTypes_Switch.h` uses `uint32_t`/`int32_t`. |
| `wchar_t` | `TWCHAR = wchar_t`; locale strings in TRB are UTF-16 | `-fshort-wchar` (as WASM), no libc wide functions (`-fno-builtin-wcslen`, Toshi string helpers). |
| Inline asm | only `dlmalloc.cpp` (guarded), `AModHooks.h` (mods, excluded) | none needed |
| SSE | `T2AtomicMutex.cpp` (`_mm_pause`), DX8 shaders | `yield`/portable; DX8 not built |
| Calling conventions | 313 `__thiscall/__stdcall/...` uses | defined empty on GCC |
| Hardcoded addresses | only in comments / mod SDK | n/a |
| Layout asserts | 648 `TSTATICASSERT(sizeof...)` | runtime classes differ on LP64 (disabled like WASM); TRB layouts get always-on `TTRB_LAYOUT_ASSERT`. |

## TRB pointer scheme

- `TPtr32<T>` stores `uint32` offset from global `g_uiTPtr32Base`; 0 = null.
- On 32-bit builds `TPtr32<T>` is an alias of `T*` (PC reference binary unchanged).
- RELC: `*(u32*)(sec1+off) += u32(sec2 - base)`.
- Base = start of the Toshi heap arena - 16 (`TMemory::Initialise` calls `TPtr32_SetBase`). Everything the game allocates with `new`/`TMalloc` (TRB sections included) lies in the window. The executable image and newlib's heap are **not** in it on the Switch (the address space is randomised and 39 bits wide), so storing a pointer to a global, a string literal or a malloc'd object in a `TPtr32` field is a bug. `TPtr32_Encode` checks every store and calls `TPtr32_OutOfRange`, which logs the pointer and stops the game, so such cases show up the first time they run.
- `TPtr32_Get(p)` gives the raw pointer on both kinds of builds; `TREINTERPRETCAST` unwraps `TPtr32` on 64-bit builds; `static_cast<U*>` works on `TPtr32<void>`.
- Arrays of pointers that code allocates for a TRB field are `TPtr32<T>[]` (e.g. `ATerrainVIS::m_ppHighBlocks`), locals that walk them are `TPtr32<T>*` (same as `T**` on 32-bit builds).

## Converted structures

Conversion tool: `nx/tools/tptr32_convert.py <file> <Struct...>` (pointer members of the named structs to `TPtr32`, `TSIZE` to `TUINT32`; skips functions, statics and initialised members).

- Toshi: `TTRB::SecInfo` (HDRX), `PBProperties` family, `T2GUIFontDef`, `T2GUITextureSection(+Manager::TRBHeader)`, `PLexerTRB::TRBMainHeader`, `T2Locale::LocaleStrings`, `TKeyframeLibrary::TRBHeader`, `TKeyframeLibraryInstance`, `TSkeleton`, `TSkeletonSequence(Bone)`, `TTMDBase::Collision*`, `TTMDWin::SubMesh/TRBMeshLODHeader`.
- `TSkeleton` keeps a function pointer in a 4-byte slot of the TRB data: on 64-bit builds the slot keeps `QUATINTERP_Resolved | type` and `GetQInterpFn()` maps it to the function.
- OPCODE: no-leaf tree nodes keep child links in `udword`s, also in the TRB `CollisionTree`; `OPC_P2U`/`OPC_U2P` encode/decode them, `mNodes` is a `TPtr32`.
- Game: materials (`AMaterialLibrary::TTL`, `AModelLoader` lists), terrain (`ATerrainVIS`, `ATerrainSection`, `ModelNode`, locators), world cells (`AWorld.h`), particles (`AParticleSystem.h` libraries/settings/keyframes), sound breakpoints, interior networks, NPC schedules, skin lights, regrowth, splines, milk, VO sets, and the mini-game data tables (cooking, gopher shop, barn, whack-a-racc, veggie patch, chicken coop, chasing chicks, golf, mud jump).

## Runtime bug classes found in Ryujinx

| Class | Example | Fix |
|---|---|---|
| Raw pointer in a TRB struct | `AParticleEmitterKeyframeData::pSettings`, `AInteriorArea` name union, `SequenceEvent` strings | `TPtr32` (+ `TTRB_LAYOUT_ASSERT`) |
| Array of TRB pointers read as `T*` | glow/double-sided material lists, game-time FX settings, regrowth names | `CastSymbol<TPtr32<T>>`, `TPtr32<T>*` locals |
| Function pointer written into TRB data | particle init/affector/keyframe callbacks | `TFuncPtr32<F>`: 32-bit offset from `TFuncPtr32_Anchor()` |
| Custom relocator writing 8 bytes | `ASSeq::RelocateStrings/Pointers` | write `TPtr32_Encode` into the 4-byte slot |
| Lexer token values | `PLexerTRB` string tokens | `SetTokenValue` decodes the offset |
| `TPtr32` passed to `printf` `%s` | `TUtil::Log` in the save-slot code | `TPRINTF_FORMAT` + `-Wformat` in `BNX_DIAG`, `TPtr32_Get` |
| Hard-coded 32-bit object sizes | `T2ObjectPool<AQuestInstance, 1, 64>` | slot = max(size, `sizeof(T)`) aligned |
| Struct aliasing a container | `AKinematicsObstructionLists::List` over `T2Vector` | `alignas(T)` element buffer in `T2Vector` |
| LP64 heap footer | `TMemory` block footer and rounding | `TMEMORY_ROUNDUP` 8, `MemBlockFooter` sized like `MemNode` |
| Pointer-size alignment of TRB data | `CellSphereTreeLeafNode::End()` aligned to `sizeof(void*)` (terrain holes) | align to the data's 4 bytes |
| Runtime fields by 32-bit byte offset | Cow Tipping HUD, ammo, cow, projectile and enemy fields; `ACollisionObjectBox` model transform | named field accesses |
| Owner found from a member by a 32-bit offset | `ADartFireHudElement::Canvas` used `this - 0x14` (Darts crash) | `offsetof( ADartFireHudElement, m_oCanvas )` |
| Runtime array aligned for 4-byte data | `TSkeleton` animations after an odd bone count | aligned for `TAnimation` |

## Diagnostics

`TSTATICASSERT` is compiled out in game code. Layouts that are copied or saved
as raw bytes use `static_assert` (Cow Tipping tuning blocks, high score
records).

Reading 32-bit TRB event data at raw byte offsets is fine; offsets into
runtime C++ objects are not. A search on 2026-12-13 found no other
owner-from-member offsets, and the remaining fixed-size raw copies (high
scores, Cow Tipping tuning, Whack-a-Racc levels) only cover 4-byte fields.

`-DBNX_DIAG=ON` keeps the `-fpermissive` diagnostics (pointer truncations) that the normal build hides with `-w`.

## Diagnostic results (2026-12-07)

- `BNX_DIAG`: no pointer truncation left. Fixed: TPString8Pool, OPCODE sweep-and-prune remap, particle colour/size keys (`AParticleKeyframe_ToDword/FromDword`), `GetAreaInNetwork` (`TINTPTR`), CowTipping helpers (`CT_WORD` = `intptr_t` for the decompiled "TINT" words that carry pointers, also to stack objects). Interaction HUD input map, rumble handles and shadow callbacks only keep the low 32 bits of heap pointers that are never turned back into pointers (explicit casts).
- `BNX_LAYOUT_DIAG`: every TRB-mapped structure with a `TSTATICASSERT` has its 32-bit size. The ~500 remaining failures are runtime classes (vtables, pointers), expected on LP64.
- `tptr32_convert.py` first skipped members whose comment held `(` or `=`; fixed, all conversions re-run (caught `AGopherShopPrice::szModel`, `AChickenCoopDefenderGameData::szCounterIcon` and others).

