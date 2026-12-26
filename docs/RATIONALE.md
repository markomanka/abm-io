# Why the design is as it is

Decisions that were questioned, the alternatives, and what would change our mind.

## Why this document exists

A design is a set of choices, most of which look arbitrary from outside and some of which are. Code records
what was chosen; it records nothing about what was rejected, or why, or what would make the choice wrong.
That missing half is what makes a project hard to join, hard to criticise usefully, and hard to correct
years later when the reason has been forgotten and only the habit remains.

So each entry below says what was decided, what was rejected, why, and **what would change our mind**. The
last of these matters most. A rationale that only justifies is a defence; one that names the evidence that
would overturn it is a claim, and a claim can be tested. Where we have no evidence, the entry says so
rather than implying that a preference was a measurement.

This document exists because the project was criticised and the criticism was useful. Some of it was right
and changed the design; some rested on misreadings, and a text that is misread twice has told us where it
is unclear, which is worth as much. Nothing here is softened to make the project look better: an entry
that records a mistake is doing its job.

Criticism of this kind is welcome, from anyone, by any route, with or without a patch. The only thing asked
in return is specificity, because "this is fragile" cannot be acted on and "this breaks when a header uses
a template" can.

---

## 1. The schema is read from C++, not the C++ written from the schema

**Decided.** `abm-gen` parses a simulator's headers and emits `TypeTraits` specialisations.

**The alternative**, and the critique's main recommendation: define the schema in a language-neutral format
and generate the C++ structs from it. That guarantees schema and code agree, removes libclang, and makes
bindings for other languages easy.

**Why not.** BioDynaMo already exists, with tens of thousands of lines of agent and behaviour classes and
an unknown number of user models built on them. The contract's central promise is that user models need no
changes. Generating their classes would mean rewriting them, and rewriting the users' too. The inversion is
the right design for a simulator written against abm-io from the start, and nothing prevents it later: the
schema is already a data structure, so a generator in the other direction is additive.

**What the critique feared, and why it cannot happen.** "Silent mismatches between the compiled struct and
the extracted schema." `abm-gen` emits only names and pointers to members; every shape, element type and
count is derived by the compiler through `ShapeOf`. The parser's opinion about types is never used, so a
parser that misunderstands a type produces a compile error, not a wrong schema.

**The real residual risk** is different: a member or a class *missed entirely*, which no compiler catches.
Class templates are refused outright for this reason. Validation on BioDynaMo's own classes exists to
measure that risk.

**What would change our mind.** A new simulator written against abm-io, where generation is simply better;
or validation showing systematic misses that no reasonable parser can avoid.

## 2. Units are recorded, never converted

**Decided.** Files keep exactly what the simulator computed; the unit travels as metadata and is checked
for consistency when loading.

**The objection.** This helps archiving and hurts interoperability: if one simulator writes micrometres and
another expects millimetres, the friction lands on the user.

**Why the rule stands for checkpoints and exchange.** A conversion is a numerical act: it changes the
bytes, loses exactness, and makes a restart no longer bit-identical. Conversion is a semantic decision that
belongs where semantics live, in the translators of the model description, not in the I/O layer.

**What is worth taking.** The suggestion of canonical units for *export* is reasonable and not in conflict:
checkpoints stay exact, visualisation and analysis files could normalise. Recorded as an open option, not
decided, because nobody has yet been bitten.

**What would change our mind.** Evidence that readers mishandle units in practice despite the metadata.

## 3. Schema evolution: silent defaults → strict by default. **Changed.**

**Was decided.** A field missing from a file takes its default; an unknown field is skipped. Old files stay
readable after a model changes.

**The objection, which is right.** Resuming a checkpoint written before a parameter existed, and silently
giving that parameter a default, can produce scientifically wrong results with no warning. For analysis of
old files the permissive rule is right; for resuming a simulation it is dangerous.

**Now decided.** The two cases are separated. Reading for analysis stays permissive. **Resuming a
checkpoint is strict**: if the schema differs in anything that affects mechanics, the load fails and says
what differs, unless the caller explicitly accepts the defaults.

