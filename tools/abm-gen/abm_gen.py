#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""abm-gen: writes abmio::TypeTraits specialisations from C++ headers.

See docs/GENERATOR.md. Usage:

  abm_gen.py --out generated.h [--side units.yaml ...] [--include header.h ...]
             [--depfile generated.h.d]
             [--compile-commands build/compile_commands.json] header.h ... [-- flags]

Agent and behaviour classes are those whose body contains the agent or
behaviour macro (by default BioDynaMo's BDM_AGENT_HEADER and
BDM_BEHAVIOR_HEADER); unmarked base classes are described as roots. Data
members are visited in declaration order and named without a trailing
underscore; members marked transient with //! are left out. For each
enumeration a described member has, abmio::EnumTraits is written from the
enumeration's definition.
"""
import argparse
import json
import os
import shlex
import subprocess
import sys
from dataclasses import dataclass, field

import clang.cindex as ci

ROLES = {"checkpoint": "Role::kCheckpoint", "exchange": "Role::kExchange", "export": "Role::kExport"}


class GeneratorError(Exception):
    """A problem in the input, reported with what and where."""


def field_name(member, suffix):
    """A member's field name: its C++ name without the simulator's suffix, such as BioDynaMo's
    trailing underscore (docs/RATIONALE.md, entry 19)."""
    if suffix and member.endswith(suffix) and len(member) > len(suffix):
        return member[: -len(suffix)]
    return member


@dataclass
class Member:
    field: str   # the field name
    member: str  # the C++ member name
    unit: str = ""
    doc: str = ""  # what the field means, in words
    roles: list = None  # None: all roles
    enum: str = ""      # the qualified name of its enumeration, if it is one
    problem: str = ""   # why it cannot be described, unless the side file omits it


@dataclass
class Type:
    name: str              # qualified name
    base: str              # qualified base name, or "" for none
    version: str
    members: list = field(default_factory=list)
    behavior: bool = False  # marked with the behaviour macro
    abstract: bool = False  # has a pure virtual function, so cannot be made
    transient: list = field(default_factory=list)  # members marked //!, by C++ name
    streamer: str = ""      # where its own Streamer is, as "file:line", if it has one


def system_include_dirs(cxx):
    """The C++ compiler's own include directories, which libclang needs."""
    try:
        out = subprocess.run([cxx, "-E", "-x", "c++", "-", "-v"], input="",
                             capture_output=True, text=True, check=False).stderr
    except OSError:
        return []
    dirs, inside = [], False
    for line in out.splitlines():
        if line.startswith("#include <...> search starts here"):
            inside = True
        elif line.startswith("End of search list"):
            break
        elif inside:
            dirs.append(line.strip().replace(" (framework directory)", ""))
    return dirs


def flags_from_compile_commands(path):
    """Include paths, definitions and standard from the first compile command."""
    with open(path) as f:
        entries = json.load(f)
    if not entries:
        return []
    entry = entries[0]
    args = entry.get("arguments") or shlex.split(entry["command"])
    kept, skip = [], False
    for a in args[1:]:
        if skip:
            skip = False
        elif a in ("-o", "-c"):
            skip = a == "-o"
        elif a.startswith(("-I", "-D", "-isystem", "-std=", "-U")):
            kept.append(a)
        elif a == "-isystem":
            kept.append(a)
    return kept


def kind(cursor):
    """The cursor's kind, or None for a kind these Python bindings do not know.

    libclang's library can report kinds newer than its bindings, for example on
    the headers of BioDynaMo's current dependencies; such cursors are never classes or fields."""
    try:
        return cursor.kind
    except ValueError:
        return None


def qualified_name(cursor):
    parts = []
    c = cursor
    while c is not None and kind(c) != ci.CursorKind.TRANSLATION_UNIT:
        if c.spelling:
            parts.append(c.spelling)
        c = c.semantic_parent
    return "::".join(reversed(parts))


def is_const(member_type):
    """Whether a member of this type cannot be assigned: const itself, or an array of const."""
    t = member_type.get_canonical()
    while t.kind == ci.TypeKind.CONSTANTARRAY and not t.is_const_qualified():
        t = t.element_type  # libclang may put the const on the array or on its elements
    return t.is_const_qualified()


