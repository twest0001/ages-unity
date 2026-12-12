#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Generate the HLSL twin of the sky GPU constant blocks.

  scripts/gen_sky_hlsl.py            write the generated .hlsl, then check layout
  scripts/gen_sky_hlsl.py --check    write nothing; exit 1 if stale, then check layout

Input:  native/systems/sky/include/ages/ages_sky.h (ages_sky_gpu_* structs and
        the integer AGES_SKY_* constants).
Output: Packages/com.twest.ages.sky/ShaderLibrary/Generated/ages_sky_constants.g.hlsl

The grammar is deliberately small: a GPU struct holds only ages_sky_f4 /
ages_sky_u4 / ages_sky_m4 fields, fixed arrays of them, or earlier GPU structs.
Anything else is an error. The one exception is ages_sky_gpu_fog_volume, a
structured-buffer record made of uint32_t[4] fields.

The cbuffer itself is flat: Unity cannot reflect a struct nested in a struct
in a constant buffer, so every leaf field is its own member and the nested
`AgesSky` value is a static assembled from them.

The layout check compiles a C program that prints sizeof/offsetof for every GPU
struct and compares it with the layout HLSL gives the *generated* text.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "native/systems/sky/include/ages/ages_sky.h"
OUTPUT = ROOT / "Packages/com.twest.ages.sky/ShaderLibrary/Generated/ages_sky_constants.g.hlsl"
INCLUDES = [ROOT / "native/include", ROOT / "native/systems/sky/include"]

FIELD_TYPES = {"ages_sky_f4": "float4", "ages_sky_u4": "uint4", "ages_sky_m4": "float4x4"}
TYPE_SIZES = {"float4": 16, "uint4": 16, "float4x4": 64}
RECORD = "ages_sky_gpu_fog_volume"  # StructuredBuffer element, not part of the cbuffer
TOP = "ages_sky_gpu_constants"


class GenError(Exception):
    pass


def hlsl_name(cname):
    return "".join(p[:1].upper() + p[1:] for p in cname.split("_"))


def strip_comments(text):
    return re.sub(r"/\*.*?\*/|//[^\n]*", " ", text, flags=re.S)


def parse_constants(text):
    """Integer object-like #defines named AGES_SKY_*, as (name, source text, value)."""
    known, out = {}, []
    for m in re.finditer(r"^[ \t]*#[ \t]*define[ \t]+(AGES_SKY_\w+)[ \t]+(.+?)[ \t]*$", text, re.M):
        name, expr = m.group(1), m.group(2)
        plain = re.sub(r"\b(0x[0-9a-fA-F]+|\d+)[uU]\b", r"\1", expr)
        plain = re.sub(r"\bAGES_SKY_\w+\b", lambda r: str(known.get(r.group(0), r.group(0))), plain)
        if not re.fullmatch(r"(?:0x[0-9a-fA-F]+|\d|[\s()<|+\-*])+", plain):
            raise GenError("cannot evaluate #define %s %s" % (name, expr))
        known[name] = eval(plain, {"__builtins__": {}})
        out.append((name, expr, known[name]))
    return out, known


def parse_structs(text, constants):
    """GPU structs in header order: [(cname, [(hlsl type, field, count or 0)])]."""
    structs, seen = [], {}
    for m in re.finditer(r"typedef\s+struct\s+(ages_sky_gpu_\w+)\s*\{([^{}]*)\}\s*(\w+)\s*;", text):
        cname, body = m.group(1), m.group(2)
        if m.group(3) != cname:
            raise GenError("%s: typedef name %s differs from the tag" % (cname, m.group(3)))
        fields = []
        for stmt in (s.strip() for s in body.split(";")):
            if not stmt:
                continue
            f = re.fullmatch(r"(\w+)\s+(\w+)\s*(?:\[\s*(\w+)\s*\])?", stmt)
            if not f:
                raise GenError("%s: unsupported field '%s'" % (cname, stmt))
            ctype, name, count = f.group(1), f.group(2), f.group(3)
            if count is not None:
                count = int(count) if count.isdigit() else constants.get(count)
                if not count:
                    raise GenError("%s.%s: unknown array size" % (cname, name))
            if cname == RECORD:
                if ctype != "uint32_t" or count != 4:
                    raise GenError("%s.%s: the record holds only uint32_t[4]" % (cname, name))
                fields.append(("uint4", name, 0))
                continue
            if ctype in FIELD_TYPES:
                htype = FIELD_TYPES[ctype]
            elif ctype in seen and ctype != RECORD:
                htype = hlsl_name(ctype)
            else:
                raise GenError("%s.%s: type %s is not allowed in a GPU block" % (cname, name, ctype))
            fields.append((htype, name, count or 0))
        seen[cname] = fields
        structs.append((cname, fields))
    declared = len(re.findall(r"typedef\s+struct\s+ages_sky_gpu_\w+", text))
    if declared != len(structs):
        raise GenError("%d ages_sky_gpu_* structs declared, %d parsed" % (declared, len(structs)))
    for required in (TOP, RECORD):
        if required not in seen:
            raise GenError("%s is missing" % required)
    return structs