This is the clearest hit in the critique, and the cheapest to fix now rather than after someone loses a
month to it.

## 4. One file per process, with parallel HDF5 optional

**Decided.** Per-process checkpoint files plus an index are always supported; a single shared file through
parallel HDF5 is optional, never required.

**The objection.** On Lustre or GPFS, 100,000 ranks writing 100,000 files is a metadata bottleneck: closing
the files can take longer than the step that produced them.

**True, and not what was decided.** The decision was *never to require parallel HDF5*, not to write one
file per rank at any scale. The scaling path was named in the design reflection and should have been in the
decision itself: group writers, one file per node or per thousand ranks, or HDF5 subfiling, or ADIOS2.
Cloud object storage pulls the other way, favouring many independent objects over one shared file, which is
part of why the per-process form is the one that must always work.

**Alternatives considered.** Zarr and TileDB are serious options, particularly for object storage. Not
chosen now because HDF5 is what this community already reads without new tools, and because another
dependency needs a reason. Worth revisiting when cloud runs are real rather than planned.

**What would change our mind.** A measurement on a real parallel file system at a few thousand ranks. We
have none, and should not pretend otherwise.

## 5. Arenas and variable-length data

**The objection.** Zero-allocation arenas suit fixed-size fields, not the variable-length data biology
needs: neighbour lists, organelles, lineages. Forcing them into one arena will produce fragile memory code.

**Already the design.** Fixed-size fields travel as elements, in rows or columns; vectors, strings, records
and polymorphic lists are skipped by that path and travel separately, with per-type counts and offsets in
the message header. The separation the critique recommends is what the exchange does.

**That a careful reader concluded otherwise is a fault in our documents,** not in theirs. The contract
describes arenas and zero steady-state allocation without saying plainly that variable-length data takes a
different path.

## 6. The Rust experiment

**Decided.** A bounded experiment: the decoders in Rust behind a C interface, off by default, with a
decision at the end. The C++ decoders ship throughout.

**The objection.** Maintaining two codecs is a drain, and divergence would break exact restart. Decide now:
all Rust, or all C++.

**Why "decide now" was declined.** Deciding without evidence is how a project acquires a dependency it
cannot justify, or forgoes a guarantee it could have had cheaply. The evidence now exists: six proofs,
including memory safety of the LZ4 block decoder over every four-byte block and the round trip on all three
paths; no divergence from the C++ decoder over 216,000 inputs; and a measured cost of four attempts to find
bounds a solver can carry. The divergence fear cannot materialise while only one decoder ships, which is
what differential fuzzing is there to keep true.

**What will decide it.** The benchmark, on the dedicated machine. If the proofs come cheaply and the speed
matches, the codec core moves; otherwise `rust/` is deleted and C++ keeps it with CBMC and fuzzing.

## 7. Delta encoding and discrete events. **Idea adopted as an option.**

**Decided so far.** Levels 1 and 2: skip unchanged columns, and encode changed columns against their
previous version with XOR, shuffle and LZ4. An agent arriving on a rank has no base there and travels as a
full record.

**The objection, which is a good idea.** Biology is full of discrete topological events: division, death,
a new adhesion. Delta-encoding continuous variables is easy; delta-encoding topology changes is not, and
can produce payloads larger than sending the data raw. Use a dual path: deltas for continuous state, a
compact event stream for discrete events.

**Taken as an option for level 3,** where a change bitmap was the sketch. An event stream is likely better
where the events are sparse, and worse where they are dense; which is which is a measurement, not an
argument. Recorded so the choice is made on numbers.

## 8. Checkpoints compress with LZ4, not gzip

**Decided.** Field datasets are chunked and compressed with LZ4 through the registered HDF5 filter, not with
HDF5's built-in gzip.

**What it costs.** The contract used to promise files "readable by any HDF5 tool, including `h5py`, without
abm-io". That promise is now narrower: a reader needs the standard filter plugins, which `pip` and
conda-forge both package, rather than needing nothing at all.

**Why.** At the sizes these files reach, storage is not the constraint; the time spent moving and
transforming bytes is. LZ4 compresses and decompresses several times faster than gzip and compresses less,
which is the right trade when a checkpoint is written every simulated hour and read on every restart. A
writer can still be asked for gzip where a file must reach a reader that cannot install a plugin.

