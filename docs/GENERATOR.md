# abm-gen: generating type descriptions from C++ headers

`abm-gen` writes the `abmio::TypeTraits` specialisations of a simulator's agent and behaviour types
(`docs/INTEGRATION.md`, "How a simulator describes its types") from the simulator's C++ headers, so that a
model's types are described without anyone writing their visit functions by hand. It was milestone 1's
issue #9; issue #10 validated it on BioDynaMo's classes, and CI repeats that check on every change
(*BioDynaMo's own classes*, below).

## What it produces

For every agent or behaviour class it finds, one specialisation:

```cpp
template <>
struct abmio::TypeTraits<bdm::Cell> {
  static constexpr const char* kName = "bdm::Cell";
  static constexpr uint32_t kVersion = 1;
  using Base = bdm::Agent;
  template <class V>
  static void Visit(V& v) {
    v(Field("position").Unit("um"), &bdm::Cell::position_);
    v(Field("tractor_force"), &bdm::Cell::tractor_force_);
    v(Field("diameter").Unit("um"), &bdm::Cell::diameter_);
    // ...
  }
};
```

and, before them, one `abmio::EnumTraits` for each enumeration a described member has, with its
enumerators' names and values as the header defines them:

```cpp
#ifndef ABMIO_ENUM_TRAITS_bdm_InteractionMode
#define ABMIO_ENUM_TRAITS_bdm_InteractionMode
template <>
struct abmio::EnumTraits<bdm::InteractionMode> {
  static constexpr std::array<Enumerator, 3> kEnumerators = {{
      {"kAdditive", 0},
      {"kExponential", 1},
      {"kLogistic", 2},
  }};
};
#endif
```

all in one header per model, which the model's build includes. The guard lets a model's generated header
and BioDynaMo's describe the same enumeration in one translation unit.

## How it finds the types

`abm-gen` is written in Python and parses the headers with Clang (`libclang`, packaged on conda-forge and
PyPI), using the project's own compile flags, taken from `compile_commands.json` or given on the command line.
It keeps the parser's record of macro uses:

- a class is an **agent** if `BDM_AGENT_HEADER(class, base, version)` appears in its body, and a
  **behaviour** if `BDM_BEHAVIOR_HEADER` does;
- the **qualified name** comes from the parser; the **base type** from the macro, checked against the class's
  base specifier; the **schema version** from the macro's class version, which BioDynaMo already increments
  when a class's members change.

The macro names are configuration: another simulator names its own.

## Members

- Data members are visited in declaration order; static members are skipped.
- A member's **field name** is its name without BioDynaMo's trailing underscore: `position_` becomes
  `position` (the suffix is `--strip-suffix`, `_` by default; [RATIONALE.md](RATIONALE.md), entry 19).
  Two members of a type and its bases that would share a field name, such as `foo` and `foo_`, or a
  member that shadows one of its base's, are refused with both named, unless the side file omits one.
- Members marked **transient** with `//!` after the declaration, such as an agent's lock, are left out:
  they are never stored or sent, and some of them, such as `Spinlock`, could not be described anyway. The
  parser does not always attach trailing comments to declarations, so `abm-gen` reads the marker from the
  source line.
- A **`const` member**, or an array of `const` elements, is refused by name unless the side file omits it: a checkpoint could not be read back
  into it. A member marked `//!` may be `const`.
- **Roles** default to all three (*checkpoint*, *exchange*, *export*). A side file can narrow them per field.
- A member whose type is an **enumeration**, directly or through an alias, is stored as its underlying
  integer; its enumerators are recorded with the field and checked on resume (INTEGRATION.md). A member of an
  unnamed enumeration, or of one only declared in what was parsed, is refused with its name unless the side
  file omits it; an omitted member's enumeration gets no `EnumTraits`.

## Types: the customisation point

`abm-gen` does not interpret member types. It emits a pointer to each member, and the compiler works out the
member's shape through `ShapeOf` in `abmio/schema.h`: arithmetic types, fixed arrays, `std::array`,
`std::vector`, `std::string`, described types, lists of pointers to described types, and `std::map` and
`std::unordered_map` from integer keys to scalars or fixed arrays are known.

A simulator's own types are declared once, in its adapter, by specialising `abmio::FieldTraits`. For
BioDynaMo they are in `abmio/biodynamo.h`, installed with abm-io and included after BioDynaMo's headers:

| Type | Declared as |
| --- | --- |
| `Real3` (`MathArray<real_t, 3>`) | an array of three floating-point elements |
| `AgentUid` | a reference to an agent, as a 64-bit agent identifier: index low, reuse counter high, as BioDynaMo converts it; null is all ones |
| `AgentPointer<T>` | a reference to an agent, as the identifier of the agent it points to; null as the null identifier |
| `InlineVector<Behavior*, N>` | a polymorphic list of behaviours, with `Size`, `At` and `Append` |
| `DiffusionGrid*` | a 32-bit integer, the grid's continuum identifier; null as -1. Not a reference: grids are not agents |
| `ScalarField*`, `VectorField*`, `Continuum*` | the same, for a continuum that need not be a grid, such as a formula. What the continuum holds, a clock of its own for instance, is not stored with the pointer, and has to be restored by whoever makes it |
| `boost::numeric::ublas::vector<T>` | a variable number of elements, with `Size`, `At` and `Resize` (with `USE_BOOST`) |

A `std::vector` of such a scalar, as `NeuronSoma::daughters_` (`std::vector<AgentPointer<NeuriteElement>>`)
is, needs nothing more: the library stores it as a variable number of the scalar's stored elements, here agent
identifiers.

A declared scalar is read and written either through `At`, or through `Load` and `Store` when it is stored
converted, as references and the grid pointer are. Two of BioDynaMo's look objects up on `Store`: an
`AgentPointer` in BioDynaMo's direct mode resolves its agent, and a `DiffusionGrid*` or another pointer to a continuum
its continuum, both through the active simulation, so on restore what they name must exist first, the continua under the
identifiers they had when written. Both look up only when the stored value differs from the member's, so
writing a checkpoint looks nothing up. Ordering the restore is the fork's runtime glue (decision 15).

The base of a polymorphic list also needs the concrete types that may appear in it, as `using Subtypes =
std::tuple<…>` in its specialisation. `abm-gen` writes it for every described type from which a class
marked with the behaviour macro derives: the concrete behaviour classes deriving from it, and the type
itself if it is one, in the order the header describes them. A class with a pure virtual function is left
out, since a list cannot be rebuilt with it. For BioDynaMo this is `bdm::Behavior`, with BioDynaMo's
behaviours and the model's together:

```cpp
  using Subtypes = std::tuple<
      bdm::GrowthDivision,
      model::Pulse>;
```

The list holds only the behaviours in what `abm-gen` was given, and a checkpoint holding any other is
refused on reading, by name. So `abm-gen` is to be given every header whose behaviours a model may attach,
BioDynaMo's included, which the build step of the adapter (issue #19) is to do.

`real_t` needs nothing: it is `double` or `float`, whichever BioDynaMo was built with. A member of a type
neither known nor declared fails to compile, at the generated line that names the field.

## Access to private members

BioDynaMo's members are private or protected. The fork befriends the generated specialisations since its
commit `11a220f` (8 December 2026): `core/util/abmio_friend.h` declares `abmio::TypeTraits` and defines
`BDM_ABMIO_FRIEND`, used by `Agent`, `Behavior`, `BDM_AGENT_HEADER` and `BDM_BEHAVIOR_HEADER`; user models
need no change. The fork declares the template itself so as not to depend on abm-io, so its declaration and
the one in `abmio/schema.h` must stay identical: that declaration is part of the interface the two
repositories share, and changes only by a pair of pull requests. CI compiles the generated description
against the fork's headers with either declaration first (see *Testing*).

## Units and roles: the side file

C++ headers carry no units, so an optional side file per simulator or model supplies them, and narrows roles
where needed:

```yaml
bdm::Cell:
  position: {unit: um}
  diameter: {unit: um}
  volume: {unit: um3}
```

`doc` says in words what a field means, for whoever opens the file ([INTEGRATION.md](INTEGRATION.md), *Fields*):

```yaml
bdm::Cell:
  volume:
    unit: um3
    doc: "Kept equal to that of a sphere of the cell's diameter: π d³ / 6."
```

It is not taken from comments in the headers: those speak to programmers, and may say anything. A type's own
documentation cannot be given in a side file yet, only in a hand-written description (`kDoc`).

A field without an entry has no unit and all roles. Units are recorded, never converted. An entry may
name the field (`volume`) or the C++ member (`volume_`); naming the same one both ways, in one file or in
two, is refused.

`omit: true` leaves a member out of the description altogether, for members that are code rather than
state, such as a `std::function` holding a model's equations: no file can hold a C++ closure, and its type
has no shape. A field with no roles (`roles: []`) is different: it is still described, so its type must
have a shape. The simulator restores an omitted member itself; for BioDynaMo's behaviours that hold
equations, the plan is that the behaviour stores a name for each function, which is stored like any other
field, and the model registers its functions by name before restoring.

```yaml
bdm::GeneRegulation:
  first_derivatives: {omit: true}
```

## Running it

`abm-gen` needs Python 3 with the `libclang` and `PyYAML` packages: `pip install -r
tools/abm-gen/requirements.txt` installs the versions CI uses, checked by hash.

```
python3 tools/abm-gen/abm_gen.py --out generated.h [--side units.yaml ...] [--include header.h ...]
    [--depfile generated.h.d] [--compile-commands build/compile_commands.json] header.h ...
    [-- compiler flags]
```

`--side` may be given more than once, as the build step gives BioDynaMo's side file and the model's; a
field set in two of them is refused, naming both files. `--depfile` writes every file the parser read, and
the side files, as a Make or Ninja depfile, so that a build regenerates the output when any of them changes.

It asks the C++ compiler (`--cxx`, by default `$CXX`) for its include directories, which libclang needs,
and reports errors with the class and member concerned: a macro naming the wrong base, a class template, an
unknown entry in the side file, or a header that does not parse, naming the file the error is in.

On headers that reach the compiler's intrinsics, as BioDynaMo's `RegulatoryNetwork` does through Boost,
`--cxx` must be a Clang of libclang's major version (18 with the pinned package): GCC's intrinsic headers
define functions that Clang treats as built in, and do not parse. The miniature BioDynaMo in
`tests/generator` parses with either compiler.

**Which libclang.** 18 is what `requirements.txt` pins, since it is the newest in the `libclang` package on PyPI; it is not a limit.
On 2 January 2027, with conda-forge's `python-clang` and the Clang of the same version, 19, 20, 21, 22 and 23 gave the same
output as 18 on BioDynaMo's classes, to the byte, with GCC 15.3's C++ library. CI runs 18 and 23. So:

- **Where the project is built with Clang**, as on macOS, install `python-clang` of that Clang's major version, and there is one compiler.
- **Where it is built with GCC**, `abm-gen` needs a Clang beside it, for that Clang's own headers only: `CXX` in the build step, or
  `--cxx`, names it, and nothing of the project is compiled with it. Tried the same day: GCC's list of include directories, with Clang's
  own headers in the place of GCC's intrinsic ones, gives the same output too. `abm-gen` could do this by itself and need those headers and no compiler;
  not built.

## BioDynaMo's own classes

`abm-gen` describes BioDynaMo's ten agent and behaviour classes and their two bases, twelve types, from the
fork's headers alone, through `abmio_biodynamo_descriptions` (`scripts/abm-gen-biodynamo.sh`, at the
commit in `tests/generator/biodynamo/FORK_COMMIT`). The output, checked by hand against the headers, is
`tests/generator/biodynamo/expected.txt`. Most members have a shape already, given the adapter's types
above. Seven do not, and an eighth needs a check; how each is handled was decided on 22 November 2026. A ninth was found by the fork on
2 January 2027, and is the last row:

