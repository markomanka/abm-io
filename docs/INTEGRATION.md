# abm-io integration contract

**Status:** the specification that the headers, the generator and the adapters implement. The questions it left
open were settled in October 2026 (*Decisions*, below). It describes the whole design in the present tense,
including parts that do not exist yet; *What is built* says which. It may change before 1.0.0.

## Why abm-io exists

Agent-based simulators of multicellular biology, such as BioDynaMo and PhysiCell, keep facing the same
problems outside their core algorithms:

- **Checkpoint and restart.** Long simulations need to stop and resume exactly. In the community
  benchmark of cell-based simulation tools [1], neither BioDynaMo nor PhysiCell is listed as supporting
  checkpointing (Table S1 of [1]).
- **Consistent, comparable output.** The same benchmark found that comparing tools needed substantial work just
  to align inputs and outputs, and called for "common function signatures, consistent I/O, and easy comparison
  set-ups" and for interoperability standards such as MultiCellDS [2].
- **Scaling on parallel hardware.** When a simulation is distributed across processes, agents near the
  borders between processes must be exchanged at every iteration, and that exchange can dominate the
  run time. TeraAgent [3] showed that serialization tailored to the agent model, and delta encoding that
  exploits how little agents change from one iteration to the next, make simulations of half a trillion
  agents possible.

abm-io provides these capabilities once, as a library that each simulator connects to through a thin adapter.
It follows principles published in [1] and [3]; it shares no code with the tools described there.

## Scope

**In scope:** describing agent types (schemas), checkpoint files, exchanging agents between processes, and
writing files for visualization.

**Out of scope:** simulation algorithms (mechanics, diffusion, cell cycles), scheduling, and decisions about
which agents move where. The simulator decides *what* to save, send or show; abm-io does it efficiently and
in a documented format.

## Architecture

| Layer | Responsibility |
| --- | --- |
| Schema | Describes agent and behaviour types: their fields, field types, units and roles |
| Codecs | Packs fields into rows or columns; delta encoding against a previous frame; compression |
| Exchange | Packs and unpacks agents for neighbouring processes into receiver-owned memory (arenas) |
| Containers | Checkpoint files (HDF5) and visualization files (VTKHDF) |
| Adapters | Connect a simulator: BioDynaMo (generated), PhysiCell (hand-written) |

Each layer uses only the layers above it. A simulator can use the schema and containers without the exchange
layer (PhysiCell runs on shared memory), or the exchange without containers.

### What is built

Checked against the code on 27 December 2026, at version 0.5.1. Versions to come are in
[VERSIONS.md](VERSIONS.md).

| Layer | State |
| --- | --- |
| Schema | Released: descriptions, identifiers, the visitor protocol (`include/abmio/schema.h`, `visit.h`) and `abm-gen`, checked in CI on BioDynaMo's own classes |
| Codecs | A prototype, tested and fuzzed: rows and columns, and the delta codec (`include/abmio/codec.h`) |
| Exchange | A prototype, tested with MPI, on the test model of `include/abmio/model.h` only; the library API is for 0.6.0 |
| Containers | Checkpoints released, on HDF5's C API ([RATIONALE.md](RATIONALE.md), entry 12), with networks; visualization files not built, for 0.7.0 |
| Adapters | BioDynaMo: abm-io's half released (`include/abmio/biodynamo.h`, `cmake/abmioGenerate.cmake`), the other half belongs to the fork (entry 15); PhysiCell: not built, for 0.8.0 |

**Specified below, and not in the library yet:**

- *Schema evolution:* reading a file whose schema differs. Today every difference between file and model is
  refused: there are no defaults for missing fields, no converters, and no way to accept a changed schema. Only a
  changed component can be accepted, by name.
- *Checkpoint files:* continuum fields under `/environment`, whose design has to leave room for grids attached to
  tissue that moves ([STRUCTURES.md](STRUCTURES.md), *What continuum fields must leave room for*); the producer and the creation time as attributes
  of the file's root (`abmio.Provenance` has fields for abm-io's version and the time); one file shared by all
  processes through parallel HDF5.
- *When a checkpoint cannot be saved:* the part for runs of many processes ([SAVE-FAILURES.md](SAVE-FAILURES.md), *What is built*). For a
  single process, saving in several folders, restarting from the newest of them, the hooks that may ask and the messages to the
  simulator's log exist (`include/abmio/save.h`, `notice.h`).
