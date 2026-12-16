#!/usr/bin/env python3
"""Compile the GL renderer's GLSL programs to deko3d shader modules (DKSH) with uam.

The deko3d renderer draws with exactly the shaders of the GL renderer: the same text, so
the same lighting, fog, alpha test and skinning. This script reads them from the GL
sources, makes only the changes deko3d needs, and runs uam once per program, variant and
stage:

- "#version 460" instead of the GL/GLES version line.
- Explicit bindings: Constants = uniform buffer 0, ViewportConstants = 1, g_TextureN = N, g_aTextures[ N ] = N.
- Explicit varying locations, numbered by name in the vertex stage's order, so the
  separately compiled stages agree.

Output: nx/generated/dk_shaders.inc, included by Toshi/Source/Platform/DK. Each entry has
the FNV-1a hash of the program text (CompileProgram finds its program by it, so a stale
file fails loudly instead of drawing with old shaders), the defines CompileProgram is
called with, the std140 size of the Constants block and both DKSH modules.

Run it after changing any GL shader text (from a shell that has Python):
    python nx/tools/dk_shaders.py [uam path]
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
OUT = os.path.join(ROOT, "nx", "generated", "dk_shaders.inc")
UAM = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.environ.get("DEVKITPRO", "C:/devkitPro"), "tools", "bin", "uam")

SOURCES = [
    ("fixed", "Toshi/Source/Platform/GL/TRenderInterface_GL.cpp", "s_szFixedFunctionShader"),
    ("font", "Toshi/Source/Platform/GL/TGLFont.cpp", "s_szFontShader"),
    ("world", "OpenBarnyard/Source/Platform/GL/AWorldShader/AWorldShader_GL.cpp", "s_szWorldShader"),
    ("skin", "OpenBarnyard/Source/Platform/GL/ASkinShader/ASkinShader_GL.cpp", "s_szSkinShader"),
    ("grass", "OpenBarnyard/Source/Platform/GL/AGrassShader/AGrassShaderHAL_GL.cpp", "s_szGrassShader"),
    ("fx", "OpenBarnyard/Source/Platform/GL/AFXShader/AFXShader_GL.cpp", "s_szFXShader"),
    ("line", "OpenBarnyard/Source/Platform/GL/ALineShader/ALineShaderHAL_GL.cpp", "s_szLineShader"),
    # deko3d only: the MSAA resolve as a draw (TRenderInterface_DK.cpp)
    ("resolve", "Toshi/Source/Platform/DK/TRenderInterface_DK.cpp", "s_szResolveShader"),
]

# The defines CompileProgram is called with (see the *_GL.cpp files), in the callers' order.
VARIANTS = {"skin": [[], ["HD_LIGHTING"], ["INSTANCED"], ["HD_LIGHTING", "INSTANCED"], ["HD_LIGHTING", "EARLY_ALPHA"],
                     ["HD_LIGHTING", "INSTANCED", "EARLY_ALPHA"]],
            "grass": [[], ["INSTANCED"]]}


def raw_string(path, name):
    text = open(os.path.join(ROOT, path), encoding="utf-8").read()
    m = re.search(r"static const TCHAR %s\[\] = R\"\((.*?)\)\";" % re.escape(name), text, re.S)
    if not m:
        sys.exit("%s: %s not found" % (path, name))
    return m.group(1)


# The deko3d renderer's own copy: its AlphaTest reads the packing of its GetAlphaTestParams
COMMON = raw_string("Toshi/Source/Platform/DK/TRenderInterface_DK.cpp", "s_szShaderCommon")


def fnv1a64(text):
    h = 0xcbf29ce484222325
    for b in text.encode("utf-8"):
        h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h


def define_text(defines):
    return "".join("#define %s\n" % d for d in defines)


def add_bindings(src):
    src = re.sub(r"layout\(\s*std140\s*\)\s*uniform\s+Constants\b", "layout( std140, binding = 0 ) uniform Constants", src)
    src = re.sub(r"layout\(\s*std140\s*\)\s*uniform\s+ViewportConstants\b", "layout( std140, binding = 1 ) uniform ViewportConstants", src)
    src = re.sub(r"uniform\s+sampler2D\s+g_Texture(\d+)", lambda m: "layout( binding = %s ) uniform sampler2D g_Texture%s" % (m.group(1), m.group(1)), src)
    src = re.sub(r"uniform\s+sampler2D\s+g_aTextures\b", "layout( binding = 0 ) uniform sampler2D g_aTextures", src)
    return src


VARYING = re.compile(r"^(\s*)(flat\s+|noperspective\s+|smooth\s+)?(in|out)\s+(\w+)\s+(v_\w+)\s*;", re.M)


def add_locations(src, names):
    def repl(m):
        if m.group(5) not in names:
            return m.group(0)
        return "%slayout( location = %d ) %s%s %s %s;" % (m.group(1), names.index(m.group(5)), m.group(2) or "", m.group(3), m.group(4), m.group(5))
    return VARYING.sub(repl, src)


def stage_source(body, stage, defines):
    stage_define = "#define VERTEX_SHADER\n" if stage == "vert" else "#define FRAGMENT_SHADER\n"
    return "#version 460\n" + stage_define + define_text(defines) + add_bindings(COMMON + body)


def preprocess(src, defines):
    """The #ifdef/#ifndef/#else/#endif lines only, enough for the Constants block."""
    out, stack = [], []
    for line in src.split("\n"):
        s = line.strip()
        if s.startswith("#ifdef ") or s.startswith("#ifndef "):
            on = (s.split()[1] in defines) == s.startswith("#ifdef ")
            stack.append(on and all(stack))
            continue
        if s.startswith("#else"):
            parent = all(stack[:-1])
            stack[-1] = parent and not stack[-1]
            continue
        if s.startswith("#endif"):
            stack.pop()
            continue
        if all(stack):
            out.append(line)
    return "\n".join(out)


