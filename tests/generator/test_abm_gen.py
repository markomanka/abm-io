# SPDX-License-Identifier: Apache-2.0
"""Tests of abm-gen on the miniature BioDynaMo in this folder."""
import contextlib
import io
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(ROOT, "tools", "abm-gen"))
import abm_gen  # noqa: E402

INCLUDES = ["-I" + os.path.join(ROOT, "include"), "-I" + HERE]
BDM = os.path.join(HERE, "bdm_like.h")
MODEL = os.path.join(HERE, "my_model.h")
SIDE = os.path.join(HERE, "units.yaml")


def generate(headers, side=None, includes=None):
    out = os.path.join(tempfile.mkdtemp(), "generated.h")
    argv = ["--out", out]
    if side:
        argv += ["--side", side]
    for h in includes or []:
        argv += ["--include", h]
    rc = abm_gen.main(argv + headers + ["--"] + INCLUDES)
    with open(out, encoding="utf-8") if rc == 0 else open(os.devnull) as f:
        return rc, f.read()


def generator():
    flags = ["-std=c++17"] + ["-isystem" + d for d in abm_gen.system_include_dirs(
        os.environ.get("CXX", "c++"))] + INCLUDES
    return abm_gen.Generator(flags)


def header(text):
    path = os.path.join(tempfile.mkdtemp(), "case.h")
    with open(path, "w") as f:
        f.write('#include "bdm_like.h"\n' + text)
    return path


def section(text, type_name):
    start = text.index(f"struct TypeTraits<{type_name}>")
    return text[start:text.index("};", start)]


class Generated(unittest.TestCase):
    def test_matches_the_expected_header(self):
        rc, text = generate([BDM, MODEL], SIDE, ["bdm_like.h", "my_model.h", "bdm_adapter.h"])
        self.assertEqual(rc, 0)
        with open(os.path.join(HERE, "expected_generated.txt"), encoding="utf-8") as f:
            self.assertEqual(text, f.read())

    def test_a_models_base_keeps_its_own_version(self):
        rc, text = generate([MODEL])  # bdm::Cell is defined in another header
        self.assertEqual(rc, 0)
        self.assertIn("kVersion = 4;", section(text, "bdm::Cell"))
        self.assertIn("using Base = bdm::Agent;", section(text, "bdm::Cell"))
        self.assertIn("using Base = void;", section(text, "bdm::Agent"))
        self.assertNotIn("bdm::GrowthDivision", text)  # not in the model's chain

    def test_transient_and_static_members_are_left_out(self):
        rc, text = generate([BDM, MODEL])
        self.assertEqual(rc, 0)
        for member in ("lock_", "is_static_", "cached_pressure_", "instances_", "kDimensions"):
            self.assertNotIn("::" + member, text)
        self.assertIn('v(Field("box_idx"), &bdm::Agent::box_idx_);', text)