- *Compression:* `auto`, and gzip. The writer's choice is LZ4 or none (`CheckpointOptions::lz4`); the rule for
  `auto` exists only in the Rust experiment (`rust/src/policy.rs`).
- *Exchange:* variable-size data; schemas carried in the messages; the difference from the previous frame kept
  per neighbour, where today the caller keeps that frame and calls the codec; the optional MPI module.
- *Files for visualization:* all of it.
- *Performance contract:* the dedicated machine, so no benchmark blocks a change today
  ([QUALITY-GATES.md](QUALITY-GATES.md)).

## The schema

### Types

Every agent or behaviour type has a **type description**:

- a **qualified name**, such as `bdm::Cell`, unique within a simulator;
- a **type identifier**: by default the 64-bit FNV-1a hash of the qualified name, so it is stable across runs,
  processes and machines without a central registry, and any tool computes it the same way. A type description
  may instead fix its identifier explicitly, which keeps it stable when the type is renamed; 0 means *no type*;
- an optional **base type**, whose fields come first;
- a **schema version**, incremented when the fields change;
- the ordered list of **fields**.

### Fields

| Property | Meaning |
| --- | --- |
| Name | Unique within the type, including its base types |
| Kind | Scalar, fixed-size array (such as a 3D position), variable-size array, string, nested record, list of polymorphic records (such as behaviours), or map from integer keys to scalars or fixed-size arrays (such as a position per agent) |
| Element type and count | For example `float64 × 3`: integers, floating point, booleans, characters, or agent identifiers for references to other agents |
| Enumerators | For a member of enumeration type, stored as its underlying integer: the enumerators' names and values, in declaration order, from `abmio::EnumTraits`, which `abm-gen` writes from the header. Required, since the integers alone would not show a reordered or renamed enumeration |
| Stored as | Optional narrower element type of the same category for visualization files, such as `float32` for a `float64` member; precision only, never units. Checkpoints and the exchange keep full precision (RATIONALE.md, entry 14) |
| Unit | Optional, for example `um` or `min`; carried into files unchanged, never converted, checked for consistency when loading, and used for MultiCellDS mapping |
| Roles | Any combination of *checkpoint*, *exchange* and *export*; a field without roles is never stored or sent |
| Ontology term | Optional, for example from the Cell Ontology or the Relation Ontology; types and relations carry one too |
| Documentation | Optional: what the field means, in words, such as a formula, a sign or a direction; types may carry one too (`kDoc`). UTF-8 text, for people: never compared, and never used to decide anything |

**When a meaning changes, raise the type's version.** Documentation may be reworded freely, since a resume does not
look at it. The version is what a resume compares, so it is what stops a run from continuing on numbers that now mean
something else.

Documentation is in `/schema`, beside the unit, for the fields that have some. In Python, for a type's fields:

```python
import h5py, json
with h5py.File("part-00000.h5") as f:
    for t in json.loads(f["schema"][0])["types"]:
        print(t["name"], "-", t.get("doc", ""))
        for field in t["fields"]:
            print("   ", field["name"], field["unit"], "-", field.get("doc", ""))
```

Roles let one description serve every purpose. A position is needed everywhere; a cached neighbour list is
transient and has no role; a field used only for analysis can be *export* without being sent between processes.

### How a simulator describes its types

The adapter specialises `abmio::TypeTraits` for each type: the qualified name, the schema version, the base
type, and a **visitor function**, a template that calls the visitor once per field, in declaration order, with
the field's name and properties (roles, unit, term, stored type) and a **pointer to the member**. Pointers
rather than references let the library describe a type without constructing an object (a BioDynaMo agent
cannot be constructed outside a running simulation), while its data visitors bind the object themselves. The
library's visitors implement description, packing, unpacking, writing, reading and comparison on top of that
single function. There is no virtual call per field, and the compiler can inline everything.

- **BioDynaMo:** the generator `abm-gen` reads the model's C++ headers (types marked with BioDynaMo's
  `BDM_AGENT_HEADER` and `BDM_BEHAVIOR_HEADER`) and emits the visitor functions at build time. Members marked
  transient in the source (`//!`) are left out. User models need no changes. Its design is in
  `docs/GENERATOR.md`.
- **PhysiCell:** a hand-written adapter describes `Cell` and its phenotype, and turns PhysiCell's custom cell
  data, which already carries names and units, into fields.