SIZES = {"vec4": 16, "ivec4": 16, "uvec4": 16, "mat4": 64}


def block_size(vertex_src, defines):
    text = preprocess(vertex_src, set(defines) | {"VERTEX_SHADER"})
    m = re.search(r"uniform\s+Constants\s*\{(.*?)\};", text, re.S)
    if not m:
        return 0
    size = 0
    for decl in re.finditer(r"(?:layout\s*\([^)]*\)\s*)?(\w+)\s+\w+\s*(?:\[\s*(\d+)\s*\])?\s*;", re.sub(r"//[^\n]*", "", m.group(1))):
        if decl.group(1) not in SIZES:
            sys.exit("unsupported Constants member type %s" % decl.group(1))
        size += SIZES[decl.group(1)] * int(decl.group(2) or 1)
    return size


def compile_stage(tmp, tag, stage, src):
    glsl = os.path.join(tmp, "%s.%s.glsl" % (tag, stage))
    dksh = os.path.join(tmp, "%s.%s.dksh" % (tag, stage))
    open(glsl, "w", encoding="utf-8", newline="\n").write(src)
    r = subprocess.run([UAM, "-s", stage, "-o", dksh, glsl], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("uam failed on %s %s:\n%s%s" % (tag, stage, r.stdout, r.stderr))
    return open(dksh, "rb").read()


def c_bytes(data):
    return ",".join(str(b) for b in data)


def main():
    entries, blobs = [], []
    with tempfile.TemporaryDirectory() as tmp:
        for prog, path, name in SOURCES:
            body = raw_string(path, name)
            source_hash = fnv1a64(body)
            for base in VARIANTS.get(prog, [[]]):
                for alpha in (False, True):
                    defines = base + (["NO_ALPHA_TEST"] if alpha else [])
                    tag = ".".join([prog] + [d.lower() for d in defines])
                    vert = stage_source(body, "vert", defines)
                    names = [m.group(5) for m in VARYING.finditer(vert) if m.group(3) == "out"]
                    vs = compile_stage(tmp, tag, "vert", add_locations(vert, names))
                    fs = compile_stage(tmp, tag, "frag", add_locations(stage_source(body, "frag", defines), names))
                    index = len(blobs)
                    blobs.append((tag, vs, fs))
                    entries.append((prog, source_hash, define_text(defines), block_size(vert, defines), index))
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", newline="\n") as f:
        f.write("// Generated by nx/tools/dk_shaders.py from the GL renderer's GLSL. Do not edit.\n")
        for tag, vs, fs in blobs:
            ident = tag.replace(".", "_")
            f.write("alignas( 256 ) static const unsigned char s_aDksh_%s_vert[] = { %s };\n" % (ident, c_bytes(vs)))
            f.write("alignas( 256 ) static const unsigned char s_aDksh_%s_frag[] = { %s };\n" % (ident, c_bytes(fs)))
        f.write("static const DKSHADERBLOB s_aDkShaders[] = {\n")
        for prog, source_hash, defines, size, index in entries:
            ident = blobs[index][0].replace(".", "_")
            f.write('\t{ "%s", 0x%016XULL, "%s", %d, s_aDksh_%s_vert, sizeof( s_aDksh_%s_vert ), s_aDksh_%s_frag, sizeof( s_aDksh_%s_frag ) },\n'
                    % (prog, source_hash, defines.replace("\n", "\\n"), size, ident, ident, ident, ident))
        f.write("};\n")
    print("%s: %d programs, %d bytes of DKSH" % (os.path.relpath(OUT, ROOT), len(entries), sum(len(v) + len(fr) for _, v, fr in blobs)))


if __name__ == "__main__":
    main()