**What it does not cost.** abm-io needs no plugin itself: it registers the filter with `H5Zregister`,
implemented with the LZ4 it already links, so its own reads and writes go through HDF5's ordinary paths.
Tested before the design was fixed: a file written that way is read correctly by `h5py` with
`hdf5plugin`, so the bytes are the registered filter's, not ours (see `docs/FINDINGS.md`). The dependency
falls on third-party readers, not on this library or its build.

An earlier version of this entry said abm-io would hand HDF5 pre-compressed chunks through the direct
chunk write. That works, but it requires the filter to be registered anyway for the dataset to be created
with a mandatory filter, so registering it and using the ordinary paths is simpler and was adopted
instead.

**What would change our mind.** Evidence that the plugin is a real obstacle for the people who read these
files, or a measurement showing the compression step is not on the critical path after all, in which case
the stronger promise would be worth more than the speed.

---

## 9. Whether to compress is decided, not switched

**Decided.** The checkpoint writer takes `off`, `on` or `auto`. `auto` decides from declared inputs: the
storage bandwidth a site configures or a short calibration measures once at start-up, the compressor's
measured rate, and the ratio seen on the first chunks. The decision and its inputs are written into the
file.

**Why there is a decision at all.** Compressing is not free. Our measured gather bound is 27 to 55 ns per
agent, so a million agents of roughly 120 bytes each are read in about 55 ms, an effective 2 GB/s. LZ4
compresses that 120 MB at perhaps 500 MB/s on one core, four times longer than the gather, and the
compressed 15 MB then costs almost nothing to write. On storage faster than the compressor, compressing
therefore makes checkpointing slower, by roughly a factor of two on local NVMe; on a shared file system
giving a node a few hundred megabytes per second, it makes it faster. The crossover sits near a gigabyte
per second at our ratios, which is exactly the range separating a laptop from a cluster. Neither answer is
right everywhere, so neither is a good default to hard-code.

**Alternatives rejected.**

- *A manual switch alone.* It asks the user to know their file system's bandwidth and the compressor's
  rate, which few do, and to revisit it whenever either changes. The switch remains, as `off` and `on`,
  for those who do know.
- *Deciding from live timings.* Tempting, and wrong: two runs of the same simulation on the same machine
  would write different files depending on load, which is a poor property to debug or audit against.
  Declared inputs keep the decision reproducible, and recording them keeps it explicable.

**What it must never do, and this is proved rather than intended.** The decision cannot change the data:
two checkpoints of the same simulation written with different decisions restore identically. That is what
makes the policy safe to retune later, by us or by a site, without anyone re-examining whether the science
still holds.

**What the proofs cover, and what they do not.** The rule multiplies two of its inputs, and a bit-blasting
solver builds a multiplier as wide as the words it is given: 64 symbolic bits on both sides does not finish
in fifty minutes, and 32 bits, which covers every rate these files will meet, finished on some runners
and not on others, as the nightly of 8 November 2026 showed. Nonlinear arithmetic over wide words is a
different wall from the path explosion that bounded the decoder proofs, and worth knowing before
designing the next thing to be proved.

The way past the wall was to notice that monotonicity in the storage bandwidth does not depend on what
the product is. The rule is now written in two steps, a threshold computed from the compressor and the
ratio alone and a comparison of the storage against it, and the bandwidth proof takes the threshold as a
symbolic number: it holds for every threshold and the full 64 bits of both bandwidths, and the solver has
only a comparison to build. Since `decide` is the comparison applied to the computed threshold, the
property carries over to it by substitution, with no solver involved. The ratio proof still needs the
multiplier, because it is the product's own monotonicity in one factor that it states; it stays over 32
bits and is the slow one.