A simulator's own member types, such as BioDynaMo's `Real3` or `AgentPointer`, are declared once in its
adapter by specialising `abmio::FieldTraits`; descriptions and data visitors then handle them like built-in
types. A scalar may be stored converted, through `Load` and `Store`, as a pointer to a diffusion grid is
stored as the grid's identifier, and a `std::vector` of a declared scalar is a variable-size array of its
stored elements, as a list of agent pointers is a list of agent identifiers.

### References and polymorphism

- A reference to another agent is stored as that agent's **unique identifier**, never as a memory address.
  After loading or receiving, the simulator resolves identifiers back to agents.
- Each stored object carries its type identifier. Lists of behaviours are stored as lists of
  (type identifier, record) pairs, so different behaviour types can share one list.
- The base of such a list names the concrete types that may appear in it (`using Subtypes =
  std::tuple<…>` in its `TypeTraits`), and must be polymorphic so that each element's own type can be told.
  `ForEachElement` gives each element as its own type with its identifier, and `AppendElement` builds one
  back from an identifier, the same walk whether the destination is a checkpoint or a message
  (`abmio/visit.h`). An element of a type not listed is refused with its position, never stored as its
  base; an identifier no listed type has is refused when reading.

### Agent identifiers

Every agent carries a 64-bit identifier, unique across processes for the whole run; 0 means *no agent*. abm-io
never reuses identifiers: process *r* of *n* takes *first + r*, *first + r + n*, and so on, without coordination.
Each checkpoint records the **next identifier** of its agents, one row in `/identifiers` (below), which
the simulator gives to `CheckpointWriter::SetNextIdentifier`: the allocator's `Peek()`, larger than every
identifier the process has issued, including those of agents removed since. After a restart, *first* is the largest such value among the files read, so the number of
processes may change and no identifier is issued twice. A file without the row, as every file written
before 0.5 is, falls back to one more than the largest identifier in it, which reissues the identifier of
the newest agent if that agent had been removed (`FirstAfterRestart` in `abmio/schema.h`). A simulator may
reuse identifiers at its users' choice, provided a generation counter keeps them unique.

### Relations

Persistent relations between agents, such as adhesion or synapses, are **edge tables**: a source and a target
agent identifier per edge, followed by attribute fields. A relation has a name and an optional ontology term.
Lineage needs no edge table: a parent reference is a column of the agent type.

### Schema evolution

Every file and every exchange stream carries the schemas it was written with. Readers match fields **by
name**: a field missing from the file takes its default value, a field unknown to the reader is skipped, and a
field whose type changed needs a converter registered for that schema version. Old files therefore stay
readable after a model changes.

**Resuming a simulation is strict.** That permissive rule is right for reading an old file for analysis and
wrong for restarting from it: a parameter added since the checkpoint was written would silently take a
default, and the simulation would continue with a value nobody chose. So a checkpoint whose schema differs
from the running model in anything carrying a *checkpoint* role fails to load, naming what differs, unless
the caller explicitly accepts the defaults. Reading the same file for analysis stays permissive.

## Checkpoint files

Checkpoints are HDF5 files, readable without abm-io by any HDF5 tool that has the standard filter plugins
(`hdf5plugin` for Python, which `pip` and conda-forge both provide). See *Compression* below.

```
/                      attributes: format version, producer (simulator, version), creation time
/schema                the type descriptions, as JSON
/agents/<type>/uid     one entry per agent of that type
/agents/<type>/<field> one dataset per field, column by column, chunked and compressed
/agents/<type>/<field>/values, /offsets  a variable-size field: its elements, and where each row's begin
/agents/<type>/<field>/keys, /values, /offsets  a map: its entries' keys and values, and where each row's begin
/environment/<name>    continuum fields (for example substance concentrations): values, origin, spacing, unit
/structures/<name>/nodes/uid, /<field>      a network's nodes, one row each (see Structures)
/structures/<name>/segments/uid, /nodes, /<field>  its segments, one row each; nodes holds the two ends
/identifiers           a table: the next identifier of each space of identifiers (agents, each network's)
/records/<type>/<field>  one dataset per field, with one row, for the types below
/random                a table: one row per random stream (generator key and counter)
/components            a table: what this run depended on (see Provenance)
/lineage               a table: every accepted discontinuity, carried by every later checkpoint
/host/<simulator>      anything else the simulator needs to resume, in its own layout
```