class Errors(unittest.TestCase):
    def setUp(self):
        self.gen = generator()
        self.gen.parse(BDM)

    def side_error(self, side):
        with self.assertRaises(abm_gen.GeneratorError) as e:
            self.gen.apply_side_file(side)
        return str(e.exception)

    def test_side_file_mistakes(self):
        self.assertIn("no described type bdm::Missing", self.side_error({"bdm::Missing": {}}))
        self.assertIn("has no field radius", self.side_error({"bdm::Cell": {"radius": {}}}))
        self.assertIn("unknown keys ['units']",
                      self.side_error({"bdm::Cell": {"volume": {"units": "um3"}}}))
        self.assertIn("unknown roles ['send']",
                      self.side_error({"bdm::Cell": {"volume": {"roles": ["send"]}}}))

    def test_a_side_file_may_name_the_cpp_member(self):
        self.gen.apply_side_file({"bdm::Cell": {"volume_": {"unit": "um3"}}})
        text = self.gen.render(["bdm_like.h"], ["bdm_like.h"])
        self.assertIn('v(Field("volume").Unit("um3"), &bdm::Cell::volume_);', text)

    def test_a_field_set_twice_in_one_side_file_is_refused(self):
        self.assertIn("bdm::Cell.volume is set twice, as volume and as volume_",
                      self.side_error({"bdm::Cell": {"volume": {"unit": "um3"},
                                                     "volume_": {"unit": "um3"}}}))

    def test_members_sharing_a_field_name_are_refused_unless_one_is_omitted(self):
        path = header("namespace bdm {\nclass X : public Agent {\n  BDM_AGENT_HEADER(X, Agent, 1);\n"
                      "  double foo = 0;\n  double foo_ = 0;\n  double uid_ = 0;\n};\n}\n")
        gen = generator()
        gen.parse(path)
        with self.assertRaises(abm_gen.GeneratorError) as e:
            gen.check()
        self.assertIn("bdm::X: bdm::X::foo and bdm::X::foo_ both have field name foo", str(e.exception))
        self.assertIn("bdm::X: bdm::X::uid_ and bdm::Agent::uid_ both have field name uid",
                      str(e.exception))
        gen = generator()
        gen.parse(path)
        gen.apply_side_file({"bdm::X": {"foo_": {"omit": True}, "uid_": {"omit": True}}})
        gen.check()

    def test_const_members_are_refused_by_name_unless_omitted(self):
        path = header("namespace bdm {\nusing Fixed = const double;\nclass X : public Agent {\n"
                      "  BDM_AGENT_HEADER(X, Agent, 1);\n  const double a_ = 1;\n"
                      "  Fixed b_ = 1;\n  const int c_[2] = {1, 2};\n"
                      "  const X* other_;\n  static const int kN = 3;\n"
                      "  const int cache_ = 0;  //!\n};\n}\n")
        gen = generator()
        gen.parse(path)
        with self.assertRaises(abm_gen.GeneratorError) as e:
            gen.check()
        said = str(e.exception).splitlines()
        self.assertEqual([s.split(" ")[0] for s in said],
                         ["bdm::X::a_", "bdm::X::b_", "bdm::X::c_"])
        self.assertIn("is const, so a checkpoint cannot be read back into it", said[0])
        gen.apply_side_file({"bdm::X": {f: {"omit": True} for f in "abc"}})
        gen.check()

    def test_omitted_fields_are_left_out(self):
        self.gen.apply_side_file({"bdm::Cell": {"volume": {"omit": True}}})
        cell = next(t for t in self.gen.types.values() if t.name == "bdm::Cell")
        self.assertNotIn("volume", [m.field for m in cell.members])
        self.assertIn("omit takes only true",
                      self.side_error({"bdm::Cell": {"diameter": {"omit": False}}}))
        self.assertIn("an omitted field takes no unit, roles or doc",
                      self.side_error({"bdm::Cell": {"diameter": {"omit": True, "unit": "um"}}}))

    def test_documentation_becomes_a_string_literal(self):
        self.gen.apply_side_file({"bdm::Cell": {
            "volume": {"doc": 'a "b" \\ c\nd µ '}, "diameter": {"doc": None}}})
        text = self.gen.render(["bdm_like.h"], ["bdm_like.h"])
        self.assertIn('Field("volume").Doc("a \\"b\\" \\\\ c\\nd µ")', text)
        self.assertIn('Field("diameter"),', text)
        self.assertIn("doc has a control character",
                      self.side_error({"bdm::Cell": {"diameter": {"doc": "a\tb"}}}))

    def test_roles_can_be_none(self):
        self.gen.apply_side_file({"bdm::Cell": {"volume": {"roles": []}}})
        text = self.gen.render(["bdm_like.h"], ["bdm_like.h"])
        self.assertIn('Field("volume").Roles(Role::kNone)', text)

    def test_a_wrong_base_in_the_macro(self):
        with self.assertRaises(abm_gen.GeneratorError) as e:
            generator().parse(header(
                "namespace bdm {\nclass X : public Agent {\n  BDM_AGENT_HEADER(X, Cell, 1);\n};\n}\n"))
        self.assertIn("the macro names base Cell, but the class derives from bdm::Agent",
                      str(e.exception))

    def test_a_base_in_the_macro_without_a_base_class(self):
        with self.assertRaises(abm_gen.GeneratorError) as e:
            generator().parse(header("namespace bdm {\nclass Y {\n  BDM_AGENT_HEADER(Y, Agent, 1);\n};\n}\n"))
        self.assertIn("but the class has no base class", str(e.exception))

    def test_parse_errors_are_reported(self):
        with self.assertRaises(abm_gen.GeneratorError) as e:
            generator().parse(header("class Z : public bdm::Agent { int x_ };\n"))
        self.assertIn("case.h", str(e.exception))

    def test_parse_errors_name_the_file_they_are_in(self):
        broken = header("class W { int w_ };\n")
        with self.assertRaises(abm_gen.GeneratorError) as e:
            generator().parse(header(f'#include "{broken}"\n'))
        self.assertIn(broken + ": 2:", str(e.exception))

    def test_class_templates_are_refused(self):
        with self.assertRaises(abm_gen.GeneratorError) as e:
            generator().parse(header("template <class T>\nclass W : public bdm::Agent {\n"
                                     "  BDM_AGENT_HEADER(W, Agent, 1);\n};\n"))
        self.assertIn("class templates are not supported", str(e.exception))


