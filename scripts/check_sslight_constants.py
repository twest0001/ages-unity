#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""The hand-written HLSL constant block must mirror ages_sslight_gpu_constants.

  python3 scripts/check_sslight_constants.py

Compares the leaf fields of the ages_sslight_gpu_* structs in the public header,
in order, with the members of `cbuffer AgesSslight`: same type, same array size,
same name (CamelCase, with the block's prefix where the cbuffer needs one). Every
field starts on a 16-byte boundary on both sides, so equal sequences mean equal
offsets. Text only: no compiler.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "native/systems/sslight/include/ages/ages_sslight.h"
HLSL = ROOT / "Packages/com.twest.ages.sslight/ShaderLibrary/ages_sslight_constants.hlsl"
TYPES = {"ages_sslight_f4": "float4", "ages_sslight_u4": "uint4", "ages_sslight_m4": "float4x4"}


def strip(text):
    return re.sub(r"/\*.*?\*/|//[^\n]*", " ", text, flags=re.S)


def camel(name):
    return "".join(p[:1].upper() + p[1:] for p in name.split("_"))


def header_leaves(text):
    structs = {}
    for m in re.finditer(r"typedef\s+struct\s+(ages_sslight_gpu_\w+)\s*\{([^{}]*)\}", text):
        structs[m.group(1)] = re.findall(r"(\w+)\s+(\w+)\s*(?:\[\s*(\d+)\s*\])?\s*;", m.group(2))
    leaves = []
    for block_type, block, _ in structs["ages_sslight_gpu_constants"]:
        for ctype, name, count in structs[block_type]:
            leaves.append((TYPES[ctype], block, name, count))
    return leaves


def main():
    leaves = header_leaves(strip(HEADER.read_text()))
    body = re.search(r"cbuffer AgesSslight\s*\{(.*?)\};", strip(HLSL.read_text()), re.S).group(1)
    members = re.findall(r"(float4x4|float4|uint4)\s+AgesSS_(\w+)\s*(?:\[(\d+)\])?\s*;", body)
    failures = 0
    if len(members) != len(leaves):
        print("header has %d fields, cbuffer %d" % (len(leaves), len(members)))
        failures += 1
    for (ctype, block, name, count), (htype, hname, hcount) in zip(leaves, members):
        accepted = {camel(name), camel(block) + camel(name)}
        if name == "params":
            accepted.add(camel(block) + "Params")
        if name == "gtao":
            accepted.add("GtaoParams")
        if ctype != htype or count != hcount or hname not in accepted:
            print("%s.%s: %s[%s] in the header, %s AgesSS_%s[%s] in HLSL" % (block, name, ctype, count, htype, hname, hcount))
            failures += 1
    size = sum((64 if t == "float4x4" else 16) * int(c or 1) for t, _, _, c in leaves)
    want = re.search(r"AGES_ASSERT_SIZE\(ages_sslight_gpu_constants, (\d+)\)", HEADER.read_text())
    if not want or int(want.group(1)) != size:
        print("fields add to %d bytes, header asserts %s" % (size, want and want.group(1)))
        failures += 1
    print("%d fields, %d bytes" % (len(leaves), size))
    print("%s sslight constants" % ("AGES-FAIL" if failures else "AGES-PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