The file's root carries two attributes, `format` (`abm-io checkpoint`) and `format_version` (now `1`,
raised whenever this layout changes); a reader refuses a file that lacks them or has a version it does
not know. Each table's group carries three attributes beside its columns: `abmio_type`, the type's qualified name;
`abmio_versions`, the version of every type in its chain, base first (`bdm::Agent=1;bdm::Cell=3`); and
`abmio_units`, the unit of each checkpoint field that has one (`position=um;diameter=um`). The strict resume
compares them with the running model, so the same columns under another version of a type, or a length now
meant in other units, stop a resume with the difference named. A table with enumerations carries a fourth,
`abmio_enumerators` (`mode=kConstant:0,kPulsed:1;method=kEuler:0,kRungeKutta:1`), compared the same way, so
a reordered or renamed enumeration stops a resume too; a value that is not an enumerator is refused on
reading, field named. A table without enumerations has no such attribute, as files written by 0.3 have none;
the format version is unchanged, since no model a 0.3 reader can describe has an enumeration.

### Variable-size fields

A field whose length differs from agent to agent, such as a list of neighbours, is a group of two datasets
named after the field, in the layout of Apache Arrow's lists. `values` holds every agent's elements one after
another, in the field's element type; `offsets` holds unsigned 64-bit integers, one more than there are rows,
starting at 0, so that row *i* owns `values[offsets[i] : offsets[i+1]]` and an empty array is two equal
offsets in a row. Both are chunked and compressed like any other column. A reader checks the offsets before
using them: the first is 0, none is smaller than the one before, and the last equals the length of `values`;
a file that fails is refused with the field named. In Python the arrays are
`numpy.split(values, offsets[1:-1])`, and `pyarrow.ListArray.from_arrays(offsets, values)` wraps them without
copying. The reasons for this layout rather than HDF5's variable-length type are in entry 13 of
[RATIONALE.md](RATIONALE.md).

### Maps

A field holding a map, `std::map` or `std::unordered_map`, is a group named after the field holding three
datasets: `keys`, every row's keys one after another; `values`, the value of each key in the same order, one
row of the value's elements per entry (an `n × 3` dataset for a position); and `offsets`, laid out as a
variable-size field's are, so that row *i* owns `keys[offsets[i] : offsets[i+1]]` and the same range of
`values`. Within a row the entries are **sorted by key**, so that a map gives the same bytes whatever order a
hash table keeps it in. Keys are integers or agent identifiers: not characters, whose order differs between
platforms, nor booleans or floating-point numbers. Values are one element or a fixed number of them. The
field's unit, if any, is that of its values.

A reader checks the offsets as a variable-size field's, that `keys` and `values` have as many rows, and that
each row's keys increase strictly, so that no entry is lost to a duplicate; a file that fails is refused with
the field and the row named. Reading replaces what the map held, as reading a vector does. In Python,
`numpy.split(keys, offsets[1:-1])` and the same for `values` give each row's entries. A simulator's own map
type cannot yet be declared through `FieldTraits`; BioDynaMo's one map member is a `std::unordered_map`.

### Nested records and lists of behaviours

A field whose type is itself described is a **nested record**: its fields take columns of their own, in a
group named after it, to any depth (`phase/clock/period`). Its type's version joins the table's
`abmio_versions`, and its units appear in `abmio_units` under their path.

A **list of behaviours** is a group named after the field holding two columns, `types`, each element's
type identifier, and `offsets`, laid out as a variable-size field's are, so that row *i* owns
`types[offsets[i] : offsets[i+1]]`. Beside them is one table per subtype the base lists, named after it
(`behaviours/bdm::GrowthDivision`), holding that subtype's objects in the order they appear in the lists;
each is a table like any other, with its own type, versions and units. A reader takes each element's
type identifier, finds the object in turn in that subtype's table, and refuses a file whose lists refer
to more or fewer objects than the tables hold, or to a type the model does not list. Reading into a list
that already holds elements is refused, so that a constructor's default behaviours are not mixed with
restored ones. In Python, `numpy.split(types, offsets[1:-1])` gives each row's list of types.

### Tables and records