**What would change our mind.** A measurement placing the crossover somewhere else, which would move the
rule rather than remove it. The first measurements, from the binding comparison in `docs/FINDINGS.md`, go
the other way: compressing costs a factor of 2.0 and 1.8 on two machines writing to memory, with the
compressor faster than assumed, so the crossover sits where the arithmetic put it or a little higher. Or evidence that HDF5's filter pipeline, which compresses on one thread per
process, is the real ceiling: then the answer is not a better policy but compressing chunks on several
threads and handing them over with the direct chunk write, which was prototyped and works.

---

## 10. A checkpoint becomes visible only when it is complete

**Decided.** Parts are written to temporary names and renamed; a manifest listing them is written last and
renamed; the pointer to the newest checkpoint is replaced last of all. A reader sees the previous complete
checkpoint or the new one, never a mixture.

**Why, with numbers rather than argument.** A hundred writers were killed at random moments during a
checkpoint. Written in place, with the pointer moved first, the reader saw a complete checkpoint 15 times,
a partial one 81 times, and 4 times a file that was listed and could not be opened. With the manifest, 100
times out of 100 it saw a complete checkpoint. The full measurement is in `docs/FINDINGS.md`.

The four corrupt cases are the reason this is not a refinement. A partial checkpoint announces itself; a
corrupt one is found only when a job has queued, started and taken its nodes.

**Where the idea comes from.** The data-lake table formats, which solved the same problem for the same
reason: many writers, no transactions, and readers who must never see a half-written state. This is the one
idea from the database world that transfers to our write path intact. The rest of that machinery, logging,
locking, multi-version visibility, exists to resolve conflicts between transactions, and a checkpoint has
none: each rank owns its agents and nobody updates another's.

**What it costs.** One rename per part, one small file, one more rename. Nothing measurable against the
write itself.

**What it did not cover until 26 December 2026.** The experiment killed writers; it did not fill the disk. HDF5
writes much of a file as it closes, and that answer was not checked, so a part cut short could be renamed and
listed. It is checked now, and tested with every write and flush failing in turn (`docs/FINDINGS.md`, *A disk that
fills up*). "Complete" means that the system confirmed every write, not that the writer reached its end.

**What would change our mind.** A storage system where rename is not atomic, which is most object stores:
there the same guarantee needs a conditional write or a versioned pointer instead, and the experiment should
be repeated against one before any cloud backend is trusted, as
[STORAGE-BACKENDS.md](STORAGE-BACKENDS.md) records. That is why the rule is stated as "becomes
visible only when complete" rather than as "rename the manifest": the property is what matters, and the
mechanism for achieving it will differ per backend.

---

## 11. A changed dependency stops a resume, and may be let through by name

**Decided.** A checkpoint records what the run depended on. Resuming when something that affects results
has changed fails, naming every change. The caller may accept changes **by naming each component**, never
with a flag that accepts everything, and each acceptance is written into `/lineage` and carried by every
checkpoint afterwards.

**Why not simply refuse.** A solver's version often changes because it was wrong before. Refusing would
force a choice between an obsolete dependency and starting again, and would push people towards whatever
switch makes the check go away, which is how such checks die.

**Why not simply warn.** A warning is read once and then scrolls past. The thing worth keeping is not the
moment of consent but the record of it: a run that continued across a changed solver is not the run it
started as, and that should be legible years later, in the file, without anyone remembering.

**Why by name.** A blanket acceptance is a habit; naming the component is a sentence someone has to mean.
It also degrades well: a new difference appearing later is not covered by yesterday's acceptance, so the
check fires again precisely when something new has changed.

**What this costs in reproducibility, stated plainly.** A run with lineage rows is reproducible from its
checkpoints and its lineage together, and is not reproducible from its original seed alone. Both facts are
in the file, which is the most that can be true at once.

**What would change our mind.** Evidence that people accept changes routinely without reading, which would
mean the acceptance is too easy and should require the reason field to be non-empty; or a use where the
lineage grows unmanageably, which would mean summarising it rather than dropping it.

---

## 12. HDF5's C API, not HighFive: decided by the rule below, not by preference

**Decided on 10 November 2026: the C API.** The rule below was written before the measurement, and two of
its clauses fail for HighFive, either of which would have been enough:

- *Packaging (4).* The rule asks for conda-forge, Spack and Homebrew. Homebrew has no `highfive` formula:
  `formulae.brew.sh/api/formula/highfive.json` answers 404, while `hdf5` is there.