class Subtypes(unittest.TestCase):
    CASE = ("namespace bdm {\n"
            "class Timed : public Behavior {\n  BDM_BEHAVIOR_HEADER(Timed, Behavior, 1);\n"
            " public:\n  virtual void Run() = 0;\n};\n"
            "class Leaf : public Timed {\n  BDM_BEHAVIOR_HEADER(Leaf, Timed, 1);\n"
            " public:\n  void Run() override {}\n};\n"
            "class Other : public Behavior {\n  BDM_BEHAVIOR_HEADER(Other, Behavior, 1);\n};\n"
            "}\n")

    def render(self, text):
        gen = generator()
        gen.parse(header(text))
        return gen.render(["case.h"], ["case.h"])

    def test_concrete_behaviours_are_listed_under_each_base_they_derive_from(self):
        text = self.render(self.CASE)
        self.assertIn("#include <tuple>", text)
        # Timed is abstract: listed under no base, its own list holds only Leaf.
        self.assertIn("using Subtypes = std::tuple<\n      bdm::Leaf,\n      bdm::Other>;",
                      section(text, "bdm::Behavior"))
        self.assertIn("using Subtypes = std::tuple<\n      bdm::Leaf>;", section(text, "bdm::Timed"))
        # A behaviour nothing derives from, and agents, have no Subtypes.
        self.assertNotIn("Subtypes", section(text, "bdm::Leaf"))
        self.assertNotIn("Subtypes", section(text, "bdm::Other"))

    def test_the_simulators_behaviours_alone_and_none_without_behaviours(self):
        rc, text = generate([BDM])
        self.assertEqual(rc, 0)
        self.assertIn("using Subtypes = std::tuple<\n      bdm::GrowthDivision>;",
                      section(text, "bdm::Behavior"))
        text = self.render("namespace bdm {\nclass X : public Agent {\n"
                           "  BDM_AGENT_HEADER(X, Agent, 1);\n};\n}\n")
        self.assertNotIn("Subtypes", text)
        self.assertNotIn("#include <tuple>", text)


class Enumerations(unittest.TestCase):
    def test_one_specialisation_per_enumeration_and_none_for_omitted_members(self):
        path = header("namespace bdm {\nenum class Mode { kA, kB };\nusing M = Mode;\n"
                      "class X : public Agent {\n  BDM_AGENT_HEADER(X, Agent, 1);\n"
                      "  Mode first_;\n  M second_;\n  enum class Hidden { kC } hidden_;\n};\n}\n")
        gen = generator()
        gen.parse(path)
        gen.apply_side_file({"bdm::X": {"hidden": {"omit": True}}})
        text = gen.render(["case.h"], ["case.h"])
        self.assertEqual(text.count("struct EnumTraits<bdm::Mode>"), 1)
        self.assertNotIn("Hidden", text)

    def test_unnamed_and_undefined_enumerations_are_refused_unless_omitted(self):
        for body, field_name, message in (
                ("enum { kA } anonymous_;", "anonymous", "bdm::X::anonymous_: an unnamed enumeration"),
                ("enum class Later : int;\n  Later later_;", "later",
                 "bdm::X::later_: bdm::X::Later is declared but not defined")):
            path = header("namespace bdm {\nclass X : public Agent {\n"
                          f"  BDM_AGENT_HEADER(X, Agent, 1);\n  {body}\n}};\n}}\n")
            gen = generator()
            gen.parse(path)
            with self.assertRaises(abm_gen.GeneratorError) as e:
                gen.check()
            self.assertIn(message, str(e.exception))
            gen = generator()
            gen.parse(path)
            gen.apply_side_file({"bdm::X": {field_name: {"omit": True}}})
            gen.check()