A checkpoint holds **tables**, many instances of a described type, and **records**, exactly one. The two are
the same thing: a record is a table with one row. Both are described in `/schema` like any other type, so
both carry a version, both evolve by the rules above, and both are covered by the strict resume. There is
no second set of rules for "everything that is not an agent", which is what a simulation's own state,
written in attributes, would have become.

abm-io defines six types for what every simulation has; a simulator adds its own as it likes, and they are
read back the same way:

| Type | Shape | Holds |
| --- | --- | --- |
| `abmio.Simulation` | record | the step, the simulated time and its unit |
| `abmio.RandomStream` | table | one row per stream: its key, its counter, what it belongs to |
| `abmio.Provenance` | record | what wrote this checkpoint: abm-io's version, the schema's digest, the seed, the compression decision and the inputs it was made from |
| `abmio.Component` | table | one row per thing the run depended on (below) |
| `abmio.Lineage` | table | one row per accepted discontinuity: where a resume went ahead although something changed |
| `abmio.Identifiers` | table | one row per space of identifiers: its name and the next identifier, beyond every one issued in it |

The cost is nothing worth measuring: a few rows beside millions of agents.

### Structures

Structures are what lies around and between cells and is not an agent: the extracellular matrix, vessels
as centrelines, a scaffold's lattice. They are environment, as continuum fields are (entry 16 of
[RATIONALE.md](RATIONALE.md)); a model may keep its matrix as a field in `/environment`, as a network here,
or both. The reasons for this layout, and the measurements behind it, are in
[STRUCTURES.md](STRUCTURES.md).

A **network** is a group `/structures/<name>` with the attribute `abmio_structure` = `network`, holding two
tables of the simulator's own described types, with the attributes every table carries:

- `nodes`: one row per node, with a field `uid`, an agent identifier, then any other fields (a position,
  a material);
- `segments`: one row per segment, with a field `uid`, an agent identifier; a field `nodes`, the
  identifiers of its two ends; then any other fields (a radius, cross-links, an age).

Each node and each segment keeps its identifier for life, so that a row means the same after any number
of cuts and deposits, and a segment re-joining two nodes is told from the one cut before it. Ends are
node identifiers, never row numbers. Rows are written in the simulator's order; identifier order compresses
best. `/identifiers` holds the next identifier of each kind, in the spaces `structures/<name>/nodes` and
`structures/<name>/segments`. `CheckpointWriter::WriteNetwork` and `CheckpointReader::ReadNetwork`
(`abmio/checkpoint.h`) write and read both tables and those rows.

A network is checked before it is written and after it is read, and refused with the row named, if an
identifier is 0 or repeated within its table, an end names no node of the network or both ends the same
node, or a next identifier is missing or not beyond every identifier of its kind. The spatial index a
simulator needs to query segments is not stored: it is rebuilt on restore. How a network is divided among
processes, and whether it is exchanged between them or rebuilt by each from a shared file, is decided with
the exchange (version 0.6.0); until then a network is written whole, in one process's file. Meshes are not yet specified
(see STRUCTURES.md, M1 and M2).

### Provenance: what a run depended on

A result is only reproducible if what produced it is known. `/components` is a table with one row per
dependency, and the row is the same shape whatever the dependency is:

| Field | Meaning |
| --- | --- |
| `name` | what it is, for example `biodynamo`, `libroadrunner`, `the gradient solver`, an instrument |
| `version` | its version as it reports it |
| `role` | what it did in this run: an open vocabulary, with `simulator`, `solver`, `library`, `model`, `surrogate`, `instrument` recommended |
| `digest` | a content hash where one can be had: of a library, of a model file, of a learned model's weights |
| `affects_results` | whether a change to it changes what the simulation computes |
| `reference` | optional: a DOI, a URL, a commit |

`affects_results` is what makes this load-bearing rather than decorative. **The strict resume compares the
components as well as the schema**: resuming with a different version of a component marked as affecting
results fails and says which one changed. A visualisation library that moved on does not stop a restart; a
gene-network solver that moved on does. A component counts as affecting results if it is declared to on
either side, so a new version cannot slip through by changing its declaration at the same time.

Failing is not refusing. A solver often changes because it was wrong before, and a run resumed on the
corrected one is better science even though it is no longer the same run. So the resume can go ahead, under
three conditions that make the cost visible rather than hidden:

- **Acceptance is per component, by name.** `BlockingDifferences` takes the components the caller accepts,
  not a flag meaning everything, so going ahead means naming what changed. Names are compared exactly:
  accepting `libroad` accepts nothing about `libroadrunner`. An application asks a person at
  this point; the library only reports.
