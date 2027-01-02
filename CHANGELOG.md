# Changelog

What each version delivered, the decisions it rests on, and the measurements behind them. Decisions are
numbered as in [docs/RATIONALE.md](docs/RATIONALE.md); measurements are the sections of
[docs/FINDINGS.md](docs/FINDINGS.md). The plan for the numbers themselves is in
[docs/VERSIONS.md](docs/VERSIONS.md).

## Unreleased

- Two refusals that now say what is wrong, suggested by the BioDynaMo fork after describing its demos. A member of a type abm-io does not know
  stops with "abm-io cannot describe this member type" alone, and no longer with an error about `value_type`. `abm-gen` refuses a `const` member by
  name, unless the side file omits it; until now the sign was a failed conversion while compiling the read.
- `abm-gen` warns when it leaves out a member marked `//!` of a class that has its own `Streamer`, since the class may store it all the same. Found by
  the BioDynaMo fork in `bdm::StatelessBehavior`, whose function is to be stored by name (#87). Descriptions are unchanged.
- `environment.yml` takes HDF5 without MPI. Conda may otherwise pick the build with Open MPI, with which abm-io could not be configured with
  HighFive, nor linked against an old C library. Reported by the BioDynaMo fork.
- **Another folder when a checkpoint cannot be saved** (`abmio/save.h`; `docs/SAVE-FAILURES.md`, decisions 8 to 10). A simulator gives
  `CheckpointSaver` a list of folders, a hook that may ask the user when all of them have failed, and a function for messages. A save that fails in
  one folder is made again in the next, and the numbers go on from one folder to another. Every folder is checked when the run starts; one that
  disappears later is passed over, and not created again. For a single process.
- **A restart finds the newest checkpoint of several folders, and waits for one that is missing** (`FindNewest`, `abmio/save.h`), 10 minutes unless
  the simulator sets another limit. It says how far behind the checkpoints at hand are, and stops at the limit: only the simulator's
  hook can make it go on from an older one. Each folder gets a small file, `newest`, a name no checkpoint may have any more.
- **Corrected: a run killed just before a checkpoint became visible could not save that checkpoint again** (`docs/SAVE-FAILURES.md`, decision 11),
  in 0.3 to 0.5.2. `PrepareCheckpoint` refused it as already complete. It is now written over, if its number shows that it was never visible.
- **Checkpoints are numbered; the manifest and `latest` are of format 2.** Both carry a sequence number, one more for each
  checkpoint whatever its step, and the manifest the step and the simulated time too, so that the newest of several folders can
  be told and how far behind an older one is (`docs/SAVE-FAILURES.md`). **Stores written by 0.3 to 0.5.2 are refused**, by name: no simulator had
  used them. The part files are unchanged. `CommitCheckpoint` takes the `SimulationRecord`; `PointerJson` is now `ToJson(Pointer)`.
- **A label for runs that began elsewhere**: `LegacyOrigin` (`abmio/records.h`) makes a lineage row saying that a run was taken over
  from a save made by other means, by what and when; every later checkpoint carries it.
- **Messages, and no unfinished files left behind**: the first part of `docs/SAVE-FAILURES.md` to be built. A simulator
  gives a writer or a reader a function that receives its messages (`CheckpointOptions::notify`, `abmio/notice.h`), and connects it to its
  own log; there is none for the whole process. Without one, warnings and errors go to the standard error stream. A
  `CheckpointWriter` that does not finish, because the disk is full or because it is destroyed before `Close`, now deletes the `.tmp`
  file it was writing, and only that one, and says so. Files and formats are unchanged. Whether abm-io refuses a second
  save at the same time, where HDF5 is not thread-safe, is deferred to the decision on write-behind checkpoints.
- **Decided on 28 December 2026.** When a checkpoint cannot be saved (`docs/SAVE-FAILURES.md`): folders tried in order
  and a hook that may ask; a sequence number in the manifest, and how far behind an older checkpoint is; abm-io deletes only its own
  unfinished file, and says so; at a restart it waits for a missing folder, up to a time limit that
  its warning states, with the option that changes it. For this abm-io gets one channel for messages,
  which a simulator connects to its own log, separately for each writer, reader and save policy. And continuum fields enter checkpoints after the exchange and before visualization
  files (`docs/VERSIONS.md`); a grid attached to tissue without its map will be refused.
- What continuum fields must leave room for (`docs/STRUCTURES.md`), recorded before `/environment` is designed: grids
  attached to tissue that moves, described once with a map to where the tissue is now, and statements of what a field's
  numbers are, checked as units are. A toy of such a grid restarts exactly, right after a new grid and between two
  (`tests/checkpoint_tissue_grid_test.cc`). Proposals. The toy vessel's test follows the model's corrected limit for the delay, against the
  shear of the healthy vessel, and shows that a row added later, unlike a field, stops no older checkpoint.
- **What a field means, in words, beside its unit** (part of #127): `Field::Doc` and, for a type, `kDoc`; `doc` in
  `abm-gen`'s side file. The text goes into `/schema` as `doc`, only where there is some, so files of models without it
  are the same bytes as before and the format version does not change. It is never compared: when a meaning changes, the
  type's version is what must be raised. `abm-gen` now reads side files and writes its output as UTF-8 whatever the
  system's language.
- `docs/STRUCTURES.md` records a first case for a mesh that a simulation changes, the growing wall of an artery in
  ATHEoRyOfeverything: what was decided there on 27 December 2026, a diagram, what a checkpoint must hold, and
  what is open. All but a mesh fits in tables and records of the simulator's own types, as a new test shows in toy
  form (`tests/checkpoint_solver_state_test.cc`): a run stopped between two calls of an outside solver calls it again
  at the same hours, and its ledger of what was added and removed still balances. A value that is not defined is a NaN,
  and comes back as one.
- The documents read against the code on 27 December 2026, and corrected where they had fallen behind. The
  README still gave 0.3 as the version; the contract still called the HDF5 binding undecided and described, in
  the present tense, parts that do not exist. `docs/INTEGRATION.md` now has one place for the state of each
  part, *What is built*, with a list of what is specified and not yet in the library; `SECURITY.md` names all
  four fuzzed decoders and says how a release is corrected; and the checklist for cutting a version includes
  the places that were missed. No code, format or decision changes.
- Read on 26 December 2026 (`docs/FINDINGS.md`, *Other work read*): Gell, whose published cells give the first
  measurement of the byte shuffle on a real model's columns, 21 % fewer bytes in single precision, not enough
  to change decision 17; and Rattle, a proved Rust-like language, not suitable for a library called from C++.
- When no Mac is free (`docs/QUALITY-GATES.md`): jobs that GitHub found no machine for are started again, twice
  at most, and only if nothing really failed; the daily macOS 26 run fails for a real failure or after three
  days without a result, and otherwise says that it did not run; pull requests that change only documentation
  no longer ask for macOS, while pushes to `main` always do. A release still needs a real pass on macOS 26. The platform policy is shared with
  the BioDynaMo fork, which changes with it.
- `docs/SAVE-FAILURES.md`, a proposal of 26 December 2026 for 0.6.0: when a checkpoint cannot be saved, a list
  of folders tried in order and a hook through which the simulator may ask for another place, or for time.
  It records what works today and what makes it harder than a loop. Nothing is built or decided.
- Write-behind checkpoints, first run (`docs/LATENCY.md`, experiment 3; `bench/write_behind.cc`; results in
  `docs/FINDINGS.md`): copying the state and writing it from another thread cuts the simulation's wait from
  0.29 s to 0.03 s per checkpoint of a million cells, restores exactly and loses nothing at exit, for one more
  copy of the state in memory; but on the shared machine used, the steps taken meanwhile were at times half as
  long again, beyond the 10 % fixed beforehand. Not decided until it is run on the dedicated machine; nothing
  in the library changes. Two tests, `write_behind.smoke_*`, check exactness, exit and a killed run.
- Mutation testing with Mull, evaluated (`docs/FINDINGS.md`): the tests noticed 86 % of 1,269 small changes to
  the code; four gaps in the tests, found from the rest, are closed, among them a corrupt message placing a
  behaviour one past its agent's last and the whole text of the schema's JSON. No defect in the library was
  found. Recommended by hand before a release, not as a gate. It does not cover failing writes or a full
  disk; testing those by other means found the defect corrected in 0.5.1.
- Where the road to 1.0.0 stands on 26 December 2026 (`docs/VERSIONS.md`): BioDynaMo's consortium named
  standardised input and output among its priorities for 2027–2029, and merging the fork's v1.7 into
  BioDynaMo's release has begun; abm-io's plan is unchanged. The interface proposed on 15 December 2026 for a
  standalone VTK exporter to look up agent members without BioDynaMo's class dictionary, option A preferred,
  is recorded in `docs/GENERATOR.md`; nothing is built until its owners agree. `docs/FINDINGS.md` records
  what a restart of NEST would take.
- Notes of 15–17 December 2026 (`docs/FINDINGS.md`, *Other work read*): a BioDynaMo model that restarts by
  replay because BioDynaMo's current backup does not store one of its containers, and the state hash it uses,
  a cheap test of exact restarts; a user's request for distributed BioDynaMo (discussion #452); why lookups by
  identifier stay dense; OmniBuf, not adopted. Decision 18's *Open* now records BioDynaMo's free lists of agent
  indices, which keep the agents' next identifier recommended rather than required. `docs/AUTHORING.md` cites
  a second example (Ruscone et al.) and issues #127 and #128.
- `docs/AUTHORING.md`, a design note, of 14 December 2026, on what the descriptions would need so that tools
  above abm-io can be generated from them: documentation text, typed classes in Python read from a file,
  behaviours by name (#87), a trace of what ran, and recorded external decisions, so that a run whose
  behaviours call an oracle that cannot be recomputed still restarts exactly. Nothing is scheduled.
- Field names and C++ member names (decision 19): a side file may name a member as its field (`volume`) or
  as its C++ member (`volume_`), and naming it both ways is refused; `abm-gen` refuses two members of a
  type and its bases that would share a field name, such as `foo` and `foo_` or a member shadowing its
  base's, naming both, unless the side file omits one; until now only the schema check at run time
  caught them. The reasons for dropping BioDynaMo's trailing underscore are now recorded.

## 0.5.2 — 2 January 2027

DOI [10.5281/zenodo.25893567](https://doi.org/10.5281/zenodo.25893567).

One correction to 0.5.1, for those who use abm-io with BioDynaMo. **The descriptions that `abm-gen` writes of BioDynaMo's classes
did not compile with GCC.** The defect is in 0.4.0, 0.5.0 and 0.5.1. It stops the build, so no file was ever written wrongly because of it.

`abmio/biodynamo.h` declared `InlineVector<T*, N>` with `std::size_t N`, where BioDynaMo has `uint16_t`. Clang finds such a declaration
and GCC does not. The BioDynaMo fork found it. CI had compiled the descriptions with Clang only, and the miniature BioDynaMo in the tests had the
same mistake on both sides; CI now compiles them with GCC 14 and 15 too.

The same header now also declares `ScalarField*`, `VectorField*` and `Continuum*`, stored like `DiffusionGrid*`, by the continuum's identifier. A
project that declared one of them itself removes its own declaration. `abm-gen` itself is unchanged, and was tried with libclang 19 to 23,
which give the same output as 18 (`docs/GENERATOR.md`, *Running it*).

Nothing else changes: no format, and nothing in the compiled library. 0.5.0, 0.5.1 and 0.5.2 read each other's files.

**Known limitations:** those of 0.5.1. A run killed just before a checkpoint becomes visible cannot save that checkpoint again until its folder is
deleted by hand; this is corrected for 0.6.0, whose numbered checkpoints make it possible. **0.6.0 will refuse checkpoints written by 0.3.0 to 0.5.2**, so
they are for trying things out, not for keeping.

This version was made on the branch `maint/0.5`, because `main` already held changes to formats and interfaces.

## 0.5.1 — 26 December 2026

DOI [10.5281/zenodo.25660495](https://doi.org/10.5281/zenodo.25660495).

One correction to 0.5.0, which everyone who writes checkpoints should take. **A checkpoint cut short by a
full disk could be accepted**, and `latest` moved to a file that cannot be read. The defect is in 0.3.0,
0.4.0 and 0.5.0.

`CheckpointWriter::Close` ignored HDF5's answer when closing the file, which is when HDF5 writes much of it.
It now has everything written out and checked before the part takes its name, and returns `kIo`
otherwise; the previous checkpoint stays in force, and the state can be saved again, there or elsewhere.
Nothing else changes: neither a format nor an interface, and 0.5.0 and 0.5.1 read each other's files.

**If a store was hit**, its older checkpoints are whole: write the name of the previous one into `latest`
(`{"abmio_pointer": 1, "checkpoint": "…"}`), or restore from it directly.

**Decisions:** entry 10, whose promise this restores. **Measurements:** *A disk that fills up*: with the
size of files limited at 60 points, a part of 1,000 agents was accepted cut at 59 of them, one of 300,000 at 7; after the
correction, at none. New tests cut parts at 41 sizes and fail each write and each `fsync` in turn.

**Known limitations:** those of 0.5.0. HDF5 1.10.10 crashes when a process ends after a file could not be
closed, in its own clean-up; HDF5 2.3.0 does not.

This version was made from the tag `v0.5.0`, on the branch `maint/0.5`, because `main` already held changes
to an interface, which a patch version may not carry.

## 0.5.0 — 13 December 2026

DOI [10.5281/zenodo.25177203](https://doi.org/10.5281/zenodo.25177203).

Structures and identifiers. A checkpoint can hold networks, the extracellular matrix, vessels as
centrelines or a scaffold's lattice, as nodes and segments that keep their identifiers for life and are
checked when written and when read; a model may keep its matrix as a continuum field instead, or both.
Every space of identifiers records its next one, so that a restart no longer reissues the identifier of
an agent or segment removed before the checkpoint. Identifier columns are shuffled before LZ4, which made
them a byte or less a row, and small tables no longer take whole chunks, which had added up to 13 MB of
empty space to every checkpoint.

This version was planned as exchange, for the second time. What arrived after 0.4.0 changed the format
and the interface, which a patch version may not, and the BioDynaMo fork needed a version to ask
`find_package` for; so the plan moved up by one again, and exchange is now 0.6.0 (`docs/VERSIONS.md`).

### Added

- The mock run of `docs/STRUCTURES.md` (#110): `bench/matrix_mock/`, a lattice and a random fibre network of
  3 × 10⁵ to 10⁶ segments remodelled by cuts, deposits and cross-links, written after every round as fields
  on a grid (F), as a structure kind (N3) and as agents with an edge table (N1) through abm-io's own writer.
  It checks exact read-back and resume, and measures bytes, identity, partitions, local queries and what F
  loses; `matrix_mock --quick` runs as the test `matrix_mock.smoke`.
- **Networks in checkpoints** (decision 18; `INTEGRATION.md`, *Structures*): `/structures/<name>` with tables
  `nodes` and `segments`, written by `CheckpointWriter::WriteNetwork` and read by
  `CheckpointReader::ReadNetwork` and `NetworkRows`, both refusing a malformed network with the row named
  (`abmio/network.h`).
- **The next identifier of every space**, in a table `/identifiers` of the new type `abmio.Identifiers`:
  `CheckpointWriter::SetNextIdentifier`, `CheckpointReader::NextIdentifier`, and `FirstAfterRestart` in
  `abmio/schema.h`. A restart no longer reissues the identifier of the newest agent or segment if it was
  removed before the checkpoint; files without the table keep the old rule for agents.
- `bench/matrix_mock/identifier_columns.py`, which recompresses the mock's identifier columns with a byte
  shuffle, a delta or both before LZ4, and times the shuffle.

### Changed

- Columns of identifiers (`kAgentId`) are written through HDF5's built-in byte shuffle before LZ4 (decision
  17). Files stay format version 1, and the 0.4.0 reader, h5py and any HDF5 tool read them unchanged.

### Fixed

- A small table no longer takes a whole chunk per column: a column with a row per object gets a chunk no
  longer than its table. A checkpoint's own records took 12.7 MB with LZ4 at the default chunk, 15.3 MB
  uncompressed, and now take 58 kB.

### Decisions

18 is decided: networks are a structure kind with identifiers kept for life, checked on writing and
reading, and every space of identifiers records its next one; how networks cross processes waits for the
exchange.

17 is decided: columns of identifiers are shuffled before LZ4, by HDF5's own filter; a delta, and the
shuffle on every column, were measured and rejected.

### Known limitations

- The agents' row in `/identifiers` is recommended, not required (decision 18, open). For BioDynaMo it is
  necessary but not sufficient: its identifier generator reuses the indices of removed agents through
  per-thread free lists, which one next identifier per space does not restore; an exact restore needs them
  in the checkpoint as BioDynaMo's own state. The row becomes required once the fork's `cell_division`
  restore test passes bit for bit.
- A network is written whole, in one process's file; how it is divided among processes is decided with
  the exchange (0.6.0). Meshes are not specified.
- A BioDynaMo simulation cannot be restored yet (#19, the fork's half); functions in `GeneRegulation` and
  `RegulatoryNetwork` are omitted (#87); continuum grids' contents are not in checkpoints (#83).
- No exchange API yet (0.6.0); no versioned SONAME (packaging, 0.9.0). Resuming is strict only (#13);
  parallel writers' agreement before the commit is not provided (#12). All as in 0.4.0.

### Measurements

- *The matrix as fields, as a network, or as agents* in `docs/FINDINGS.md`: every layout restores bit for bit
  and a resume matches the uninterrupted run; N3 costs 14–34 bytes a segment compressed, 3 to 4.6 more than
  N1, for segment identities N1 cannot keep; 64 subdomains cut 4–7 % of segments; on fibre networks N1's
  query through nodes tests 5.4 times as many segments as N3's own index; F keeps bulk alignment exactly and
  still spans the box with 95 % of the fibres cut, where the network stopped at 35–40 %. A layout proposed
  from them is in `docs/STRUCTURES.md`.
- *Identifier columns: a byte shuffle before LZ4* in `docs/FINDINGS.md`: the shuffle took identifier columns
  from 4 bytes a row to 0.07–0.26 in identifier order and 2.6 in spatial order, and made writing and reading
  faster; N3 now costs 0–3 % more than N1 a segment, not 11–44 %.
- The matrix mock now writes and reads N3 through `WriteNetwork` and `ReadNetwork`; their checks cost about
  0.15 µs a row in the sandbox.
- *Small tables took whole chunks* in `docs/FINDINGS.md`: the records every checkpoint holds took 3.2–15.3 MB
  of mostly empty chunks, and take 58 kB with the fix.

## 0.4.0 — 13 December 2026

DOI [10.5281/zenodo.25151711](https://doi.org/10.5281/zenodo.25151711).

Checkpoints of real models, and abm-io as a package. Checkpoints now hold what BioDynaMo's classes are
made of: enumerations with their enumerators, maps, nested records and lists of behaviours. abm-io installs
with a CMake package, and its half of the BioDynaMo adapter is done: BioDynaMo's own types are declared
(`abmio/biodynamo.h`), and a build step runs `abm-gen` on a model's headers with BioDynaMo's, tested on
the fork's headers at a pinned commit. Restoring a BioDynaMo simulation still needs the fork's half, the
runtime glue and the `cell_division` restore test.

This version was planned as exchange. What arrived after 0.3.0 changed formats and interfaces, which a
patch version may not, and the fork needed a version to ask `find_package` for; so the numbers after
0.3.0 moved up by one, and exchange is now 0.5.0 (`docs/VERSIONS.md`).

### Added

- The build step of the BioDynaMo adapter (part of #19, the rest of abm-io's half): `abmioGenerate.cmake`
  defines `abmio_generate_descriptions`, which runs `abm-gen` on a target's headers with the target's own
  include directories and definitions and adds the description to it, and `abmio_biodynamo_descriptions`,
  which adds BioDynaMo's ten classes, BioDynaMo's side file and `abmio/biodynamo.h`, for the fork's
  `bdm_add_executable` to call. Both are installed with the CMake package, as are `abm-gen`, its pinned
  `requirements.txt` and BioDynaMo's side file (moved to `tools/abm-gen/biodynamo/side.yaml`), under
  `share/abmio/abm-gen`. `abm-gen` takes `--side` more than once, refusing a field set in two files, and
  writes a depfile (`--depfile`), so that editing any header it read regenerates the description.
  abm-io's generator test and the job "abm-gen on BioDynaMo's classes" now run it through these
  functions; the job "Install and find_package" runs it from an installation. The description of
  BioDynaMo's classes now includes `abmio/biodynamo.h` (`expected.txt` changes by that line).
  `docs/GENERATOR.md`, "The build step", names the interface the fork relies on.

- `abmio/biodynamo.h`, BioDynaMo's own member types declared for abm-io (part of #19, the abm-io half of
  the adapter): `MathArray`, `AgentUid`, `AgentPointer<T>`, `InlineVector<Behavior*, N>`, `DiffusionGrid*`
  as the grid's continuum identifier, and Boost uBLAS vectors. The job "abm-gen on BioDynaMo's classes"
  now writes and reads a checkpoint table of each of BioDynaMo's agent classes, syntax only, against the
  fork's headers, which instantiates every visit function.
- A declared scalar may be stored converted, through `Load` and `Store` as references are, without being a
  reference; and a `std::vector` of a declared scalar is stored as a variable-size array of its stored
  elements, agent identifiers for a list of agent pointers. The compile check against the fork's headers
  found the need: `NeuronSoma::daughters_` is a `std::vector<AgentPointer<NeuriteElement>>`.

- The job "abm-gen on BioDynaMo's classes" also compiles the generated description against the fork's
  headers, syntax only, with the fork's declaration of `abmio::TypeTraits` first and with abm-io's first
  (part of #19). The fork befriends the descriptions since its commit `11a220f` with its own declaration of
  the template, which must stay identical to the one in `abmio/schema.h`; this check fails if they
  differ or if a described class is not befriended. The pinned fork commit moves from `73d53c6` to
  `3dedb87`; the generated output is unchanged.

- `docs/VERSIONS.md` and `docs/ROADMAP.md`: packaging (now 0.8.0) aims also at Linux distribution packages through the Open
  Build Service, as the BioDynaMo fork does (its issue #11), and records what such packages ask of the
  build that is not done yet: a versioned SONAME for the shared library.

- Install rules and a CMake package, brought forward from packaging (now 0.8.0; part of #19): `cmake --install` puts the
  static library, built position-independent, and the public headers under the prefix, with
  `abmioConfig.cmake`, a version file accepting the same minor version only, and the LZ4 lookup the build
  itself uses, so that another project finds abm-io with `find_package(abmio)` and links `abmio::abmio`.
  The package records in `abmio_HDF5` whether it was built with HDF5 and then finds HDF5 itself. A CI job
  ("Install and find_package", Ubuntu 24.04 and macOS 15) installs abm-io, checks that the installed
  package names no path of the source or build tree, and builds and runs `tests/install` against it.
  `ABMIO_INSTALL` (on when abm-io is the top-level project) turns the rules off. Decision 15 now says that
  the BioDynaMo fork consumes abm-io this way, never as sources; `docs/VERSIONS.md` keeps conda-forge,
  Spack and the release rules in packaging.

- Decisions 15 and 16 in `docs/RATIONALE.md`, of 12 December 2026: the BioDynaMo adapter (#19) is split,
  type declarations and the build step in abm-io and the runtime glue and restore test in the fork, joined
  by a shared interface; and the matrix around cells is environment, not agents, represented as fields on
  a grid, as a discrete network that is not agents, or both, to be measured by a mock run.
  `docs/STRUCTURES.md` drops segments as agents and states what the mock is to measure;
  `docs/GENERATOR.md` says where each half of the adapter lives.

- `docs/STRUCTURES.md`, a design note on structures that are not cells: networks (truss lattices, fibre
  networks, vascular centrelines, neurite arbors) and meshes, for native matrix and for engineered
  scaffolds alike. It surveys the tools producing them, dated 12 December 2026, states the hypotheses for
  storing each form and what would decide between them, keeps coupling of solvers outside abm-io, and
  lists the rules for using such tools dependably. Nothing in it is scheduled.

- `abm-gen` writes `using Subtypes = std::tuple<…>` for every described type from which a behaviour
  derives (part of #10): the concrete behaviour classes it found, the simulator's and the model's
  together, so that the adapter no longer writes it. Classes with a pure virtual function are left out.
  Among BioDynaMo's classes this is `bdm::Behavior`, with its six behaviours.

- Maps as members (#86): a `std::map` or `std::unordered_map` from integer keys or agent references to a
  scalar or a fixed-size array is described as a field of kind `map`, with its keys' element type in the
  schema, and stored in checkpoints as `keys`, `values` and `offsets`, each row's entries sorted by key so
  that a hash table's order never reaches the file. The reader refuses keys that do not increase strictly,
  and keys or values of another type than the model's, with the field named; the writer refuses two keys
  that an adapter stores as the same value. Among BioDynaMo's members this
  is `NeuronSoma::daughters_coord_`. The exchange sends only fixed-size fields as elements and skips maps, as
  it skips vectors.

- Experiment 5 of `docs/LATENCY.md`, run on 8 December 2026: VeloC 1.8 carried abm-io checkpoint files
  unchanged and every restore was exact, but it moves only the copy to persistent storage off the
  simulation's path, never flushes it to disk, and in its default build could not copy from `/dev/shm`.
  Write-behind stays ours, in experiment 3. Results in `docs/FINDINGS.md`; the harness in `bench/veloc/`,
  built only with `-DABMIO_VELOC_TRIAL=ON`.

- Enumerations as members: stored as their underlying integer, with their enumerators' names and values
  from `abmio::EnumTraits` (required; `abm-gen` writes it from the header) recorded in the schema and,
  per table, in the attribute `abmio_enumerators`. A resume with a reordered or renamed enumeration is
  refused with the difference named, and a value that is not an enumerator is refused on reading. Files
  without enumerations, including those of 0.3, are read as before.

- `abm-gen` writes `abmio::EnumTraits` for every enumeration a described member has, directly or through an
  alias, from the enumeration's definition, each guarded so that a model's generated header and its
  simulator's can describe the same one (closes #85 with the library part above). Among BioDynaMo's classes
  these are `bdm::InteractionMode` (`Secretion::mode_`) and `bdm::ODE_solver` (`RegulatoryNetwork::method_`).

- `docs/LATENCY.md`, a design note on what a simulation step waits for and what threading may change
  without touching the biology, with five experiments and what each decides; and `bench/straggler_bench.cc`,
  the harness of the first, which measures how much a step loses to its slowest worker, with or without a
  thread compressing beside the workers, and records the machine's state with the numbers. A smoke test
  checks that it runs; its numbers mean something on a dedicated machine only.

- The walk over lists of behaviours (`abmio/visit.h`, part of #72): `ForEachElement` gives each element of a
  polymorphic list as its own type with its type identifier, and `AppendElement` builds an element back
  from an identifier, for `std::vector` of raw or unique pointers and for a simulator's own container
  through `FieldTraits` (`Size`, `At`, `Append`). The base lists its concrete types as `Subtypes`; the
  compiler checks that it is polymorphic and that the subtypes derive from it, are described and have
  distinct identifiers. Unlisted types and null elements are refused by position. The walk is the same for
  checkpoints and the exchange; neither uses it yet.

- Nested records and lists of behaviours in checkpoints (#72): a nested record's fields become columns in
  a group named after it, to any depth; a list of behaviours becomes its elements' type identifiers and
  offsets plus one table per listed subtype, written and read through `ForEachElement` and
  `AppendElement`. The reader refuses a list referring to more or fewer objects than the subtype tables
  hold, a type the model does not list, a nested field missing on either side, and reading into a list
  that is not empty. With this the writer and reader refuse no kind of field.
- `abm-gen`: `omit: true` in the side file leaves a member out of the description, for members that are code
  rather than state, such as a `std::function` (part of #10).
- `abm-gen` on BioDynaMo's own classes in CI (part of #10): the Conda workflow fetches the fork's headers at
  a pinned commit and compares the output for its twelve agent and behaviour types with a hand-checked
  expected output. `docs/GENERATOR.md` lists the members that need more than a shape and how each is
  handled, as decided on 22 November 2026.

### Changed

- The reader refuses a file that is not an abm-io checkpoint, or whose format version it does not know,
  naming the version, instead of reading it as if it were the current one. The writer has recorded both
  since 0.3.0.
- A field declared `StoredAs` a narrower type is stored at full precision in checkpoints instead of being
  refused (decision 14); the declaration applies to visualization files.

### Fixed

- With HDF5 1.10, the container no longer prints HDF5's error stacks when it asks about something absent:
  a path is looked up one group at a time, so a missing intermediate group answers no instead of failing,
  and a missing file is reported before HDF5 is asked to open it. The test suite printed 148 such stacks
  with HDF5 1.10.10 and now prints none; nothing failed either way.
- The two binding-comparison tests (`H5Binding`) wrote files of the same names in the working directory,
  and collided when `ctest -j` ran them at once; each now names its files after itself and removes them.

- `abm-gen` on BioDynaMo's own headers (part of #10): cursors of a kind libclang's Python bindings do not
  know, which the headers of BioDynaMo's current dependencies produce, are skipped instead of stopping the
  generator with a `ValueError`, and a parse error names the file it is in rather than the header given on
  the command line. `docs/GENERATOR.md` says which compiler to name with `--cxx` on such headers.

### Decisions

14 is decided: checkpoints keep full precision, so that a restore is exact; StoredAs narrows
visualization files only.

15 is decided: the BioDynaMo adapter is split, BioDynaMo's type declarations and the build step in abm-io
and the runtime glue and restore test in the fork, joined by an interface that changes only by pairs of
pull requests; the fork consumes abm-io as an installed package.

16 is decided in part: the matrix around cells is environment, not agents. Whether it is stored as fields
on a grid, as a network that is not agents, or both, is left to the mock run (#110).

### Measurements

VeloC as the carrier of a checkpoint file (`docs/FINDINGS.md`, experiment 5 of `docs/LATENCY.md`): it
carries abm-io's files and restores them exactly, but provides neither the write-behind that experiment 3
is about nor the durability decision 10 requires. The other measurements are those of 0.2.0 and 0.3.0.

### Known limitations

- A BioDynaMo simulation cannot be restored yet: the fork's runtime glue and restore test are to come
  (#19). `GeneRegulation` and `RegulatoryNetwork` keep their equations as functions, which are omitted
  until each is stored by name (#87).
- No exchange API yet (0.5.0); the contents of continuum grids are not in checkpoints (#83).
- The shared library has no versioned SONAME (packaging, 0.8.0).
- Resuming is strict only (#13); how parallel writers agree before the commit is not provided (#12); the
  store relies on POSIX rename; the benchmarks still run on shared runners. All as in 0.3.0.

## 0.3.0 — 21 November 2026

DOI [10.5281/zenodo.24421952](https://doi.org/10.5281/zenodo.24421952).

Checkpoints: a simulation's state can be saved and restored exactly. Tables of agents and records are
written and read a block at a time through the visitor protocol, a checkpoint becomes visible only when it
is complete, and a resume stops when the model or what the run depended on has changed in a way that
affects results.

### Added

- The checkpoint container's storage layer (`src/container/`, internal): typed, extendable columns in HDF5
  through the C API, appended block by block and read whole or by range, with strings and attributes.
- `CheckpointWriter` (`abmio/checkpoint.h`): objects of a described type, walked through the visitor
  protocol a block at a time, become a table of columns; a record is a table with one row. The file carries
  the schema of what it holds, as JSON, and each table its type, its types' versions and its fields'
  units. Variable-size arrays are written as `values` and `offsets` (n + 1 entries from 0), as in Apache
  Arrow (decision 13), both from `std::vector` and from a simulator's own container through `FieldTraits`
  (`Size`, `At`, `Resize`).
- `CheckpointReader`: the reverse of the writer, a block at a time, restoring every field with the
  checkpoint role. Offsets are checked before use (from 0, never decreasing, ending at the number of
  values), and booleans are read so that a damaged byte cannot make an invalid `bool`.
- The strict resume (decision 11): a table loads only if its fields match the model's in name, kind,
  element type, count and unit, and every type of its chain has the model's version, and the failure names
  what differs. `CheckpointReader::CheckResume` compares the components a checkpoint records with those
  present now: every change that affects results stops the resume, all of them named, unless the caller
  accepts that component by its exact name, saying who and why; each accepted change becomes a lineage
  row, carried by every later checkpoint.
- Visibility (decision 10; `abmio/store.h`, `abmio/manifest.h`): each part is written as `….tmp` and
  renamed when closed, after flushing to disk; `PrepareCheckpoint`, `CommitCheckpoint` and `FindLatest`
  keep a directory of checkpoints in which the manifest and then the pointer `latest` are replaced by
  rename, so a reader sees the previous complete checkpoint or the new one, never a mixture. The manifest
  and pointer are JSON of a fixed shape, read by a strict parser that is fuzzed (`fuzz/fuzz_manifest.cc`)
  and refuses names that could leave the directory.
- `ToJson(const Schema&)`, the form in which a file carries its schema.
- The acceptance test of milestone 2 (`tests/checkpoint_acceptance_test.cc`): a small simulation saved in
  two parts, restored with the strict resume and continued, ends bit for bit in the state of the same run
  without stopping; a checkpoint killed before its commit leaves the previous one to restore from.

### Changed

- CI follows the platform policy shared with the BioDynaMo fork (`docs/QUALITY-GATES.md`, "Platforms"):
  Ubuntu 24.04 and 26.04 and macOS 15 on every pull request, macOS 26 weekly; Ubuntu 22.04 is no longer
  tested.

- macOS 26 runs every day instead of weekly, and a release needs a passing macOS 26 run on its exact
  commit (`docs/QUALITY-GATES.md`, "Platforms"), as in the BioDynaMo fork.

### Fixed

- Files are the same bytes for the same data on every build: no group records times, and every HDF5
  writes 1.8's object-header format.

### Decisions

13 is decided: variable-size fields are stored as values and offsets, as Apache Arrow does, not with HDF5's
variable-length type, whose elements HDF5 cannot compress and which would break chunk-bounded writing.

12 is decided: the checkpoint container is written against HDF5's C API, not HighFive. The rule written
before the comparison failed HighFive on two clauses, packaging (Homebrew has no formula) and capability
(three C calls where one escape hatch was allowed).

10 and 11, decided earlier, are implemented: the visibility rule and the strict resume with acceptance by
name.

### Measurements

None new. The layout rests on those of 0.2.0: compression, the crossover, the interrupted checkpoints
(100 out of 100 usable with the manifest layout) and the binding comparison.

### Known limitations

- Nested records, lists of behaviours and `StoredAs` fields are refused with the field named (#72);
  BioDynaMo's behaviours need them before its adapter can restore a simulation.
- Resuming is strict only: reading an older file with defaults for missing fields is schema evolution
  (#13).
- Parallel checkpoints write one file per writer, but how processes agree before the commit is not yet
  provided (#12).
- The store relies on POSIX rename; object stores need another mechanism (`docs/STORAGE-BACKENDS.md`).
- The benchmarks still run on shared runners, and milestone R is undecided, as in 0.2.0.

## 0.2.0 — 8 November 2026

DOI [10.5281/zenodo.24056736](https://doi.org/10.5281/zenodo.24056736).

The model a simulator is described with, and the groundwork for the checkpoint container. No container
yet: nothing here writes a file a simulator could restore from.

### Added

- **Type and field descriptions, with roles, units and identifiers**, and the visitor protocol they drive.
  A field is described once and then read, written, exchanged and checked by the same declaration.
- **`abm-gen`**, which writes those descriptions from a simulator's C++ headers, so a model's types are
  described without anyone maintaining a second copy of them by hand.
- **`FieldTraits`**, the customisation point by which a simulator declares its own member types once.
- **Five record types**: the simulation's step and time, one row per random stream, what wrote the
  checkpoint, what the run depended on, and what changed since. Tables and records are the same mechanism,
  so a simulation's own state versions and resumes by the same rules as its agents.
- **Provenance and lineage.** A checkpoint records its dependencies with a digest and whether each affects
  results; a resume across a changed dependency is refused unless the component is named, and every
  acceptance is written down and carried by later checkpoints.
- **The LZ4 filter for HDF5**, registered by abm-io itself with the LZ4 it already links, so its files
  compress without abm-io needing a plugin and remain readable by `h5py` with `hdf5plugin`.
- **The compression policy**: `off`, `on` or `auto`, with `auto` deciding from declared inputs rather than
  from live timings, so two runs of the same simulation write the same bytes.
- **The Rust decoder experiment** (milestone R): the delta decoder in safe Rust behind a C interface, off
  by default, with nine Kani proofs and a differential comparison against the C++ decoder.
- **Four design documents**: the generator, the rationale, learned operations and live data, and storage
  backends.

### Changed

- Resuming a checkpoint is **strict**: a schema that differs in anything affecting mechanics fails the
  load and says what differs. Reading an old file for analysis stays permissive.
- Checkpoint files are readable by any HDF5 tool **that has the standard filter plugins**, rather than by
  any HDF5 tool at all. The speed of LZ4 was judged worth the narrower promise.

### Decisions

1, the schema is read from C++ rather than the C++ written from the schema; 2, units are recorded and
never converted; 3, schema evolution is strict when resuming; 4, one file per process with parallel HDF5
optional; 5, fixed-size and variable-length data travel separately; 6, the Rust experiment is bounded and
ends in a decision; 7, an event stream is an option for delta level 3; 8, checkpoints compress with LZ4
rather than gzip; 9, whether to compress is decided from declared inputs; 10, a checkpoint becomes visible
only when it is complete; 11, a changed dependency stops a resume and may be let through by name; 12, the
rule that decides between HighFive and HDF5's C API.

### Measurements

Exchange performance against the gather bound; robustness under fuzzing and sanitizers; behaviour at
boundaries; checkpoint compression before the container was written, including that `h5py` with
`hdf5plugin` reads what we write; where the compression crossover lies; what a reader sees when a
checkpoint is interrupted, where a hundred kills left a naive layout usable 15 times out of 100 and the
manifest layout 100 times out of 100; and the HighFive-against-C-API comparison on two machines.

### Known limitations

- No checkpoint container: the layout, the policy and the rules exist, the writer and reader do not.
- `abm-gen` has not been validated against BioDynaMo's own classes, only against fixtures that mimic them.
- The benchmarks run on shared runners, so the 5 % threshold of `docs/QUALITY-GATES.md` cannot yet be
  resolved; `bench` is skipped until a dedicated machine exists.
- Milestone R is undecided: the Rust decoder is built only when asked for and ships nothing.

## 0.1.0 — 28 October 2026

The first public version: the exchange prototype with its codecs, the test bed, and the quality gates that
every change has passed since. DOI 10.5281/zenodo.23731697.
