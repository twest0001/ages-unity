#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Generate C# bindings from the restricted AGES C headers (ARCHITECTURE section 5).

  scripts/gen_bindings.py            write Packages/<pkg>/Runtime/Generated/*.g.cs
                                     and native/out/gen/layout_dump.c.
                                     Headers under an epic/include root write to
                                     Runtime/EpicDerived/Generated/ and carry the
                                     header's own derived-file notice.
  scripts/gen_bindings.py --check    write nothing; exit 1 if any output is stale
  scripts/gen_bindings.py --package <sys>   print the system's package (build.sh)

Headers under native/systems/<sys>/epic/include/ are derived from Unreal Engine
(ARCHITECTURE section 1a). Their bindings are EULA-only too: they go to
Packages/<pkg>/Runtime/EpicDerived/Generated/ and carry the header's derived-file
notice and Epic's copyright instead of the MIT line.

The grammar is deliberately small. Anything it does not understand is an error,
so a header that drifts outside it is noticed at once, not silently skipped.
"""
import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
COPYRIGHT = "Copyright (c) Tanner West. SPDX-License-Identifier: MIT"
PRIMS = {"int8_t": "sbyte", "uint8_t": "byte", "int16_t": "short", "uint16_t": "ushort",
         "int32_t": "int", "uint32_t": "uint", "int64_t": "long", "uint64_t": "ulong",
         "float": "float", "double": "double", "char": "byte", "void": "void"}
CS_KEYWORDS = set("abstract as base bool break byte case catch char checked class const continue "
                  "decimal default delegate do double else enum event explicit extern false finally "
                  "fixed float for foreach goto if implicit in int interface internal is lock long "
                  "namespace new null object operator out override params private protected public "
                  "readonly ref return sbyte sealed short sizeof stackalloc static string struct "
                  "switch this throw true try typeof uint ulong unchecked unsafe ushort using "
                  "virtual void volatile while".split())
# System folder -> (package suffix, C# namespace); "" is the core package. Unknown
# systems get com.twest.ages.<sys>. build.sh --install reads the same table.
SYSTEMS = {"sobj": ("smartobjects", "Ages.SmartObjects"), "hsm": ("hsm", "Ages.Hsm"), "vsm": ("shadows", "Ages.Shadows"),
           "phys": ("physics", "Ages.Physics"), "geom": ("geom", "Ages.Geometry"), "tags": ("", "Ages"),
           "pcg": ("pcg", "Ages.Pcg"), "vehicle": ("vehicles", "Ages.Vehicles"),
           "manylight": ("manylight", "Ages.ManyLight"),
           "physanim": ("physanim", "Ages.PhysAnim"),
           "audiomod": ("audiomod", "Ages.AudioMod"),
           "customc": ("custom", "Ages.Custom"),
           "gplay": ("gplay", "Ages.Gameplay"),
           "sslight": ("sslight", "Ages.ScreenSpace"),
           "uiflow": ("uiflow", "Ages.UiFlow"),
           "input": ("input", "Ages.InputMapping"),
           "camera": ("camera", "Ages.Cameras"),  # "Ages.Camera" would hide UnityEngine.Camera
           "volume": ("volume", "Ages.Volumetrics"),
           "animgraph": ("animgraph", "Ages.AnimGraph"),
           "ik": ("ik", "Ages.IK")}
LOADER_LIB = "ages_loader"
# Own headers in native/include that belong to a system package, not the core.
CORE_OVERRIDES = {"ages_ability.h": ("com.twest.ages.ability", "Ages.Ability"),
                  "ages_ability_calc.h": ("com.twest.ages.ability", "Ages.Ability")}
# Derived include roots outside native/systems/<sys>/epic/include (output in EpicDerived/).
EPIC_ROOTS = (("native/epic/tags/include/ages/epic", "com.twest.ages.ability", "Ages.Ability"),)


class GenError(Exception):
    pass


def system_package(system):
    """(package, C# namespace) of the system in native/systems/<system>/."""
    suffix, namespace = SYSTEMS.get(system, (system, "Ages." + pascal(system)))
    return "com.twest.ages" + ("." + suffix if suffix else ""), namespace


def pascal(name):
    return "".join(p[:1].upper() + p[1:] for p in name.split("_") if p)


def ident(name):
    return "@" + name if name in CS_KEYWORDS else name


def strip_comments(text):
    out = re.sub(r'("(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\')|/\*.*?\*/|//[^\n]*',
                 lambda m: m.group(1) or " ", text, flags=re.S)
    return out.replace("\\\n", " ")