- *Capability (1).* The rule allows one documented escape hatch. HighFive needed three C calls: declaring
  the filter, setting the fill time, and listing a dataset's filters.

Nothing else spoke against it: the files were byte for byte identical, memory was bounded by the chunk on
both sides, the timings differed by less than the noise on two machines, and HighFive's implementation was
40 % shorter. Those are recorded in `docs/FINDINGS.md`. The dedicated-machine measurement the rule names was
never made and is no longer needed, since a tie goes to the C API in any case. The container is therefore
written against the C API, and the HighFive binding leaves the tree with the comparison harness when the
container's own binding replaces it.

**The rule, as it was written while the question was open.** The checkpoint container talks to HDF5 either
through its C API directly or through HighFive, a header-only C++ wrapper over that API. Each side has an
obvious argument (the wrapper is shorter to write; the C API is one dependency fewer) and neither argument
is a measurement, so the choice is made by the comparison below, and this entry records the rule first so
that the result cannot shape it.

**What is compared.** The same small writer and reader, written twice: a handful of agent columns written
chunk by chunk into extendable, LZ4-compressed datasets, a record and two tables with strings, read back
whole. Both live in `bench/h5binding/`, behind one interface, so the harness and the tests do not know
which they are running.

**The questions, in the order they weigh.**

1. **What each can do without falling back to the C API.** Four things the contract requires: declaring
   the registered LZ4 filter (32004) on a dataset; sizing the chunk cache per dataset; variable-length
   strings in tables; chunk-bounded writing, that is extending a dataset and writing one chunk's worth at a
   time. For each, the answer is *native*, *through an escape hatch the binding documents and keeps* (a raw
   property-list call, an exposed `hid_t`), or *not possible*. Registering the filter itself is `H5Zregister`
   on either side and is not counted.
2. **Whether the files are the same.** Compared with `h5diff` (contents), `h5dump -pH` (structure and
   storage layout) and `cmp` (bytes); each reader reads the other's file; `h5py` with `hdf5plugin` reads
   both. Different bytes with identical contents and layout are a note, not a fault.
3. **Throughput and peak memory**, writing and reading, with and without the filter, at a size where the
   chunk bound matters. These count only from the dedicated machine; numbers from a shared sandbox are
   recorded to catch a gross difference and for nothing else.
4. **Build and packaging cost.** Whether the binding is packaged where abm-io is built: conda-forge and
   Spack (the routes the contract names), Homebrew and Ubuntu's archive (the CI matrix). Which HDF5 versions
   it supports, since conda-forge ships HDF5 2.x and Ubuntu 1.10. The length of each implementation.

**The rule.**

- HighFive is chosen if every item of (1) is native or goes through one documented escape hatch; the files
  read interchangeably (2); on the dedicated machine it is within 5 % of the C API's throughput and 10 % of
  its peak memory (3); it is packaged on conda-forge, Spack and Homebrew, and supports the HDF5 versions
  the build matrix uses (4); and its implementation is shorter than the C API's by enough to notice, which
  is set at one third fewer lines, because brevity is the whole of what a wrapper offers.
- The C API is chosen if any of those fails. A tie, or a difference inside the noise, goes to the C API,
  for the reason entry 4 gives: another dependency needs a reason, and "about the same" is not one.
- Whichever is chosen, the filter, the chunk cache, the strings and the chunk-bounded writing are tested the
  same way, so the choice can be reversed later on the same evidence.

**What would change our mind afterwards.** A binding that is chosen and then falls behind HDF5 releases, or
a C API implementation that grows past the point where the wrapper's brevity would have paid: both are
visible in the repository, and the comparison can be rerun.


---

## 13. Variable-size fields: values and offsets, not HDF5's variable-length type

**Decided** in November 2026, before the reader is written, since the reader is built on whatever the file
holds. Three layouts were weighed for fields whose length differs per agent (neighbour lists, concentrations):

