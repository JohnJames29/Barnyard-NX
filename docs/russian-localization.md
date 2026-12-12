# Russian localization (deferred)

Status: **not implemented.** Investigated on 2026-12-12 for v0.92.0 and deferred until the original Russian PC files can be inspected. Barnyard-NX will never bundle these files.

## What is known

- **The release.** Barnyard had a licensed Russian PC release titled «Рога и копыта». Public catalogue listings name Новый Диск as its publisher. None of the sources checked confirm 1C as the publisher.
- **Voice-over.** It is unclear whether the release has Russian voice-over. Public listings contradict each other: some list Russian voices, and one review says the text is translated but the voices are not.
- **No public file manifest.** No manifest or modding research was found that describes its files. OpenBarnyard has no references to a Russian build.
- **The engine supports eight languages.** The engine's language table (`ALocaleManager`) lists English, English UK, Japanese, German, Italian, Spanish, French and Dutch. There is no Russian entry and no Russian locale file name.
- **Text is UTF-16, so the string pipeline itself would carry Cyrillic.** Locale strings and the GUI text renderer use 16-bit characters.
- **The installed fonts have no Cyrillic glyphs.** The PC game ships two fonts, `Rekord18` and `Rekord26`, in `Data/GUI/fonts.trb` with `Data/Matlibs/gui_Fonts.ttl`.
  - Both cover characters 0x20 to 0xF20.
  - Both map all 26 Latin capitals but **none of the 64 basic Cyrillic letters** (U+0410 to U+044F).
  - This was measured with a temporary dev-build scan in Ryujinx (2026-12-12).
  - Russian text therefore needs the Russian edition's font data. It cannot be shown with the fonts the other editions ship.

## Why it is deferred

Each of the following questions depends on files that are not available, and guessing them would put unverified code into the release build:

- **Locale file.** Does the Russian text come in a new locale file (for example `rus.trb`), or does it replace an existing one such as `eng-uk.trb` in place? Which string encoding does it use?
- **Fonts.** Does the release ship its own `fonts.trb` and `gui_Fonts.ttl`? What layout, glyph range and texture size do they use, and do they still contain the Latin glyphs used by the Kenney prompt icons?
- **Localized textures.** Which `gui_Loc*` texture libraries, slideshow cards (`bkg_*`) and loading or instruction cards are translated? Which suffix do they use (the other languages use `DEU`, `ESL`, `FRE`, `ITA` and `NLD`)?
- **Subtitles and voices.** Do subtitles go in a `Data/Subs/<lang>` folder? Are Russian voices in a `Data/Sound/FSB/<dir>/` folder, or do they replace the English FSB files?
- **Attract movie.** Is there a Russian attract movie, and under which name?
- **Executable.** Was the executable changed? Language IDs, code pages and hard-coded file names would show up there.

## Files needed from a legally owned Russian PC copy

To finish the work, the following are needed from an installed Russian copy, for local inspection only. Nothing from them goes into Git or a release.

- `Data/Locale/*.trb`: all locale files.
- `Data/GUI/fonts.trb` and `Data/Matlibs/gui_Fonts.ttl`.
- `Data/Matlibs/gui_Loc*.ttl`: all of them.
- `Data/Subs/`: the whole folder.
- `Data/Sound/FSB/`: a listing of the folder, plus `SS.fsb` and `QuestVO.fsb` from any language subfolder.
- `Data/Movies/`: a listing of the folder.
- The game executable (`BYard.exe` or equivalent), for comparison with the English executable.
- A full file listing of the install with sizes, for example `dir /s` output.

## Planned design once the files are available

- **New language.** Add `Lang_Russian` after the existing eight languages, so the saved language values of current saves keep their meaning.
- **Options → Language.** List Russian only when its locale file *and* its Cyrillic fonts are installed, using the same file check as the other languages (`AFrontEndLanguageState::IsLanguageAvailable`).
- **Fonts.** Load the Russian font data only while Russian is selected, so the other seven languages keep their current fonts and prompt layout.
- **Voices.** Use the Russian voices when they are installed. Otherwise fall back to the English voices through the existing voice-stream and sound-bank fallbacks.
- **Loading and instruction cards.** Add Russian layouts to `ASwitchLoadingPromptLayouts.inc` once the Russian card textures are available, and check them with the prompt gallery QA build.
- **Testing in Ryujinx.** Check persistence, gameplay, text rendering and controller prompts, the same way as for German.