def macro_arguments(cursor):
    """The arguments of a macro use, as written."""
    tokens = [t.spelling for t in cursor.get_tokens()]
    if len(tokens) < 2 or tokens[1] != "(":
        return []
    args, depth, current = [], 0, []
    for t in tokens[2:]:
        if t in ("(", "<", "["):
            depth += 1
        elif t in (")", ">", "]"):
            if depth == 0 and t == ")":
                args.append(" ".join(current))
                break
            depth -= 1
        if t == "," and depth == 0:
            args.append(" ".join(current))
            current = []
        elif not (t == ")" and depth < 0):
            current.append(t)
    return args


class Generator:
    def __init__(self, flags, agent_macro="BDM_AGENT_HEADER",
                 behavior_macro="BDM_BEHAVIOR_HEADER", strip_suffix="_"):
        self.flags = flags
        self.behavior_macro = behavior_macro
        self.macros = {agent_macro, behavior_macro}
        self.strip_suffix = strip_suffix
        self.types = {}     # qualified name -> Type
        self.order = []     # qualified names, in discovery order
        self.lines = {}     # file -> source lines
        self.marks = {}     # class USR -> macro arguments
        self.streamers = {}  # class USR -> where a Streamer written by hand is
        self.enums = {}     # qualified enumeration name -> [(enumerator, value)]
        self.read = set()   # every file the parser read, for the build's dependencies

    def _source_line(self, filename, line):
        if filename not in self.lines:
            with open(filename, encoding="utf-8", errors="replace") as f:
                self.lines[filename] = f.read().splitlines()
        return self.lines[filename][line - 1]

    def _field_name(self, member):
        return field_name(member, self.strip_suffix)

    def _enumeration(self, member, owner):
        """The member's enumeration, after aliases: (qualified name, problem), or ("", "")."""
        canonical = member.type.get_canonical()
        if canonical.kind != ci.TypeKind.ENUM:
            return "", ""
        decl = canonical.get_declaration()
        where = f"{owner}::{member.spelling}"
        if decl.is_anonymous() or not decl.spelling:
            return "", f"{where}: an unnamed enumeration cannot be described; name it or omit it"
        name = qualified_name(decl)
        if name in self.enums:
            return name, ""
        if not decl.is_definition():
            return "", f"{where}: {name} is declared but not defined in what was parsed"
        enumerators = [(c.spelling, c.enum_value) for c in decl.get_children()
                       if kind(c) == ci.CursorKind.ENUM_CONSTANT_DECL]
        for e, v in enumerators:
            if not -2**63 <= v < 2**63:
                return "", f"{where}: {name}::{e} = {v} does not fit in 64 signed bits"
        self.enums[name] = enumerators
        return name, ""

    def parse(self, header):
        index = ci.Index.create()
        options = (ci.TranslationUnit.PARSE_DETAILED_PROCESSING_RECORD
                   | ci.TranslationUnit.PARSE_SKIP_FUNCTION_BODIES)
        tu = index.parse(header, args=["-x", "c++"] + self.flags, options=options)
        errors = [d for d in tu.diagnostics if d.severity >= ci.Diagnostic.Error]
        if errors:
            raise GeneratorError("\n".join(f"{d.location.file.name if d.location.file else header}: "
                                           f"{d.location.line}:{d.location.column}: "
                                           f"{d.spelling}" for d in errors[:10]))
        path = os.path.realpath(header)
        self.read.add(path)
        self.read.update(os.path.realpath(i.include.name) for i in tu.get_includes())
        # Macro uses in every file the parser saw, so that the bases of a model's
        # classes keep their own versions even when defined in other headers.
        uses = [(os.path.realpath(c.location.file.name), c.location.offset, macro_arguments(c),
                 c.spelling)
                for c in tu.cursor.get_children()
                if kind(c) == ci.CursorKind.MACRO_INSTANTIATION and c.spelling in self.macros
                and c.location.file]
        files = {f for f, _, _, _ in uses} | {path}
        defs = []
        for c in tu.cursor.walk_preorder():
            k = kind(c)
            if k in (ci.CursorKind.CLASS_DECL, ci.CursorKind.STRUCT_DECL,
                     ci.CursorKind.CLASS_TEMPLATE):
                if c.location.file and os.path.realpath(c.location.file.name) in files:
                    defs.append(c)
            elif k == ci.CursorKind.CXX_METHOD and c.spelling == "Streamer":
                self._streamer(c, files)
        marked = []
        for f, offset, args, macro in uses:
            inner = [c for c in defs if os.path.realpath(c.location.file.name) == f
                     and c.extent.start.offset < offset < c.extent.end.offset]
            if not inner:
                continue
            cls = max(inner, key=lambda c: c.extent.start.offset)  # the innermost
            if kind(cls) == ci.CursorKind.CLASS_TEMPLATE:
                if f == path:
                    raise GeneratorError(f"{qualified_name(cls)}: class templates are not "
                                         "supported")
                continue
            if len(args) != 3:
                raise GeneratorError(f"{qualified_name(cls)}: expected three macro arguments "
                                     f"(class, base, version), got {args}")
            self.marks[cls.get_usr()] = (args, macro)
            if f == path:
                marked.append(cls)
        for cls in marked:
            self._add(cls)

    def _streamer(self, method, files):
        """Notes a Streamer written by hand. BioDynaMo's macros declare one in every class; that
        one is on the macro's line, where the word does not appear."""
        where = method.location
        if (where.file and os.path.realpath(where.file.name) in files
                and "Streamer" in self._source_line(where.file.name, where.line)):
            self.streamers[method.semantic_parent.get_usr()] = (
                f"{os.path.basename(where.file.name)}:{where.line}")

    def _add(self, cls):
        """Describes a class after its base classes; unmarked classes are roots."""
        name = qualified_name(cls)
        if name in self.types:
            return
        args, macro = self.marks.get(cls.get_usr(), (None, ""))
        written_base, version = (args[1].replace(" ", ""), args[2]) if args else ("", "1")
        bases = [c for c in cls.get_children() if kind(c) == ci.CursorKind.CXX_BASE_SPECIFIER]
        base = ""
        if bases:
            decl = bases[0].type.get_declaration()
            base = qualified_name(decl)
            if written_base and not (base == written_base or base.endswith("::" + written_base)):
                raise GeneratorError(f"{name}: the macro names base {written_base}, "
                                     f"but the class derives from {base}")
            if decl.is_definition():
                self._add(decl)
        elif written_base:
            raise GeneratorError(f"{name}: the macro names base {written_base}, "
                                 "but the class has no base class")
        t = Type(name, base, version, behavior=macro == self.behavior_macro,
                 abstract=cls.is_abstract_record(),
                 streamer=self.streamers.get(cls.get_usr(), ""))
        filename = cls.location.file.name
        for c in cls.get_children():
            if kind(c) != ci.CursorKind.FIELD_DECL:
                continue
            line = self._source_line(filename, c.location.line)
            if "//!" in line[c.location.column - 1:]:
                t.transient.append(c.spelling)
                continue  # transient: never stored or sent
            enum, problem = self._enumeration(c, name)
            if not problem and is_const(c.type):
                problem = (f"{name}::{c.spelling} is const, so a checkpoint cannot be read back "
                           "into it; make it not const, or omit it in the side file if every "
                           "constructor gives it the same value")
            t.members.append(Member(self._field_name(c.spelling), c.spelling,
                                    enum=enum, problem=problem))
        self.types[name] = t
        self.order.append(name)

    def apply_side_file(self, side):
        for type_name, fields in (side or {}).items():
            if type_name not in self.types:
                raise GeneratorError(f"side file: no described type {type_name}")
            # By field name or by C++ member name; the member name wins where they differ.
            members = {m.field: m for m in self.types[type_name].members}
            members.update({m.member: m for m in self.types[type_name].members})
            transient = self.types[type_name].transient
            named = {}  # id of each member set so far -> the name it was set by
            for field_name, props in (fields or {}).items():
                if field_name not in members:
                    known = [m for m in transient if field_name in (m, self._field_name(m))]
                    if known:
                        # Left out already; saying so answers the warning of warnings().
                        if props != {"omit": True}:
                            raise GeneratorError(f"side file: {type_name}.{field_name} is marked "
                                                 "//! and left out; it takes only omit: true")
                        transient.remove(known[0])
                        continue
                    raise GeneratorError(f"side file: {type_name} has no field {field_name}")
                if id(members[field_name]) in named:
                    raise GeneratorError(f"side file: {type_name}.{members[field_name].field} "
                                         f"is set twice, as {named[id(members[field_name])]} "
                                         f"and as {field_name}")
                named[id(members[field_name])] = field_name
                props = props or {}
                unknown = set(props) - {"unit", "roles", "omit", "doc"}
                if unknown:
                    raise GeneratorError(f"side file: {type_name}.{field_name}: unknown "
                                         f"keys {sorted(unknown)}")
                m = members[field_name]
                if "omit" in props:
                    if props["omit"] is not True:
                        raise GeneratorError(f"side file: {type_name}.{field_name}: omit "
                                             "takes only true")
                    if set(props) != {"omit"}:
                        raise GeneratorError(f"side file: {type_name}.{field_name}: an "
                                             "omitted field takes no unit, roles or doc")
                    self.types[type_name].members.remove(m)
                    continue
                m.unit = str(props.get("unit", ""))
                # A folded or quoted YAML text may end in a new line that means nothing.
                m.doc = str(props.get("doc") or "").strip()
                if any(ord(c) < 32 and c != "\n" or 127 <= ord(c) < 160 for c in m.doc):
                    raise GeneratorError(f"side file: {type_name}.{field_name}: doc has a "
                                         "control character")
                if "roles" in props:
                    roles = props["roles"] or []
                    bad = [r for r in roles if r not in ROLES]
                    if bad:
                        raise GeneratorError(f"side file: {type_name}.{field_name}: unknown "
                                             f"roles {bad}; use {sorted(ROLES)}")
                    m.roles = roles

    def check(self):
        """Refuses members that cannot be described and were not omitted."""
        problems = [m.problem for t in self.types.values() for m in t.members if m.problem]
        # Two members, in a type or along its bases, may not share a field name: `foo` and
        # `foo_` would both be `foo`, and a derived class may shadow a member of its base.
        for t in self.types.values():
            seen, current = {}, t
            while current is not None:
                for m in current.members:
                    where = f"{current.name}::{m.member}"
                    if m.field in seen:
                        problem = (f"{t.name}: {seen[m.field]} and {where} both have field name "
                                   f"{m.field}; rename one, or omit one in the side file")
                        if problem not in problems:
                            problems.append(problem)
                    else:
                        seen[m.field] = where
                current = self.types.get(current.base)
        if problems:
            raise GeneratorError("\n".join(problems))

    def warnings(self):
        """Members left out because of //! that their class may store by other means. Its own
        Streamer can write them, as that of bdm::StatelessBehavior does, and then //! does not
        mean that they can be lost."""
        return [f"{t.name} has its own Streamer ({t.streamer}), which may store "
                f"{', '.join(t.transient)}, marked //! and left out of the description; if "
                "nothing is lost, or it is restored otherwise, say omit: true in the side file"
                for t in self.types.values() if t.streamer and t.transient]

    def ordered(self):
        """Base types before the types derived from them, otherwise in discovery order."""
        done, out = set(), []

        def visit(name):
            if name in done:
                return
            base = self.types[name].base
            if base in self.types:
                visit(base)
            done.add(name)
            out.append(self.types[name])

        for name in self.order:
            visit(name)
        return out

    def subtypes(self, name):
        """The behaviours a list whose base is `name` may hold: every concrete class marked
        with the behaviour macro that derives from it, or is it, in the order of ordered().
        Empty unless at least one derives from it."""
        def derives(t):
            base = t.base
            while base in self.types:
                if base == name:
                    return True
                base = self.types[base].base
            return False

        types = self.ordered()
        if not any(t.behavior and derives(t) for t in types):
            return []
        return [t.name for t in types
                if t.behavior and not t.abstract and (t.name == name or derives(t))]

    def render(self, sources, includes):
        lines = [f"// Generated by abm-gen from {', '.join(sources)}; do not edit.",
                 "#pragma once"]
        lines += [f'#include "{h}"' for h in includes]
        types = self.ordered()
        subtypes = {t.name: self.subtypes(t.name) for t in types}
        if any(subtypes.values()):
            lines.append("#include <tuple>")
        lines += ['#include "abmio/schema.h"', "", "namespace abmio {"]
        used = list(dict.fromkeys(m.enum for t in types for m in t.members if m.enum))
        for e in used:
            # Guarded: a model's generated header and its simulator's may both
            # describe the same enumeration.
            guard = "ABMIO_ENUM_TRAITS_" + e.replace("::", "_")
            lines += ["", f"#ifndef {guard}", f"#define {guard}", "template <>",
                      f"struct EnumTraits<{e}> {{",
                      f"  static constexpr std::array<Enumerator, {len(self.enums[e])}> "
                      "kEnumerators = {{"]
            lines += [f'      {{"{n}", {v}}},' for n, v in self.enums[e]]
            lines += ["  }};", "};", "#endif"]
        for t in types:
            lines += ["", "template <>", f"struct TypeTraits<{t.name}> {{",
                      f'  static constexpr const char* kName = "{t.name}";',
                      f"  static constexpr uint32_t kVersion = {t.version};",
                      f"  using Base = {t.base or 'void'};"]
            if subtypes[t.name]:
                # The behaviours a list of this base may hold (abmio/visit.h).
                lines.append("  using Subtypes = std::tuple<")
                lines += [f"      {n}," for n in subtypes[t.name][:-1]]
                lines.append(f"      {subtypes[t.name][-1]}>;")
            lines.append("  template <class V>")
            if not t.members:
                lines += ["  static void Visit(V&) {}", "};"]
                continue
            lines.append("  static void Visit(V& v) {")
            for m in t.members:
                spec = f'Field("{m.field}")'
                if m.unit:
                    spec += f'.Unit("{m.unit}")'
                if m.doc:
                    spec += f".Doc({cpp_string(m.doc)})"
                if m.roles is not None:
                    spec += f".Roles({' | '.join(ROLES[r] for r in m.roles) or 'Role::kNone'})"
                lines.append(f"    v({spec}, &{t.name}::{m.member});")
            lines += ["  }", "};"]
        lines += ["", "}  // namespace abmio", ""]
        return "\n".join(lines)