def layout(fields, sizes):
    """HLSL packing for these members: every one starts on a 16-byte boundary."""
    offsets, at = [], 0
    for htype, name, count in fields:
        if htype not in sizes:
            raise GenError("unknown HLSL type %s" % htype)
        offsets.append((name, at))
        at += sizes[htype] * (count or 1)
    return offsets, at


def flatten(structs):
    """Leaf members of the top block in order: (cbuffer name, hlsl type, count, path)."""
    by_name = {hlsl_name(c): (c, f) for c, f in structs}
    leaves = []

    def walk(htype, name, count, path):
        if htype not in by_name:
            leaves.append(("AgesSkyCb_" + "_".join(n for _, n in path), htype, count, path))
            return
        if count:
            raise GenError("%s: arrays of GPU structs cannot be flattened" % name)
        cname, fields = by_name[htype]
        for ftype, fname, fcount in fields:
            walk(ftype, fname, fcount, path + [(cname, fname)])

    for cname, fields in structs:
        if cname == TOP:
            for htype, name, count in fields:
                walk(htype, name, count, [(cname, name)])
    return leaves


def emit(structs, constants, total):
    lines = [
        "// Generated by scripts/gen_sky_hlsl.py from native/systems/sky/include/ages/ages_sky.h.",
        "// Do not edit.",
        "// Copyright (c) Tanner West. SPDX-License-Identifier: MIT",
        "//",
        "// The C layout is the cbuffer layout byte for byte. Matrices are column-major",
        "// float[16] with column vectors, read with HLSL's default column_major packing:",
        "// always transform as mul(M, v).",
        "#ifndef AGES_SKY_CONSTANTS_G_HLSL",
        "#define AGES_SKY_CONSTANTS_G_HLSL",
        "",
        "#define AGES_SKY_GPU_LAYOUT_SIZE %d" % total,
        "",
    ]
    for name, expr, _ in constants:
        lines.append("#define %s %s" % (name, expr))
    for cname, fields in structs:
        lines += ["", "struct %s" % hlsl_name(cname), "{"]
        for htype, name, count in fields:
            lines.append("    %s %s%s;" % (htype, name, "[%d]" % count if count else ""))
        lines.append("};")
    leaves = flatten(structs)
    lines += [
        "",
        "// Flat on purpose (Unity cannot reflect nested structs); read through AgesSky.",
        "cbuffer AgesSkyConstants",
        "{",
    ]
    for member, htype, count, _ in leaves:
        lines.append("    %s %s%s;" % (htype, member, "[%d]" % count if count else ""))
    lines += ["};", "", "static const %s AgesSky =" % hlsl_name(TOP), "{"]
    lines += ["    %s," % member for member, _, _, _ in leaves]
    lines += ["};", "", "#endif"]
    return "\n".join(lines) + "\n"


def generated_layout(text):
    """Layout of every struct, read back from the generated HLSL."""
    sizes, result = dict(TYPE_SIZES), {}
    for m in re.finditer(r"struct (\w+)\n\{\n(.*?)\n\};", text, re.S):
        fields = []
        for line in m.group(2).split("\n"):
            f = re.fullmatch(r"\s*(\w+) (\w+)(?:\[(\d+)\])?;", line)
            if not f:
                raise GenError("generated %s: bad line '%s'" % (m.group(1), line))
            fields.append((f.group(1), f.group(2), int(f.group(3) or 0)))
        result[m.group(1)] = layout(fields, sizes)
        sizes[m.group(1)] = result[m.group(1)][1]
    return result