def eval_const(expr, known):
    """Return (value, C# type) for a numeric #define, or None if it is not one."""
    def fourcc(m):
        return str(sum(ord(c) << (8 * i) for i, c in enumerate(m.groups()))) + "u"
    expr = re.sub(r"AGES_FOURCC\(\s*'(.)'\s*,\s*'(.)'\s*,\s*'(.)'\s*,\s*'(.)'\s*\)", fourcc, expr)
    suffixes = [m.lower() for m in re.findall(r"\b(?:0x[0-9a-fA-F]+|\d+)([uUlL]*)\b", expr)]
    expr = re.sub(r"\b(0x[0-9a-fA-F]+|\d+)[uUlL]+\b", r"\1", expr)
    types = []

    def ref(m):
        if m.group(0) not in known:
            raise KeyError(m.group(0))
        types.append(known[m.group(0)][1])
        return "(%d)" % known[m.group(0)][0]
    try:
        expr = re.sub(r"\b[A-Za-z_]\w*\b", ref, expr)
        if not expr.strip() or not re.fullmatch(r"[0-9a-fA-Fx\s()<>|&^+\-*]+", expr):
            return None
        value = int(eval(expr, {"__builtins__": {}}))
    except (KeyError, SyntaxError, TypeError, NameError):
        return None
    if any("ll" in s and "u" in s for s in suffixes) or "ulong" in types or value > 0xFFFFFFFF:
        kind = "ulong"
    elif any("u" in s for s in suffixes) or "uint" in types or value > 0x7FFFFFFF:
        kind = "uint"
    else:
        kind = "int"
    return value, kind


def split_top(text, sep):
    """Split on `sep` outside brackets."""
    parts, depth, cur = [], 0, []
    for ch in text:
        depth += ch in "([{"
        depth -= ch in ")]}"
        if ch == sep and depth == 0:
            parts.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    parts.append("".join(cur).strip())
    return [p for p in parts if p]


def statements(body):
    """Top-level `;` statements; function bodies (static inline helpers) are dropped."""
    out, cur, depth, i = [], [], 0, 0
    while i < len(body):
        ch = body[i]
        if ch == "{" and depth == 0 and "".join(cur).rstrip().endswith(")"):
            level = 0
            while i < len(body):
                level += body[i] == "{"
                level -= body[i] == "}"
                i += 1
                if level == 0:
                    break
            cur = []
            continue
        depth += ch in "({"
        depth -= ch in ")}"
        if ch == ";" and depth == 0:
            out.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
        i += 1
    if "".join(cur).strip():
        raise GenError("trailing text: " + "".join(cur).strip()[:80])
    return [s for s in out if s]


FNPTR = re.compile(r"^(?P<ret>[^()]+?)\(\s*AGES_CALL\s*\*\s*(?P<name>\w+)\s*\)\s*\((?P<params>.*)\)$", re.S)
DECL = re.compile(r"^(?P<stars>[\s*]*)(?P<name>\w+)\s*(?:\[(?P<array>[^\]]+)\])?$")


class Header:
    def __init__(self, path, package, namespace, derived=False):
        self.path, self.package, self.namespace, self.derived = path, package, namespace, derived
        self.stem = path.stem
        self.rel = path.relative_to(ROOT).as_posix()
        # Path as included from its include root, e.g. "ages/ages_sobj.h".
        self.include = self.rel.split("/include/", 1)[1]
        self.raw = path.read_bytes()
        self.sha = hashlib.sha256(self.raw).hexdigest()
        self.notice = derived_notice(self) if derived else None
        self.consts = []   # (name, value, cstype)
        self.structs = []  # (cname, fields)
        self.exports = []  # (name, ret, params)
        self.asserts = {}


def derived_notice(header):
    """The leading // lines of a derived header, from 'AGES: derived from' through
    Epic's copyright line: copied verbatim into its binding."""
    lines = header.raw.decode("utf-8").splitlines()
    notice = []
    for line in lines:
        if not line.startswith("//"):
            break
        notice.append(line)
    text = "\n".join(notice)
    if (not notice or not notice[0].startswith("// AGES: derived from Unreal Engine")
            or "Unreal Engine EULA" not in text or "Copyright Epic Games" not in text):
        raise GenError("%s: a derived header must start with the AGES derived-file header "
                       "and Epic's copyright line (ARCHITECTURE section 1a)" % header.rel)
    if re.search(r"SPDX-License-Identifier|\bMIT\b", text):
        raise GenError("%s: a derived header must carry no other licence" % header.rel)
    return notice