def cpp_string(text):
    """`text` as a C++ string literal; UTF-8 stays as it is."""
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'


def merge_side_files(paths, strip_suffix="_"):
    """One side file from several; a field set in two of them, by its field name or by its
    C++ member name, is refused. Within one file, apply_side_file refuses it."""
    import yaml
    merged, where = {}, {}
    for path in paths:
        with open(path, encoding="utf-8") as f:
            side = yaml.safe_load(f) or {}
        for type_name, fields in side.items():
            into = merged.setdefault(type_name, {})
            for name, props in (fields or {}).items():
                key = (type_name, field_name(name, strip_suffix))
                if key in where and where[key] != path:
                    raise GeneratorError(f"side files {where[key]} and {path} both set "
                                         f"{type_name}.{key[1]}")
                where[key] = path
                into[name] = props
    return merged


def depfile_path(path):
    """A path as Make and Ninja read it in a depfile."""
    return path.replace("\\", "/").replace(" ", "\\ ").replace("#", "\\#").replace("$", "$$")


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    extra = []
    if "--" in argv:
        i = argv.index("--")
        argv, extra = argv[:i], argv[i + 1:]
    p = argparse.ArgumentParser(description="Writes abmio::TypeTraits specialisations "
                                            "from C++ headers (docs/GENERATOR.md).")
    p.add_argument("headers", nargs="+")
    p.add_argument("--out", required=True)
    p.add_argument("--side", action="append", default=[],
                   help="YAML file with units, documentation, roles and omissions per field; may be "
                        "repeated, but a field may be set in one file only")
    p.add_argument("--include", action="append", default=None,
                   help="header to include in the output (default: each input header's name)")
    p.add_argument("--compile-commands")
    p.add_argument("--depfile", help="write the files read, as a Make or Ninja depfile")
    p.add_argument("--agent-macro", default="BDM_AGENT_HEADER")
    p.add_argument("--behavior-macro", default="BDM_BEHAVIOR_HEADER")
    p.add_argument("--strip-suffix", default="_")
    p.add_argument("--std", default="c++17")
    p.add_argument("--cxx", default=os.environ.get("CXX", "c++"))
    a = p.parse_args(argv)
    flags = [f"-std={a.std}"] + [f"-isystem{d}" for d in system_include_dirs(a.cxx)]
    if a.compile_commands:
        flags += flags_from_compile_commands(a.compile_commands)
    flags += extra
    gen = Generator(flags, a.agent_macro, a.behavior_macro, a.strip_suffix)
    try:
        for h in a.headers:
            gen.parse(h)
        if a.side:
            gen.apply_side_file(merge_side_files(a.side, a.strip_suffix))
        gen.check()
    except GeneratorError as e:
        print(f"abm-gen: {e}", file=sys.stderr)
        return 1
    for w in gen.warnings():
        print(f"abm-gen: warning: {w}", file=sys.stderr)
    text = gen.render([os.path.basename(h) for h in a.headers],
                      a.include if a.include is not None else [os.path.basename(h) for h in a.headers])
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "w", encoding="utf-8") as f:
        f.write(text)
    if a.depfile:
        read = sorted(gen.read | {os.path.realpath(s) for s in a.side})
        with open(a.depfile, "w") as f:
            f.write(depfile_path(a.out) + ":" + "".join(f" \\\n  {depfile_path(r)}" for r in read)
                    + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