def c_layout(structs):
    """sizeof/offsetof of every GPU struct as the host C compiler lays it out."""
    cc = shutil.which(os.environ.get("CC") or "cc") or shutil.which("gcc")
    if not cc:
        raise GenError("no C compiler for the layout dump (run inside ages-build)")
    lines = ["#include <stddef.h>", "#include <stdio.h>", '#include "ages/ages_sky.h"', "int main(void)", "{"]
    for cname, fields in structs:
        lines.append('    printf("S %s %%zu\\n", sizeof(%s));' % (cname, cname))
        for _, name, _count in fields:
            lines.append('    printf("F %s %s %%zu\\n", offsetof(%s, %s));' % (cname, name, cname, name))
    lines += ["    return 0;", "}"]
    with tempfile.TemporaryDirectory() as tmp:
        source, binary = Path(tmp) / "dump.c", Path(tmp) / "dump"
        source.write_text("\n".join(lines) + "\n")
        subprocess.run([cc, "-std=c11"] + ["-I%s" % p for p in INCLUDES] + [str(source), "-o", str(binary)], check=True)
        out = subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout
    sizes, offsets = {}, {}
    for parts in (line.split() for line in out.splitlines()):
        if parts[0] == "S":
            sizes[parts[1]] = int(parts[2])
        else:
            offsets[(parts[1], parts[2])] = int(parts[3])
    return sizes, offsets


def check_layout(structs, text):
    hlsl, (sizes, offsets) = generated_layout(text), c_layout(structs)
    ok = True
    for cname, _ in structs:
        fields, size = hlsl[hlsl_name(cname)]
        match = size == sizes[cname]
        for name, at in fields:
            if offsets[(cname, name)] != at:
                print("  %s.%s: C offset %d, HLSL offset %d" % (cname, name, offsets[(cname, name)], at))
                match = False
        print("  %-32s C %5d  HLSL %5d%s" % (cname, sizes[cname], size, "" if match else "  MISMATCH"))
        ok = ok and match
    return check_cbuffer(structs, text, sizes, offsets) and ok


def check_cbuffer(structs, text, sizes, offsets):
    """The flat cbuffer members sit at the C offsets, and AgesSky lists them in order."""
    block = re.search(r"cbuffer AgesSkyConstants\n\{\n(.*?)\n\};", text, re.S)
    init = re.search(r"static const \w+ AgesSky =\n\{\n(.*?)\n\};", text, re.S)
    if not block or not init:
        raise GenError("generated text has no cbuffer or AgesSky initialiser")
    members = []
    for line in block.group(1).split("\n"):
        f = re.fullmatch(r"\s*(\w+) (\w+)(?:\[(\d+)\])?;", line)
        if not f:
            raise GenError("generated cbuffer: bad line '%s'" % line)
        members.append((f.group(1), f.group(2), int(f.group(3) or 0)))
    leaves = flatten(structs)
    placed, size = layout(members, TYPE_SIZES)
    ok = [m for m, _ in placed] == [l[0] for l in leaves] == re.findall(r"\w+", init.group(1))
    if ok:
        for (member, at), (_, _, _, path) in zip(placed, leaves):
            expected = sum(offsets[step] for step in path)
            if at != expected:
                print("  %s: C offset %d, HLSL offset %d" % (member, expected, at))
                ok = False
    ok = ok and size == sizes[TOP]
    print("  cbuffer: %d flat members, %d bytes%s" % (len(members), size, "" if ok else "  MISMATCH"))
    return ok


def main(argv):
    check = "--check" in argv
    text = strip_comments(HEADER.read_text())
    constants, known = parse_constants(text)
    structs = parse_structs(text, known)
    sizes = dict(TYPE_SIZES)
    for cname, fields in structs:
        sizes[hlsl_name(cname)] = layout(fields, sizes)[1]
    generated = emit(structs, constants, sizes[hlsl_name(TOP)])
    old = OUTPUT.read_text() if OUTPUT.exists() else None
    stale = old != generated
    if check:
        if stale:
            print("stale: %s" % OUTPUT.relative_to(ROOT).as_posix())
        else:
            print("gen_sky_hlsl: up to date")
    elif stale:
        OUTPUT.parent.mkdir(parents=True, exist_ok=True)
        OUTPUT.write_text(generated)
        print("wrote: %s" % OUTPUT.relative_to(ROOT).as_posix())
    # Compare what is on disk when checking, what was just written otherwise.
    ok = check_layout(structs, old if check and old is not None else generated)
    print("%s sky hlsl layout" % ("AGES-PASS" if ok and not (check and stale) else "AGES-FAIL"))
    return 0 if ok and not (check and stale) else 1


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (GenError, subprocess.CalledProcessError) as e:
        print("gen_sky_hlsl: error: %s" % e, file=sys.stderr)
        print("AGES-FAIL sky hlsl layout")
        sys.exit(2)