- **The discontinuity is recorded, permanently.** Each accepted change adds a row to `/lineage`: the step,
  the component, the versions before and after, who accepted it and why. Every checkpoint written
  afterwards carries those rows, so a result states its own discontinuities instead of appearing to be
  something it is not.
- **A run taken over from a save made by other means is labelled *legacy*.** A simulator may read its own earlier kind of
  backup and go on with abm-io. abm-io does not read such saves; the simulator writes the row that `LegacyOrigin`
  (`abmio/records.h`) makes into its first checkpoint's `/lineage`, with the component `legacy:biodynamo`, for instance, the version that had
  written the save, the step, and who took it over and why. Every later checkpoint carries it, as it does every lineage row.
- **Nothing is silent.** A run with lineage rows is reproducible from its checkpoints and its lineage
  together, and is not reproducible from the original seed alone. Both facts are in the file.

The shape is deliberately one repeated row rather than a field per kind of dependency, so that a kind
nobody has thought of yet needs no change to the format: a learned operation's weights, a feed of
experimental data, a table of parameters fitted elsewhere are all rows with a role and a digest. See
[LEARNED-OPERATIONS.md](LEARNED-OPERATIONS.md), where recording weights as data rather than as code is one
of the things that note asks for, and which this provides.

- **Compression: LZ4, by the registered HDF5 filter.** Where field datasets are compressed, they are
  compressed with LZ4 rather than with HDF5's built-in gzip: LZ4 compresses and decompresses several times
  faster while compressing less, which is the right trade when a checkpoint is written every simulated hour
  and read on every restart. The price is the promise above: a reader needs the standard LZ4 filter plugin,
  which is a package away, rather than nothing at all. A writer may be asked for gzip instead where a file
  must reach a reader that cannot install one. Columns of identifiers (element type `kAgentId`) pass through
  HDF5's built-in byte shuffle before LZ4, which every HDF5 reader undoes by itself; other columns do not
  (entry 17 of [RATIONALE.md](RATIONALE.md)).
- **Whether to compress is decided, not assumed.** Compressing is not free: on storage faster than the
  compressor, it makes writing slower, and the crossover sits in the range that separates a laptop's disk
  from a shared parallel file system. The writer therefore takes `off`, `on` or `auto`.

  `auto` decides from **declared inputs**, never from live timings: the storage bandwidth the site
  configures or that a short calibration measures once at start-up, the compressor's measured rate, and the
  ratio observed on the first chunks. Deciding from live timings would make two runs of the same simulation
  produce different files, which is a poor property to debug against. **The decision and the inputs it was
  made from are recorded in the file**, so any run can be explained afterwards.

  The defaults are provisional until measured on real systems, and `docs/FINDINGS.md` records what they rest
  on at any time.
- **abm-io provides the filter itself**, with `H5Zregister`, implemented with the LZ4 it already links, so
  it reads and writes these files through HDF5's ordinary paths and needs no plugin of its own. The format
  is the registered filter's, so a reader with the plugin decodes the same bytes: the total decoded size as
  a big-endian 64-bit integer, the block size as a big-endian 32-bit integer, then each block as its
  big-endian 32-bit compressed size followed by its bytes. The plugin is a requirement on third-party
  readers, not on this library or its build.
- **Restart guarantee:** restoring a checkpoint reproduces every field with the *checkpoint* role exactly, and
  a simulation continued from a checkpoint matches the uninterrupted run, given the same random streams.
- **Compression is semantically invisible.** Whatever the compression decision, restoring a checkpoint gives
  the same state: two checkpoints of the same simulation written with different decisions restore
  identically. The policy can therefore be retuned, by us or by a site, without anyone re-examining whether
  the science still holds. This is a proof obligation, not a hope; see milestone R.
- **Memory while writing is bounded by the chunk, not by the population.** The writer walks the agents in
  blocks of one chunk and fills every column's buffer in that single pass, so its peak is proportional to
  *fields × chunk size* and does not grow with the number of agents: the same tens of megabytes at a hundred
  thousand agents and at a billion. One pass over the agents per block, not one pass per field. HDF5's chunk
  cache is sized to hold at least one chunk per open dataset, since a smaller cache turns every partial
  chunk into a read, a modify and a write.
