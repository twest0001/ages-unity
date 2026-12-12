#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Parse the move contract headers with scripts/gen_bindings.py's own grammar.

  parse_move_headers.py <gen_bindings.py> <out_dir>

Parses the core headers, ages_move.h (-> com.twest.ages.move, Ages.Move) and
the derived ages_move_defs.h (-> com.twest.ages.move EpicDerived, Ages.Move),
writes the C# it would generate and its layout_dump.c into <out_dir>, and fails
on any construct the generator does not accept. gen_bindings.py itself reads
only native/systems/*/include today; routing epic/include roots to
Runtime/EpicDerived/Generated is a generator change (DESIGN section 10).
"""
import importlib.util
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]


def main(argv):
    gb_path, out = Path(argv[1]).resolve(), Path(argv[2])
    spec = importlib.util.spec_from_file_location("gen_bindings", gb_path)
    gb = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(gb)
    gb.ROOT = ROOT
    core_dir = ROOT / "native/include/ages"
    order = {"ages_abi.h": 0, "ages_plugin.h": 1, "ages_loader.h": 2, "ages_tags.h": 3}
    headers = [gb.Header(p, "com.twest.ages", "Ages")
               for p in sorted(core_dir.glob("*.h"), key=lambda p: (order.get(p.name, 4), p.name))]
    headers.append(gb.Header(ROOT / "native/systems/move/include/ages/ages_move.h", "com.twest.ages.move", "Ages.Move"))
    headers.append(gb.Header(ROOT / "native/systems/move/epic/include/ages/epic/ages_move_defs.h",
                             "com.twest.ages.move", "Ages.Move"))
    model = gb.Model()
    for h in headers:
        model.parse(h)
    out.mkdir(parents=True, exist_ok=True)
    for h in headers[-2:]:
        (out / (gb.pascal(h.stem) + ".g.cs")).write_text(gb.emit_cs(model, h, ["Ages"]))
        print("parsed %s: %d structs, %d constants" % (h.rel, len(h.structs), len(h.consts)))
    dump = gb.emit_dump(headers).replace('#include "ages/ages_move_defs.h"', '#include "ages/epic/ages_move_defs.h"')
    (out / "layout_dump.c").write_text(dump)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv))
    except Exception as e:  # report the generator's error text and fail
        print("parse_move_headers: error: %s" % e, file=sys.stderr)
        sys.exit(2)