class Model:
    def __init__(self):
        self.consts, self.structs, self.opaque, self.aliases, self.fntypes = {}, {}, set(), {}, {}
        self.owner = {}  # cname -> Header that defines it

    def ctype(self, text):
        """'const ages_x**' -> ('ages_x', 2)."""
        stars = text.count("*")
        words = [w for w in text.replace("*", " ").split() if w not in ("const", "struct")]
        if len(words) != 1:
            raise GenError("unsupported type: " + text)
        return words[0], stars

    def cs(self, base, stars):
        base = self.aliases.get(base, base)
        if base in PRIMS:
            return PRIMS[base] + "*" * stars
        if base in self.fntypes:
            return self.fntypes[base] + "*" * stars
        if base in self.structs:
            return pascal(base) + "*" * stars
        if base in self.opaque and stars:
            return "void" + "*" * stars
        raise GenError("unknown type: " + base + "*" * stars)

    def params(self, text):
        """C parameter list -> [(cstype, name)]."""
        if text.strip() in ("", "void"):
            return []
        out = []
        for p in split_top(text, ","):
            m = re.match(r"^(.*?[\s*])(\w+)$", p, re.S)
            if not m:
                raise GenError("unsupported parameter: " + p)
            out.append((self.cs(*self.ctype(m.group(1))), m.group(2)))
        return out

    def fnptr(self, ret, params):
        types = [t for t, _ in self.params(params)] + [self.cs(*self.ctype(ret))]
        return "delegate* unmanaged[Cdecl]<%s>" % ", ".join(types)

    def field(self, text):
        """One member declaration -> [(name, cstype, array_len or None, elem_is_struct)]."""
        m = FNPTR.match(text)
        if m:
            return [(m.group("name"), self.fnptr(m.group("ret"), m.group("params")), None, False)]
        parts = split_top(text, ",")
        m = re.match(r"^(?P<type>(?:const\s+)?(?:struct\s+)?\w+)(?P<rest>[\s*].*)$", parts[0], re.S)
        if not m:
            raise GenError("unsupported member: " + text)
        base_text, parts[0] = m.group("type"), m.group("rest")
        out = []
        for part in parts:
            d = DECL.match(part.strip())
            if not d:
                raise GenError("unsupported declarator: " + part)
            base, _ = self.ctype(base_text)
            stars = d.group("stars").count("*")
            array = None
            if d.group("array"):
                ev = eval_const(d.group("array"), self.consts)
                if not ev:
                    raise GenError("unknown array size: " + d.group("array"))
                array = ev[0]
            is_struct = stars == 0 and self.aliases.get(base, base) in self.structs
            out.append((d.group("name"), self.cs(base, stars), array, is_struct))
        return out

    def add_struct(self, header, cname, fields):
        self.structs[cname] = fields
        self.owner[cname] = header
        header.structs.append((cname, fields))

    def parse(self, header):
        text = strip_comments(header.raw.decode("utf-8"))
        body = []
        for line in text.split("\n"):
            s = line.strip()
            if not s.startswith("#"):
                body.append(line)
                continue
            m = re.match(r"#\s*define\s+(\w+)(\(?)(.*)$", s)
            if not m or (m.group(2) == "(" and s[m.start(2) - 1] not in " \t"):
                continue  # not a define, or a function-like macro
            name, value = m.group(1), (m.group(2) + m.group(3)).strip()
            if name in self.consts:
                continue
            if re.fullmatch(r'"(?:\\.|[^"\\])*"', value):
                ev = (value, "string")
            else:
                ev = eval_const(value, self.consts)
            if ev:
                self.consts[name] = ev
                header.consts.append((name, ev[0], ev[1]))
        body = re.sub(r"\bAGES_(BEGIN|END)_C\b", " ", "\n".join(body))
        for st in statements(body):
            try:
                self.statement(header, st)
            except GenError as e:
                raise GenError("%s: %s\n  in: %s" % (header.rel, e, " ".join(st.split())[:160]))

    def statement(self, header, st):
        m = re.match(r"^AGES_ASSERT_SIZE\(\s*(\w+)\s*,(.+)\)$", st, re.S)
        if m:
            ev = eval_const(m.group(2).strip(), self.consts)
            if not ev:
                raise GenError("unsupported size expression")
            header.asserts[m.group(1)] = ev[0]
            return
        if st.startswith("AGES_STATIC_ASSERT"):
            return
        m = re.match(r"^AGES_DEFINE_HANDLE\(\s*(\w+)\s*\)$", st)
        if m:
            self.add_struct(header, m.group(1), [("id", "ulong", None, False)])
            header.asserts[m.group(1)] = 8
            return
        m = re.match(r"^typedef\s+struct\s+(\w+)\s+(\w+)$", st)
        if m:
            self.opaque.add(m.group(2))
            return
        m = re.match(r"^typedef\s+struct\s*(\w*)\s*\{(.*)\}\s*(\w+)$", st, re.S)
        if m:
            name = m.group(3)
            if m.group(1):
                self.opaque.add(m.group(1))  # allows self-referencing pointers
            fields = []
            for member in split_top(m.group(2), ";"):
                fields += self.field(member)
            self.add_struct(header, name, fields)
            return
        if st.startswith("typedef"):
            inner = st[len("typedef"):].strip()
            m = FNPTR.match(inner)
            if m:
                self.fntypes[m.group("name")] = self.fnptr(m.group("ret"), m.group("params"))
                return
            m = re.match(r"^(\w+)\s+(\w+)$", inner)
            if m and m.group(1) in PRIMS:
                self.aliases[m.group(2)] = m.group(1)
                return
            raise GenError("unsupported typedef")
        m = re.match(r"^AGES_LOADER_API\s+(.+?)\s*AGES_CALL\s+(\w+)\s*\((.*)\)$", st, re.S)
        if m:
            header.exports.append((m.group(2), self.cs(*self.ctype(m.group(1))), self.params(m.group(3))))
            return
        raise GenError("unsupported declaration (only the loader may export functions)")