- **Parallel runs:** each process writes its own agents. One file per process plus an index file is always
  available; with parallel HDF5, the processes may instead write one shared file collectively. The reader
  accepts both.
- **A checkpoint becomes visible only when it is complete.** Each writer writes to a temporary name and
  renames it, so a file never appears half-written. When every writer has finished, a **manifest** listing
  the parts is written to a temporary name and renamed, and only then is the pointer to the newest
  checkpoint replaced, by rename as well. A reader therefore sees either the previous complete checkpoint or
  the new one, never a mixture, whatever moment a job is killed at. Measured: see
  [FINDINGS.md](FINDINGS.md). The property is stated rather than the mechanism because rename is atomic
  on POSIX file systems and is not on most object stores;
  [STORAGE-BACKENDS.md](STORAGE-BACKENDS.md) records what would achieve it elsewhere.
  On a file system the names are fixed: `<root>/<checkpoint>/part-00000.h5` and so on, one per writer,
  each written as `….h5.tmp`; `<root>/<checkpoint>/manifest.json`, listing each part's name and size
  (`{"abmio_manifest": 2, "checkpoint": …, "sequence": 41, "step": 4100, "time": 68.5, "time_unit": "min",
  "parts": [{"name": …, "bytes": …}]}`); and `<root>/latest` (`{"abmio_pointer": 2, "checkpoint": …, "sequence": 41}`).
  `sequence` numbers the checkpoints from 1, each higher than the one before, also when a resumed run goes back in steps.
  It is in `latest` too, so that the count goes on if the checkpoint before was deleted. Step and time are those of
  `abmio.Simulation`; the time is finite, and its unit at most 64 printable ASCII characters. Format 1, of 0.3 to 0.5.2,
  had no number and is refused. Every file is flushed to disk before its rename and the
  directory after it. A reader follows the pointer, refuses a manifest with another name or number, and
  refuses a part that is missing or whose size differs. Names are letters, digits, `.`, `_` and `-`, so
  none read from these files can leave the directory. No checkpoint is deleted; which ones to keep is
  the simulator's choice. A writer that does not finish deletes its own `….h5.tmp`, and says so through
  `CheckpointOptions::notify` (`abmio/notice.h`), which a simulator connects to its log. With several folders
  (`abmio/save.h`) each has its own `latest`, and the numbers go on from one folder to another and may have gaps;
  and each also has `<root>/newest`, which says where the newest checkpoint of the whole run is
  ([SAVE-FAILURES.md](SAVE-FAILURES.md)). `FindLatest` does not need it.
- **A checkpoint that has been visible is never written again; one that never was may be.** A run killed between the manifest and the pointer
  leaves one, whose number the pointer has not reached. The cases are in [SAVE-FAILURES.md](SAVE-FAILURES.md), *A checkpoint left
  just before it became visible*.
- **At large process counts, writers are grouped.** One file per process is the form that must always work,
  not the form to use at any scale: on a parallel file system, tens of thousands of files per checkpoint
  become a metadata bottleneck, and closing them can cost more than the step that produced them. Writers are
  then grouped, one file per node or per some hundreds of ranks, which is the same arrangement HDF5 subfiling
  and ADIOS2 provide. Cloud object storage pulls the other way, favouring many independent objects, which is
  another reason the per-process form is the one that must always work. Where the crossover lies is a
  measurement nobody has made here yet.

## Exchange between processes

The simulator decides which agents go to which neighbouring process, either because they move there or because
they are needed as read-only copies near a border. abm-io then:

1. packs the fields with the *exchange* role into rows or columns;
2. optionally encodes the difference from the previous frame sent to the same neighbour;
3. optionally compresses, which pays off on slow links;
4. unpacks on the receiving side into memory that the receiver owns and reuses, so the steady state allocates
   nothing per agent.

Only fixed-size fields travel that way, as elements in rows or columns. **Variable-length data takes another
path**: vectors, strings, nested records and the lists of behaviours are written after them, with their
counts and offsets in the message, because a reusable arena suits fixed-size data and nothing else. The two
are separate by design, not crammed together.

Decoders validate every frame, and fuzzing covers them. The library produces and consumes byte buffers; an
optional module sends them over MPI on a communicator supplied by the simulator, so abm-io never assumes
it owns MPI.

## Files for visualization