| Member | What it is | Handled by |
| --- | --- | --- |
| `GeneRegulation::first_derivatives_`, `RegulatoryNetwork::rhs_`, `jacob_`, `out_` | the model's equations, as `std::function` | omitted (BioDynaMo's side file, `tools/abm-gen/biodynamo/side.yaml`); the behaviour is to store a name per function, and the model registers its functions by name before restoring |
| `Secretion::mode_`, `RegulatoryNetwork::method_` | enumerations | stored as the underlying integer, with the enumerator names that `abm-gen` reads from the header, so that a reordered enumeration is caught on resume. `abm-gen` writes `abmio::EnumTraits` for `bdm::InteractionMode` and `bdm::ODE_solver` |
| `Chemotaxis::dgrid_`, `Secretion::dgrid_` | a pointer to a diffusion grid | stored as the grid's continuum identifier (`abmio/biodynamo.h`), with a table of identifiers and substance names once per checkpoint (the fork's glue); looked up through the resource manager on restore |
| `RegulatoryNetwork::current_species_`, `previous_species_` | Boost uBLAS vectors | the adapter's `FieldTraits`, as variable-size arrays (`abmio/biodynamo.h`); see below |
| `NeuronSoma::daughters_coord_` | `std::unordered_map<AgentUid, Real3>` | a map in the library (#86): keys and values with offsets, sorted by key so that files stay identical in bytes; the soma only looks entries up, so the order does not matter on restore. Its key and value need nothing beyond the adapter's types above |
| `Agent::box_idx_` | the agent's box in the process's grid | to be checked: every environment update sets it from the position, so it is probably transient, and it must never travel to another process |
| `StatelessBehavior::fptr_` | the behaviour itself, as a pointer to a function | marked `//!`, and so left out without a word until the warning below existed, although the class's own `Streamer` stores it, as an address, which is good only in a process whose code is loaded at the same place. To be stored by name, as the model's equations are (#87). Until then **a restored `StatelessBehavior` does nothing, and says nothing**: its pointer is null, and `Run` returns |

**First restore in the fork, reported by it on 2 January 2027** (Linux, GCC 15.3, abm-io at `d24168e`): the agents of a small simulation, with all six
behaviours and a neuron, came back equal in every described field, bit for bit. That a restored run then goes on exactly like an uninterrupted
one is still to be shown (#19).

**A warning where `//!` may not mean transient.** `//!` keeps a member out of BioDynaMo's generated input and output, but a class with a
`Streamer` of its own can store it all the same. `abm-gen` leaves such members out as before, and warns, naming the class, the `Streamer`
and the members. `omit: true` in the side file, for a member marked `//!`, says that this is known, and the warning stops; nothing else can be set for
one. It sees a `Streamer` written in a header it reads, in the class or outside it, and not one that is only in a source file. Of
BioDynaMo's twelve types `StatelessBehavior` alone has one, at the fork's `fc34034`.

**An ODE network restores exactly.** BioDynaMo's current backup, as of the fork at `73d53c6` (21 November
2026), does not save `RegulatoryNetwork`'s two species vectors or its solver choice: they sit in a block of
the header that its serialization never sees, so a restored network does not have its ODE state back.
Through abm-io they are stored like any other field, and the adapter's acceptance test, that a restored
run ends exactly like an uninterrupted one, is to cover them (issue #19).

## The build step

The build step and the declarations of BioDynaMo's own types live here; the runtime glue and the
restore test live in the fork (decision 15 of [RATIONALE.md](RATIONALE.md)). `find_package(abmio)` brings
both functions below, from `abmioGenerate.cmake`, and an installation holds what they run:
`share/abmio/abm-gen/abm_gen.py`, its `requirements.txt` and BioDynaMo's side file
(`share/abmio/abm-gen/biodynamo/side.yaml`, from `tools/abm-gen/biodynamo/side.yaml`).

```cmake
abmio_generate_descriptions(<target> HEADERS <header>...
  [SIDE <file>...] [INCLUDES <name>...] [OUTPUT <file>] [OUTPUT_VARIABLE <var>]
  [CXX <compiler>] [STD <c++NN>] [FLAGS <flag>...] [AGENT_MACRO <m>] [BEHAVIOR_MACRO <m>])

abmio_biodynamo_descriptions(<target> BIODYNAMO_INCLUDE_DIR <dir>
  [HEADERS <header>...] [SIDE <file>...] [INCLUDES <name>...] [OUTPUT <file>] [OUTPUT_VARIABLE <var>]
  [CXX <compiler>] [STD <c++NN>] [FLAGS <flag>...])
```

`abmio_generate_descriptions` adds to `<target>` a rule that runs `abm-gen` on `HEADERS` with the target's
own include directories and compile definitions, its dependencies' included, as the target is compiled,
then `FLAGS`; with the target's `CXX_STANDARD` (C++17 without one) unless `STD` says otherwise, and with
`CXX`, by default the project's C++ compiler, for the compiler's include directories. The output,
`OUTPUT` or by default `abmio/<target>/abmio_descriptions.h` in the current binary directory, becomes a
source of the target and its directory an include directory of the target, so the model's code writes
`#include "abmio_descriptions.h"`; `OUTPUT_VARIABLE` receives its path. The output includes `INCLUDES`, or
by default each header by its absolute path. Every header the parser read and every side file is a
dependency, through a depfile where the generator supports one (Ninja and Makefiles; any generator from
CMake 3.21). It runs under `Python3_EXECUTABLE`, or the Python 3 that `find_package(Python3)` finds, and
stops the configuration with the `pip` command to run if `libclang` or `PyYAML` is missing there.

`abmio_biodynamo_descriptions` is the same with BioDynaMo added: BioDynaMo's ten agent and behaviour
headers, found under `BIODYNAMO_INCLUDE_DIR` (the directory holding `core/agent/cell.h`) and included by
their names relative to it; BioDynaMo's side file before the model's `SIDE`; and `abmio/biodynamo.h`,
included last, after BioDynaMo's headers. `HEADERS` are the model's. BioDynaMo's behaviours are always
given, so the list of behaviours holds them and the model's together.

**What the fork calls.** `bdm_add_executable` calls `abmio_biodynamo_descriptions` on the target it
creates, with BioDynaMo's include directory and the model's headers, after the target has BioDynaMo's
include directories and definitions. On headers that reach the compiler's intrinsics (see *Running it*),
`CXX` must be a Clang of libclang's major version. The two functions' names, arguments and outputs are
the interface the two repositories share, and change only by a pair of pull requests.

## Members by name, for other tools (proposed, 26 December 2026)

Not built, and not to be built unless the people who own the tool agree. A standalone VTK exporter for
BioDynaMo (sportokalidis/biodynamo pull request #50, commit `28a4193`, December 2026) finds the members it
writes through BioDynaMo's current class dictionary, asking three things: the class with a given name; a
member's byte offset and type; and the class of a given agent. Since 15 December 2026 abm-io has proposed
that these three questions go through a small interface in BioDynaMo, free of the dictionary, with two
implementations side by side: today's, moved; and one built from the descriptions this generator writes,
compiled only when abm-io is found.

```cpp
class AgentMembers {
 public:
  virtual ~AgentMembers() = default;
  virtual const std::type_info* FindType(const std::string& name) const = 0;  // nullptr if unknown
  virtual bool FindMember(const std::type_info& type, const std::string& member, Member* out) const = 0;
};
```

Agents are dispatched on `std::type_index(typeid(*agent))`. What a `Member` carries is the choice:

- **Option A, an accessor (abm-io's preference).** `Member` holds the name, the scalar type, the number of
  components (1, or N for `MathArray<T, N>`) and a function `double(const Agent*, int component)`. The
  dictionary-backed implementation wraps the offset it already has; the description-backed one wraps the
  pointer to member from `Visit`, after a `static_cast` to the derived class. No byte offset crosses the
  interface. Lookup stays where it is, when the exporter is constructed, so an unknown member still stops a
  run at its start. The cost is one indirect call per agent and member.
- **Option B, offsets.** `Member` keeps its byte offset, and only the two lookups move behind the interface.
  Descriptions hold pointers to members, and `offsetof` is only conditionally supported on polymorphic
  classes such as `bdm::Cell`, so the description-backed side would compute each offset from the first live
  agent of a type; lookup, and the report of an unknown member, would move to the first exported step.

Either way, names follow decision 19: the exporter's settings would accept `diameter` and `diameter_` for
the same member. What abm-io would supply is the description-backed implementation, written against this
generator's `TypeTraits`; the interface and the exporter stay in BioDynaMo, with their owners. The
descriptions also carry units and enumerators, which the exporter could write as metadata; whether its
output later shares the VTKHDF writing planned for abm-io 0.7.0 is the exporter's owners' question.

## Testing

- **In abm-io's CI:** `tests/generator` holds a miniature BioDynaMo (its macros, its own types, classes with
  private, static and transient members, enumerations, and a model in a header of its own) with the expected output. The
  Python tests compare the output and check every error; a C++ test compiles the generated header and checks
  that it describes a valid schema and drives the data visitors. `-DABMIO_BUILD_GENERATOR_TESTS=ON` builds
  them; the CI job "Generator (abm-gen)" runs them.
- **The build step:** abm-io's own generator test runs `abm-gen` through `abmio_generate_descriptions`; the
  CI job "Install and find_package" runs it from an installation, on the same miniature BioDynaMo
  (`tests/install`, `-DCONSUMER_GENERATOR=ON`), and checks that editing a header the parser read
  regenerates the output.
- **On BioDynaMo's headers, in abm-io's CI (issue #10):** the job "abm-gen on BioDynaMo's classes" of the
  Conda workflow fetches the fork's `src/` at the pinned commit, takes the headers of BioDynaMo's current
  dependencies and a Clang from conda-forge, and runs `abmio_biodynamo_descriptions` on a target standing
  in for one of `bdm_add_executable`'s (`tests/generator/biodynamo/CMakeLists.txt`). It compares the
  output with `tests/generator/biodynamo/expected.txt`, and compiles it against the fork's headers, linking
  nothing (`tests/generator/biodynamo/compile_check.cc`), once with the fork's declaration of
  `abmio::TypeTraits` first and once with abm-io's: this fails if the fork stops befriending a described class or if the two
  declarations differ. With `abmio/biodynamo.h` it also writes and reads a checkpoint table of each agent
  class, which instantiates every visit function and every behaviour in the list: a member whose type has
  no shape fails there. That is how `NeuronSoma::daughters_`, a vector of agent pointers, was found to
  need the library's vectors of declared scalars (13 December 2026).
  Moving the pin means regenerating that file (`scripts/abm-gen-biodynamo.sh BDM_DIR OUT`) and checking the
  difference by hand.
- **Later, against a built BioDynaMo:** the generated header must compile there, and the classes in its
  demos and tests are described as well. That belongs with the adapter (issue #19).
