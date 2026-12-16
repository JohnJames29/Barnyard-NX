#!/usr/bin/env python3
"""Make the console benchmark kit for a deko3d development build.

The kit is a folder to copy to the SD card as sdmc:/switch/Barnyard-NX-dev/. The build must be configured with
-DBNX_DEV_ROOT=sdmc:/switch/Barnyard-NX-dev: it then reads the game's data from the installed release
(sdmc:/switch/Barnyard-NX/Data) and writes its saves, log, settings and benchmark files only to its own folder, so the
release's saves and settings are never touched.

    python tools/make_bench_kit.py BUILD_DIR OUT_DIR

OUT_DIR gets:
    Barnyard-NX-dev/Barnyard-NX.nro    the development build ("Barnyard-NX (dev)" in the homebrew menu)
    Barnyard-NX-dev/graphics.ini       the full Enhanced preset at native resolution, 60 FPS limit
    Barnyard-NX-dev/deko3d.ini         the first variant (base)
    variants/<name>.ini                every deko3d.ini of the session, in order
    RUNBOOK.txt                        the steps
Nothing here is game data.
"""
import os
import shutil
import sys

ENHANCED = """framerate=60
fpscounter=1
renderdistance=150
grass=1
resolution=100
anisotropy=16
msaa=4
"""

BASE = ["bench=1", "autobench=bike,5", "gputimers=1", "clocks=1"]

# (name, extra lines): each a separate run of the Whole World Bike Race. The first console run (2026-12-14) was
# GPU-bound (GPU frame 14.6 ms average, 20.7 ms p95; CPU recording 6.2 ms), so these compare GPU-side choices
VARIANTS = [
    ("01-base", []),
    ("02-base-repeat", []),
    ("03-deferclear0", ["deferclear=0"]),
    ("04-shaderresolve1", ["shaderresolve=1"]),
    ("05-grassfronttoback0", ["grassfronttoback=0"]),
    ("06-grassinstancing0", ["grassinstancing=0"]),
    ("07-tiledcache1", ["tiledcache=1"]),
    ("08-earlyalpha1", ["earlyalpha=1"]),
    ("09-zcull0", ["zcull=0"]),
    ("10-colourcompression0", ["colourcompression=0"]),
    ("11-depthcompression0", ["depthcompression=0"]),
    ("12-shaderresolve1-colourcompression0", ["shaderresolve=1", "colourcompression=0"]),
    ("13-skydefer0", ["skydefer=0"]),
]

RUNBOOK = """Barnyard-NX deko3d console benchmark (development build)

Safety
- The development build reads the game's data from sdmc:/switch/Barnyard-NX/Data and writes ONLY to
  sdmc:/switch/Barnyard-NX-dev/. Do not copy anything into sdmc:/switch/Barnyard-NX/; the release's NRO, saves
  (Save/savedata.by) and settings stay as they are. Before and after the session, record the sha256 of
  sdmc:/switch/Barnyard-NX/Save/savedata.by; they must match.
- Stock clocks: no sys-clk profile or overclock for the title. Every [clocks] line must read CPU 1020 MHz,
  GPU 768 MHz docked (memory 1600 MHz). A run with other clocks does not count.

Setup
0. The release must be installed: the game's data at sdmc:/switch/Barnyard-NX/Data (the development build has
   no data of its own and reads it from there, read-only).
1. Docked, TV output 1080p.
2. Copy Barnyard-NX-dev/ to sdmc:/switch/Barnyard-NX-dev/.

Each variant (in the order of variants/)
1. Copy variants/<name>.ini to sdmc:/switch/Barnyard-NX-dev/deko3d.ini.
2. Start "Barnyard-NX (dev)" from the homebrew menu (title override, full memory). autobench starts the Whole
   World Bike Race. Press A at the minigame screen and again to start the race; ride (hold A) for about 3 minutes,
   the same route each time (runs are compared with each other, so keep them alike).
3. Close the game from the HOME menu.
4. Copy back Barnyard-NX.log and deko3d-bench.csv from sdmc:/switch/Barnyard-NX-dev/ into a folder named after the
   variant, then delete them on the card before the next variant.
5. For 04-shaderresolve1, 12-shaderresolve1-colourcompression0 and 07-tiledcache1, also look for corruption
   (flickering blocks, wrong colours, jagged or blurred edges compared with 01-base) and note it.

Report (on the PC)
    python tools/dk_bench_report.py runs/01-base
    python tools/dk_bench_report.py runs/01-base runs/13-skydefer0       (A/B)
A change counts only when it is larger than the difference between 01-base and 02-base-repeat.
"""


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    build, out = sys.argv[1], sys.argv[2]
    nro = os.path.join(build, "Barnyard-NX.nro")
    cache = open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8").read()
    if "BNX_DEV_ROOT:STRING=sdmc:/switch/Barnyard-NX-dev" not in cache:
        sys.exit("%s is not configured with -DBNX_DEV_ROOT=sdmc:/switch/Barnyard-NX-dev: it would write to the release's folder" % build)
    if "BNX_RENDERER:STRING=deko3d" not in cache:
        sys.exit("%s is not a deko3d build" % build)

    root = os.path.join(out, "Barnyard-NX-dev")
    os.makedirs(root, exist_ok=True)
    os.makedirs(os.path.join(out, "variants"), exist_ok=True)
    shutil.copy2(nro, os.path.join(root, "Barnyard-NX.nro"))
    open(os.path.join(root, "graphics.ini"), "w", newline="\n").write(ENHANCED)
    for name, extra in VARIANTS:
        open(os.path.join(out, "variants", name + ".ini"), "w", newline="\n").write("\n".join(BASE + extra) + "\n")
    shutil.copy2(os.path.join(out, "variants", VARIANTS[0][0] + ".ini"), os.path.join(root, "deko3d.ini"))
    open(os.path.join(out, "RUNBOOK.txt"), "w", newline="\n").write(RUNBOOK)
    print("%s: kit for %d variants" % (out, len(VARIANTS)))


if __name__ == "__main__":
    main()