- **HDF5's variable-length type**, as strings are stored: one dataset per field and the simplest writer, but
  HDF5 compresses only the pointers; the elements sit in a global heap outside the chunks, uncompressed, which
  breaks the chunk-bounded writing of `INTEGRATION.md` and leaves a large checkpoint mostly uncompressed. It
  would also trust HDF5's handling of variable-length data with files abm-io is meant to treat as untrusted.
- **Values and n end offsets**: every dataset of a type keeps n rows, but the convention matches no format a
  reader is likely to know.
- **Values and n + 1 offsets starting at 0**, as Apache Arrow and Parquet do and as VTKHDF does for cells:
  ordinary columns, compressed and appended chunk by chunk like the others; validated by one short rule
  (starts at 0, never decreases, ends at the length of `values`); read by NumPy and wrapped by `pyarrow`
  without copying.

The third was chosen. It costs a group of two datasets per such field and one row more in `offsets` than in
the other columns, both written down in `INTEGRATION.md`. The second would have been defensible; the first
not, at the sizes abm-io is for.

**What would change our mind.** A consumer that matters and reads HDF5's variable-length type but not two
plain datasets; none is known. The layout is versioned with the file format, so a change before 1.0.0 is
possible and would be recorded as any format change is.

---

## 14. Checkpoints keep full precision; StoredAs narrows visualization files only

**Decided** on 21 November 2026, before simulators write checkpoints outside the test suite. A field
declared `StoredAs(float32)` for a `float64` member was refused by the checkpoint writer; it is now stored
at the member's own precision, and the declaration applies to visualization files.

**Why.** A checkpoint's one promise is an exact restore, which the acceptance test of 0.3.0 checks bit for
bit. A narrowed field breaks it silently: the run continues from rounded values and diverges from the run
that never stopped. Refusing such fields, as before, would have blocked every simulator type that
declares a narrower type for its output, for a reason that has nothing to do with checkpoints.

**What it costs.** Larger checkpoints for those fields, which LZ4 partly recovers.

**What would change our mind.** A checkpoint size that matters more than exactness for some use, such as
archiving a long run's history rather than restarting it. Narrowing could then be added as an explicit
option of the writer, recorded in the file; adding it later is additive, whereas narrowing by default
could not be taken back from files already written.

---

## 15. The BioDynaMo adapter is split between abm-io and the fork

**Decided** on 12 December 2026, before the adapter (issue #19) is written. The adapter has four parts: the
declarations of BioDynaMo's own types (`FieldTraits` for its vectors, identifiers, agent pointers and
uBLAS vectors); the build step that runs `abm-gen` within `bdm_add_executable`; the runtime glue that
walks agents to save them, rebuilds them on restore, resolves identifiers, finds diffusion grids again and
hooks into the scheduler; and the acceptance test, that `cell_division` restored ends bit for bit like an
uninterrupted run.

**Chosen:** the first two in abm-io, tested on the fork's headers at a pinned commit as `abm-gen` already
is; the last two in the fork, which consumes abm-io at a pinned commit until abm-io is packaged (0.9.0; 0.7.0, then 0.8.0, before the two renumberings of 13 December 2026).
The fork finds abm-io with `find_package(abmio)`, from abm-io built and installed at that commit in its CI,
and never takes abm-io's sources into its own build; abm-io's install rules and CMake package therefore
arrive before packaging. The interface between the two halves is shared, and a change to it is made by a pair of pull requests,
one per repository.

**Rejected:**

- **All in abm-io:** abm-io's CI would have to build BioDynaMo, and every change to the fork's internals
  would break abm-io's pin.
- **All in the fork:** workable, and the simplest for a first restore, but the type declarations and the
  build step would then be tested only where BioDynaMo is built, and a second simulator would find no
  pattern to follow in abm-io.

**Why.** The split keeps the standard and its interfaces under abm-io's tests, where a second simulator, a
flavour of PhysiCell for instance, would follow the same pattern; and it leaves the code that touches
BioDynaMo's internals where those internals change.

**What it costs.** Coordination: the shared interface moves only by pairs of pull requests.

**What would change our mind.** An interface that changes so often that pairs of pull requests become the
main cost of the work; or BioDynaMo adopting abm-io upstream, which would make the fork's half part of
BioDynaMo itself.