class BuildStep(unittest.TestCase):
    """What the build step (cmake/abmioGenerate.cmake) relies on."""

    def side(self, text):
        path = os.path.join(tempfile.mkdtemp(), "side.yaml")
        with open(path, "w") as f:
            f.write(text)
        return path

    def test_side_files_are_merged(self):
        cell = self.side("bdm::Cell:\n  volume: {unit: um3}\n")
        model = self.side("bdm::Cell:\n  diameter: {unit: um}\n")
        merged = abm_gen.merge_side_files([cell, model])
        self.assertEqual(merged, {"bdm::Cell": {"volume": {"unit": "um3"},
                                                "diameter": {"unit": "um"}}})

    def test_a_field_set_in_two_side_files_is_refused(self):
        a = self.side("bdm::Cell:\n  volume: {unit: um3}\n")
        b = self.side("bdm::Cell:\n  volume: {omit: true}\n")
        with self.assertRaises(abm_gen.GeneratorError) as e:
            abm_gen.merge_side_files([a, b])
        self.assertIn(f"side files {a} and {b} both set bdm::Cell.volume", str(e.exception))

    def test_a_field_named_two_ways_in_two_side_files_is_refused(self):
        a = self.side("bdm::Cell:\n  volume: {unit: um3}\n")
        b = self.side("bdm::Cell:\n  volume_: {omit: true}\n")
        with self.assertRaises(abm_gen.GeneratorError) as e:
            abm_gen.merge_side_files([a, b])
        self.assertIn(f"side files {a} and {b} both set bdm::Cell.volume", str(e.exception))

    def test_a_streamer_that_may_store_a_transient_member_gives_a_warning(self):
        # BioDynaMo's macro declares a Streamer in every class, and one says nothing. The class
        # writes its own outside, as bdm::StatelessBehavior does, or inside.
        text = """
struct TBuffer;
#define DECLARES void Streamer(TBuffer&)
namespace m {
class Plain : public bdm::Behavior {
  BDM_BEHAVIOR_HEADER(Plain, bdm::Behavior, 1);
  DECLARES;
  void (*f_)();  //!
};
class Outside : public bdm::Behavior {
  BDM_BEHAVIOR_HEADER(Outside, bdm::Behavior, 1);
  DECLARES;
  void (*f_)();  //!
  int cache_ = 0;  //!
  double x_ = 0;
};
inline void Outside::Streamer(TBuffer&) { x_ = 1; }
class Inside : public bdm::Behavior {
  BDM_BEHAVIOR_HEADER(Inside, bdm::Behavior, 1);
  void Streamer(TBuffer&);
  int g_ = 0;  //!
};
class Whole : public bdm::Behavior {
  BDM_BEHAVIOR_HEADER(Whole, bdm::Behavior, 1);
  void Streamer(TBuffer&) {}
  double y_ = 0;
};
}  // namespace m
"""
        gen = generator()
        gen.parse(header(text))
        said = gen.warnings()
        self.assertEqual(len(said), 2, said)
        self.assertRegex(said[0], r"^m::Outside has its own Streamer \(case\.h:\d+\).* f_, cache_,")
        self.assertRegex(said[1], r"^m::Inside .* g_,")
        self.assertNotIn("&m::Outside::f_", gen.render([], []))

        # Acknowledged in the side file, by either name; nothing else may be said of them.
        with self.assertRaisesRegex(abm_gen.GeneratorError, "only omit: true"):
            gen.apply_side_file({"m::Outside": {"f": {"unit": "um"}}})
        gen.apply_side_file({"m::Outside": {"f": {"omit": True}}, "m::Inside": {"g_": {"omit": True}}})
        said = gen.warnings()
        self.assertEqual(len(said), 1, said)
        self.assertIn(" cache_,", said[0])
        gen.apply_side_file({"m::Outside": {"cache": {"omit": True}}})
        self.assertEqual(gen.warnings(), [])

    def test_a_warning_does_not_stop_the_generator(self):
        path = header("""
struct TBuffer;
struct S : bdm::Behavior {
  BDM_BEHAVIOR_HEADER(S, bdm::Behavior, 1);
  void Streamer(TBuffer&);
  int g_ = 0;  //!
};
""")
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            rc, text = generate([path])
        self.assertEqual(rc, 0)
        self.assertIn("abm-gen: warning: S has its own Streamer", err.getvalue())
        self.assertIn("struct TypeTraits<S>", text)

    def test_the_depfile_names_every_header_read_and_the_side_file(self):
        out = os.path.join(tempfile.mkdtemp(), "a dir", "generated.h")
        rc = abm_gen.main(["--out", out, "--side", SIDE, "--depfile", out + ".d", BDM, MODEL,
                           "--"] + INCLUDES)
        self.assertEqual(rc, 0)
        with open(out + ".d") as f:
            text = f.read()
        self.assertTrue(text.startswith(out.replace(" ", "\\ ") + ":"))
        for path in (BDM, MODEL, SIDE, os.path.join(ROOT, "include", "abmio", "schema.h")):
            self.assertIn(os.path.realpath(path).replace(" ", "\\ "), text)


if __name__ == "__main__":
    unittest.main()