def emit_struct(cname, fields):
    # No const or static members here: Burst passes a one-field struct (a handle) by
    # value to native code only if the type declares nothing else (BC1064).
    lines = ["    [StructLayout(LayoutKind.Sequential)]",
             "    public unsafe partial struct %s" % pascal(cname), "    {"]
    for name, cstype, array, is_struct in fields:
        if array is None:
            lines.append("        public %s %s;" % (cstype, ident(name)))
        elif cstype in PRIMS.values():
            lines.append("        public fixed %s %s[%d];" % (cstype, ident(name), array))
        else:  # C# has no fixed arrays of structs or pointers: one field per element
            lines += ["        public %s %s_%d;" % (cstype, name, i) for i in range(array)]
    lines.append("    }")
    return lines



def emit_cs(model, header, usings):
    cls = pascal(header.stem) + "H"
    if header.derived:  # EULA-only: the derived notice, never the MIT line
        lines = list(header.notice) + ["// <auto-generated> by scripts/gen_bindings.py from %s. Do not edit." % header.rel]
    else:
        lines = ["// <auto-generated> by scripts/gen_bindings.py from %s. Do not edit." % header.rel, "// " + COPYRIGHT]
    lines += ["// header-sha256: " + header.sha, "using System;",
             "using System.Runtime.InteropServices;"]
    lines += ["using %s;" % u for u in usings]
    lines += ["", "namespace " + header.namespace, "{", "    public static partial class " + cls, "    {",
              '        public const string HeaderPath = "%s";' % header.rel,
              '        public const string HeaderSha256 = "%s";' % header.sha]
    for name, value, kind in header.consts:
        suffix = {"uint": "u", "ulong": "UL"}.get(kind, "")
        lines.append("        public const %s %s = %s%s;" % (kind, name, value, suffix))
    lines += ["", "        /// <summary>Every struct, with the size its AGES_ASSERT_SIZE demands (0: none).</summary>",
              "        public static readonly (string CName, Type Type, int Size)[] Structs =", "        {"]
    lines += ['            ("%s", typeof(%s), %d),' % (c, pascal(c), header.asserts.get(c, 0)) for c, _ in header.structs]
    lines += ["        };", "    }"]
    for cname, fields in header.structs:
        lines.append("")
        lines += emit_struct(cname, fields)
    if header.exports:
        lines += ["", "    internal static unsafe class %sNative" % pascal(header.stem), "    {",
                  '        const string Lib = "%s";' % LOADER_LIB]
        for name, ret, params in header.exports:
            args = ", ".join("%s %s" % (t, ident(n)) for t, n in params)
            lines += ["        [DllImport(Lib, CallingConvention = CallingConvention.Cdecl)]",
                      "        public static extern %s %s(%s);" % (ret, name, args)]
        lines.append("    }")
    lines.append("}")
    return "\n".join(lines) + "\n"


