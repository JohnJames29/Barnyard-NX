#!/usr/bin/env python3
"""Instruction and register census of the deko3d shaders.

Compiles every program and variant exactly as nx/tools/dk_shaders.py does, and reports per stage:

- GPRs: the register count uam writes into the DKSH program header. Maxwell runs at most 64 warps per SM, and the
  register file (64K 32-bit registers per SM) limits a stage to 65536 / (32 * GPRs rounded up to 8) warps, so
  above 32 GPRs a shader has fewer warps in flight to hide texture latency.
- Instructions: non-NOP instruction slots of uam's raw Maxwell output (every fourth 64-bit word is scheduling data).
- Texture fetches and discards (KIL) in the code. A fetch inside a branch is counted once.

Usage:  python nx/tools/dk_shader_census.py [uam path]
"""
import os
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dk_shaders as dk  # noqa: E402  (reads the uam path from sys.argv[1])

MAX_WARPS = 64
REGISTERS_PER_SM = 65536


def warps(gprs):
    allocated = max(8, (gprs + 7) // 8 * 8)
    return min(MAX_WARPS, REGISTERS_PER_SM // (32 * allocated))


def census(raw):
    instructions = texture = kills = 0
    for group in range(0, len(raw) - len(raw) % 32, 32):
        for slot in range(1, 4):
            word = struct.unpack_from("<Q", raw, group + slot * 8)[0]
            top = word >> 48
            if top & 0xFFF8 == 0x50B0 or word == 0:  # NOP or padding
                continue
            instructions += 1
            op = word >> 56
            if op in (0xC0, 0xC1, 0xC2, 0xC3, 0xC8, 0xC9) or 0xD8 <= op <= 0xDF:
                texture += 1
            if top & 0xFFF8 == 0xE330:  # KIL
                kills += 1
    return instructions, texture, kills


def compile_stage(tmp, tag, stage, src):
    glsl = os.path.join(tmp, "%s.%s.glsl" % (tag, stage))
    dksh = os.path.join(tmp, "%s.%s.dksh" % (tag, stage))
    raw = os.path.join(tmp, "%s.%s.raw" % (tag, stage))
    open(glsl, "w", encoding="utf-8", newline="\n").write(src)
    r = subprocess.run([dk.UAM, "-s", stage, "-o", dksh, "-r", raw, glsl], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("uam failed on %s %s:\n%s%s" % (tag, stage, r.stdout, r.stderr))
    data = open(dksh, "rb").read()
    programs_off = struct.unpack_from("<6I", data, 0)[4]
    gprs = struct.unpack_from("<I", data, programs_off + 8)[0]
    return (gprs,) + census(open(raw, "rb").read())


def main():
    print("%-48s %5s %5s %6s %4s %4s   %5s %5s %6s %4s %4s" % ("program", "vGPR", "warps", "instr", "tex", "", "fGPR", "warps", "instr", "tex", "kil"))
    with tempfile.TemporaryDirectory() as tmp:
        for prog, path, name in dk.SOURCES:
            body = dk.raw_string(path, name)
            for base in dk.VARIANTS.get(prog, [[]]):
                for alpha in (False, True):
                    defines = base + (["NO_ALPHA_TEST"] if alpha else [])
                    tag = ".".join([prog] + [d.lower() for d in defines])
                    vert = dk.stage_source(body, "vert", defines)
                    names = [m.group(5) for m in dk.VARYING.finditer(vert) if m.group(3) == "out"]
                    v = compile_stage(tmp, tag, "vert", dk.add_locations(vert, names))
                    f = compile_stage(tmp, tag, "frag", dk.add_locations(dk.stage_source(body, "frag", defines), names))
                    print("%-48s %5d %5d %6d %4d %4s   %5d %5d %6d %4d %4d" % (tag, v[0], warps(v[0]), v[1], v[2], "", f[0], warps(f[0]), f[1], f[2], f[3]))


if __name__ == "__main__":
    main()