---

## 16. The matrix is environment, not agents

**Decided in part** on 12 December 2026, while designing how abm-io would carry the matrix around cells
([STRUCTURES.md](STRUCTURES.md)).

**Decided:** segments of matrix are not agents. The matrix guides, bounds and skews what cells do without
acting itself, and agents for its segments would multiply what a simulator schedules for no behaviour.
It is treated as environment, as diffusion grids are: read and written by agents, updated by operations of
its own, with identities that survive a resume where cells change it.

**Then open, decided on 13 December 2026 (entry 18):** whether a given matrix is represented as fields on a
grid (F), as a discrete network that is not agents (N3), or both together, which is allowed. A mock run
measured the cost of each (bytes, identity stability, partition cuts, local queries, and what a field
loses of a network); the choice per model remains a modelling decision.

**Rejected:** segments as agents (N2), the choice PhysiMeSS made for fibres, for the reason above.

**What would change our mind.** A model in which segments behave by themselves, such as a matrix component
that self-assembles by its own rules; or a measurement showing that a simulator's agent machinery handles
the matrix more cheaply than a separate structure with its own index.

## 17. Identifier columns are shuffled before LZ4

**Decided** on 13 December 2026, from the measurement in [FINDINGS.md](FINDINGS.md), *Identifier columns:
a byte shuffle before LZ4*.

**Decided:** a compressed column whose elements are identifiers (element type `kAgentId`: agents' own
identifiers, references to them, the ends of an edge, the nodes of a segment, the keys or values of a map
of them) passes through HDF5's built-in byte shuffle before the LZ4 filter. Other columns do not.

**Why.** An identifier is a 64-bit integer whose high bytes rarely change from row to row; LZ4 alone, looking
for repeated byte sequences, stored one in 4 bytes. Grouping the bytes of equal rank first took that to
0.07–0.26 bytes in identifier order and to 2.6 in spatial order, and made writing and reading faster. The
shuffle is part of HDF5 itself, so every reader, h5py included, undoes it without a plugin, and abm-io's
reader as released in 0.4.0 reads such a column unchanged: it looks only for the LZ4 filter among a column's
filters. The format version therefore stays 1. Bytes a file holds are not part of the contract; what it
restores is.

**Rejected:** a delta before LZ4, which was better only by fractions of a byte where identifiers were still
consecutive, worse elsewhere, and would need a filter readers lack or a change to what a column means;
the shuffle on every column, which enlarged a column of few distinct values by up to 143 %.

**What would change our mind.** A real model's agent tables on which the shuffle loses; or a reader in use
that cannot apply HDF5's own filters, which no HDF5 build known to us lacks.

## 18. Networks are a structure kind, and every space of identifiers records its next

**Decided** on 13 December 2026, from the mock run in [FINDINGS.md](FINDINGS.md) (*The matrix as fields,
as a network, or as agents*; *Identifier columns*) and the layout proposed in [STRUCTURES.md](STRUCTURES.md).

**Decided:** a checkpoint may hold networks, `/structures/<name>` with tables `nodes` and `segments`, each
row with an identifier kept for life and each segment's ends as node identifiers; F, a continuum field,
stays where fields are, and a model may use either or both. A network is checked when written and when
read, and refused, row named, when malformed. Every space of identifiers, agents and each network's nodes
and segments, records its next identifier in one table, `/identifiers`; a restart starts there rather than
one past the largest identifier left in the file. Files without the table, written before 0.5, keep the
old rule for agents.

**Why.** Identity: N1, nodes as agents and segments as an edge table, cannot tell a re-joined pair from
the segment cut before it, and in the mock about a thousand such pairs arose in 10⁶ segments. Cost: with
identifier columns shuffled (entry 17), N3 costs 0–3 % more than N1 a segment. The next identifier: the
old rule reissues the identifier of the newest object if it was removed before the checkpoint, which a
lineage, a reference held elsewhere or an analysis joining steps would then confuse with a new one; the
mock never hit it, but nothing in a simulation prevents it, for agents any more than for segments. One
table rather than a record per network, as first proposed, because records are named by type while a
network is named by its model, and because the agents needed the same row.

