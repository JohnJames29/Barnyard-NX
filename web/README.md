# Barnyard-NX web installer

A static site (GitHub Pages) that builds the Barnyard-NX SD card package from the player's own PC game files. Everything
runs in the browser: files are read locally and nothing is uploaded. No game files are hosted here.

| File | Purpose |
|---|---|
| `index.html`, `style.css` | The page |
| `app.js` | Checks the selected game folder, builds the package, writes it to an SD card (Chromium) |
| `zip.js` | Uncompressed ZIP writer. The ZIP is a Blob of headers plus the selected `File` objects, so large packages are not held in memory |
| `manifest.json` | Version and the release files with their sizes and SHA-256 (generated) |
| `release/` | The NRO, the Switch glyph textures and license texts (generated) |
| `update-release.mjs` | Copies a release build into `release/` and rewrites `manifest.json` |

## Releasing a new version

1. Set `BNX_VERSION` in `nx/CMakeLists.txt` and build the release (`build-switch-final`).
2. From the repository root: `node web/update-release.mjs` (or pass the NRO's path).
3. Test locally: `python -m http.server -d web 8000`, open http://localhost:8000.
4. Commit and push. `.github/workflows/pages.yml` deploys `web/` to GitHub Pages.

## Game file checks

- **Errors** (no package): essential files missing (`lib_startup.trb`, `lib_frontend.trb`, `lib_maingame.trb`,
  `lib_mainfreeunits.trb`, `QuestLst.trb`, `GameTimeFXSettings.trb`), an empty essential folder, essential files in
  the wrong format, console-version (big-endian `TSFB`) data, or no supported language.
- **Warnings** (package allowed): other files in an unexpected format (modified or damaged), no movies, far fewer files
  than a complete installation, no `Locale/eng-uk.trb` (another locale is used in its place), several copies of the
  game data in the selection.
- Extra files, other file sizes and modded files are accepted as they are. No per-file hashes are required.
- Release files are checked against `manifest.json` (SHA-256) after download.

## Updates and saves

Packages contain only `Barnyard-NX.nro`, `Data/` and `licenses/`. `Save/` and `graphics.ini` are never written. In
**Write to SD card** mode, game files already on the card with the same size are skipped.

## License

The installer code (`index.html`, `style.css`, `app.js`, `zip.js`, `update-release.mjs`) is MIT licensed. The files
in `release/` are covered by the repository's `License.md` (non-commercial) and their own licenses.