From the same schema, abm-io writes **VTKHDF**, the HDF5-based VTK file format: agents as point data (position,
size and every field with the *export* role) and continuum fields as image data. ParaView, PyVista and other
VTK readers open these files directly, so neither the simulator nor abm-io needs to link a visualization
library.

## Performance contract

- The cost of packing an agent is measured against the **gather bound**: the time it takes just to read the
  fields involved. The prototype stays within 1.25–1.55× of that bound; the library must stay within 1.6×.
- Steady-state exchange performs no per-agent allocation and no virtual call per field.
- Every change runs the benchmarks on a dedicated machine, and a slowdown beyond the agreed tolerance blocks it.
- Checkpoint writing should approach the bandwidth of the file system, and is measured the same way.

## Testing contract

- Round-trip tests for every field kind, in rows and columns, with and without delta encoding.
- Fuzzing of every decoder, on every pull request and in longer scheduled runs.
- Multi-process tests of the exchange.
- Schema-evolution tests: files written by an older schema version must load.
- In each simulator, through its adapter: saving and restoring must reproduce the state exactly, and a run
  continued from a checkpoint must match the uninterrupted run.

## Versioning

The library follows semantic versioning. File formats carry their own version, independent of the library's,
and from 1.0.0 readers keep supporting older format versions; before it they may refuse one, by name.

## Decisions

The questions this contract left open for review, settled in October 2026:

1. **Type identifiers:** a 64-bit hash of the qualified name, with no registry. Simulators, and implementations
   plugged in from outside this repository, can define types without coordinating with anyone. A type
   description may fix its identifier explicitly, so a renamed type keeps reading old files. With 64 bits,
   collisions are negligible; a reader that finds two types with the same identifier reports it and stops.
2. **Parallel checkpoints:** one file per process plus an index file is always supported; a single shared file
   through parallel HDF5 is optional, never required. This avoids depending on parallel HDF5, maps directly onto
   the object storage of commercial clouds, and avoids a single-file bottleneck at large scale.
3. **The generator:** Python with Clang's parser (`libclang`, packaged on conda-forge). It gives the full C++
   parse, and Python is quicker to write and maintain than LibTooling, and the language of the planned analysis
   and front-end tools.
4. **Where the generator lives:** in this repository, so its output and the library change together.
5. **Units:** recorded as metadata only, never converted on writing, so files keep exactly what the simulator
   computed. Readers, and the model descriptions planned for multi-simulator studies, check units for
   consistency when loading.

## Keeping later ideas possible

Two things abm-io does not do today would be expensive to retrofit and cheap to allow for: a part of a
simulation computed by a trained model instead of a solver, and measurements from a running experiment
flowing into a simulation. [LEARNED-OPERATIONS.md](LEARNED-OPERATIONS.md) records what each would need. The
one point that bears on this contract now: an operation that declares which fields it reads and which it
writes can be replaced by a learned one without the engine knowing the difference, so operations deserve the
same discipline as fields.

## References

1. Ntiniakou T, Osborne J, Zhao J, et al. *Open Benchmarking for Cell-Based Multiscale Models: Lessons from a
   Community Initiative.* bioRxiv 2025.07.16.664358 (2025). https://doi.org/10.1101/2025.07.16.664358
2. Friedman SH, Anderson ARA, Bortz DM, et al. *MultiCellDS: A community-developed standard for curating
   microenvironment-dependent multicellular data.* bioRxiv 090456 (2016). https://doi.org/10.1101/090456
3. Breitwieser L, Hesam A, Yağlıkçı AG, Sadrosadati M, Rademakers F, Mutlu O. *TeraAgent: A Distributed
   Agent-Based Simulation Engine for Simulating Half a Trillion Agents.* arXiv:2509.24063 (2026); accepted
   for publication in IEEE Access. https://arxiv.org/abs/2509.24063
4. Breitwieser L, Hesam A, de Montigny J, et al. *BioDynaMo: a modular platform for high-performance agent-based
   simulation.* Bioinformatics 38(2):453–460 (2021). https://doi.org/10.1093/bioinformatics/btab649
5. Ghaffarizadeh A, Heiland R, Friedman SH, Mumenthaler SM, Macklin P. *PhysiCell: An open source physics-based
   cell simulator for 3-D multicellular systems.* PLOS Computational Biology 14(2):e1005991 (2018).
   https://doi.org/10.1371/journal.pcbi.1005991