**Open:** how a network is divided among processes, and whether it is exchanged or rebuilt from a shared
file, decided with the exchange in 0.6.0; meshes (M1, M2 in STRUCTURES.md); whether the agents' row
becomes required rather than recommended, once a simulator writes it.

Added on 17 December 2026. The agents' row restores a counter, not an allocator: the BioDynaMo fork reported
on 13 December 2026 that BioDynaMo reuses the indices of removed agents through per-thread free lists, so
after a restart the next identifiers are still unique (the index's reuse counter sees to that) but are not
those of the uninterrupted run, which the restart guarantee asks for. The free lists are the simulator's own
state: they go in `/host/biodynamo`, or in a table abm-io describes if a second simulator needs the same. The
row becomes required only once the fork's `cell_division` restore test passes bit for bit with them restored.
Across processes, TeraAgent ([FINDINGS.md](FINDINGS.md), reference 2) gives each agent a second, global identifier (the rank that
created it and a counter there), created only when the agent leaves its rank or is written to a checkpoint;
whether abm-io's spaces need such a form is decided with the exchange in 0.6.0. Either way lookups go through a
dense index (FINDINGS.md, *Other work read*).

**Rejected:** N1 as the layout for networks, which stays what relations already allow; the spatial index
in the file, which belongs to the simulator; segments as agents (N2, entry 16).

**What would change our mind.** A model whose segments need no identity across a restart, for which N1's
2–3 % fewer bytes would be worth having as a declared option; or a simulator for which checking a network
on every read and write costs more than the checkpoint can carry.

## 19. Field names drop the simulator's member suffix; lookups by name accept both

**Decided** on 15 December 2026. The rule itself dates from abm-gen's design (`GENERATOR.md`, 1 November
2026); its reasons were not written down until a question about how a visualization exporter would find
members by name.

**Decided:** a field's name in the file is its C++ member's name without the simulator's suffix,
BioDynaMo's trailing underscore: `diameter_` is stored as `diameter`. Wherever a person names a field,
the C++ name is accepted too and means the same field: today in abm-gen's side files, and in any lookup
by name built on the descriptions, such as a simulator's list of members to export. Two members that
would share a field name, in one type or along its bases, are refused when the descriptions are
generated.

**Why drop it.** The field name belongs to the file, which is read from Python, by other simulators and by
visualization tools; the suffix belongs to one simulator's code style, where it marks private members, and
says nothing about the quantity. Other simulators name members otherwise, and a file shared between them
should not carry one's convention. The mapping is fixed and reversible, and every table records its type's
name and version, so a file still says exactly what wrote it: nothing is lost for reproducibility.

**Why accept both.** BioDynaMo's users already name members with the suffix: its current visualization
settings list them as `diameter_`, and an exporter that finds members by name (sportokalidis/biodynamo
pull request #50, 15 December 2026) passes those names on unchanged. A lookup that answered only to
`diameter` would break every existing model's settings for no gain. A suffix and no suffix naming the same
field cannot be ambiguous once two members sharing a field name are refused.

**Rejected:** keeping the suffix in the file, which would change every column name written since 0.4.0
and tie the format to one simulator's style; accepting only the field name, for the reason above.

**What would change our mind.** A simulator whose members differ only by a suffix and must both be stored;
or users of the files finding the two names more confusing than helpful, which only use will show.

---

## What this episode taught about the documents

Two of the objections were misreadings, and both are our fault:

- the per-process checkpoint decision reads as "one file per rank, forever", because the scaling path lives
  in a different document;
- the exchange reads as if variable-length data were crammed into the arenas, because the contract never
  says plainly that it takes another path.

A critique that misreads a document twice has found two places where the document is unclear. Both are now
fixed in `INTEGRATION.md`, which says where per-process files stop scaling and what replaces them, and
states plainly that variable-length data does not travel through the arenas.

## Where this came from

An analysis of the public repository, forwarded by a user in November 2026 and probably machine-written.
Its origin was deliberately not weighed: a design argument is right or wrong on its own terms, and this one
was right about three things, including the one that mattered most.