def emit_dump(headers):
    lines = ["/* Generated by scripts/gen_bindings.py. Do not edit.",
             " * " + COPYRIGHT + " */",
             "#include <stdio.h>", "#include <stddef.h>"]
    lines += ['#include "%s"' % h.include for h in headers]
    lines += ["", "int main(void)", "{"]
    for h in headers:
        for cname, fields in h.structs:
            lines.append('    printf("S %s %%zu\\n", sizeof(%s));' % (cname, cname))
            for field in fields:
                lines.append('    printf("F %s %s %%zu\\n", offsetof(%s, %s));' % (cname, field[0], cname, field[0]))
        for name, _, kind in h.consts:
            if kind != "string":
                lines.append('    printf("C %s %%llu\\n", (unsigned long long)(%s));' % (name, name))
    lines += ["    return 0;", "}"]
    return "\n".join(lines) + "\n"


def discover():
    core_dir = ROOT / "native/include/ages"
    order = {"ages_abi.h": 0, "ages_plugin.h": 1, "ages_loader.h": 2, "ages_tags.h": 3,
             "ages_ability.h": 4, "ages_ability_calc.h": 5}
    headers = [Header(p, *CORE_OVERRIDES.get(p.name, ("com.twest.ages", "Ages")))
               for p in sorted(core_dir.glob("*.h"), key=lambda p: (order.get(p.name, 6), p.name))]
    for path in sorted(ROOT.glob("native/systems/*/include/ages/*.h")):
        headers.append(Header(path, *system_package(path.parts[-4])))
    # Derived headers come after every own header, since they may use its types.
    for path in sorted(ROOT.glob("native/systems/*/epic/include/**/*.h")):
        system = path.relative_to(ROOT / "native/systems").parts[0]
        headers.append(Header(path, *system_package(system), derived=True))
    for root, package, namespace in EPIC_ROOTS:
        headers += [Header(p, package, namespace, derived=True) for p in sorted((ROOT / root).glob("*.h"))]
    return headers


def output_dir(header):
    sub = "Runtime/EpicDerived/Generated" if header.derived else "Runtime/Generated"
    return ROOT / "Packages" / header.package / sub


def main(argv):
    if argv[:1] == ["--package"] and len(argv) == 2:
        print(system_package(argv[1])[0])
        return 0
    check = "--check" in argv
    model, headers = Model(), discover()
    for h in headers:
        model.parse(h)
    outputs, classes = {}, {}
    for h in headers:
        # An own and a derived header with the same stem would clash in C#.
        key = (h.namespace, pascal(h.stem))
        if key in classes:
            raise GenError("%s and %s would generate the same class" % (classes[key], h.rel))
        classes[key] = h.rel
        if not (ROOT / "Packages" / h.package).is_dir():
            raise GenError("%s: package Packages/%s does not exist" % (h.rel, h.package))
        usings = [] if h.namespace == "Ages" else ["Ages"]
        # Structs of another system's header need that namespace too.
        used = " ".join(f[1] for _, fields in h.structs for f in fields)
        usings += sorted({o.namespace for c, o in model.owner.items()
                          if o.namespace not in ("Ages", h.namespace) and re.search(r"\b%s\b" % pascal(c), used)})
        out = output_dir(h) / (pascal(h.stem) + ".g.cs")
        outputs[out] = emit_cs(model, h, usings)
    outputs[ROOT / "native/out/gen/layout_dump.c"] = emit_dump(headers)
    # A removed or renamed header must not leave its binding behind.
    generated = (list(ROOT.glob("Packages/com.twest.ages*/Runtime/Generated/*.g.cs"))
                 + list(ROOT.glob("Packages/com.twest.ages*/Runtime/EpicDerived/Generated/*.g.cs")))
    orphans = [p for p in generated if p not in outputs]
    stale = []
    for path, text in outputs.items():
        old = path.read_text() if path.exists() else None
        if old == text:
            continue
        stale.append(path)
        if not check:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
    for path in orphans:
        stale.append(path)
        if not check:
            path.unlink()
            path.with_name(path.name + ".meta").unlink(missing_ok=True)
    for path in stale:
        print(("stale: " if check else "wrote: ") + path.relative_to(ROOT).as_posix())
    print("gen_bindings: %d headers, %d structs" % (len(headers), len(model.structs)))
    return 1 if check and any(p.suffix == ".cs" for p in stale) else 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except GenError as e:
        print("gen_bindings: error: %s" % e, file=sys.stderr)
        sys.exit(2)
