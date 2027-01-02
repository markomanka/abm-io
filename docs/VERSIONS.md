# Versions: what the numbers mean, and the road to 1.0.0

abm-io follows [semantic versioning](https://semver.org). Before 1.0.0 the formats and the API may still
change; after it they may not, except as the rules below allow. This file says what each number will have
delivered, what 1.0.0 promises, and what to do when a version is cut.

## Before 1.0.0

A minor version marks a capability this repository delivers and tests. It does not wait on another
project: validating against a real simulator is part of what 1.0.0 means, not of each step towards it.

| Version | What it delivers | Milestone | State |
| --- | --- | --- | --- |
| 0.1.0 | The first public version: the exchange prototype, the codecs, the test bed, the quality gates | 0 | released 28 October 2026 |
| 0.2.0 | The model: type and field descriptions with roles, identifiers, the visitor protocol, `abm-gen`, the five record types with provenance and lineage, the LZ4 filter registered with HDF5, and the Rust decoder experiment with its proofs | 1 | released 8 November 2026 |
| 0.3.0 | Checkpoints: the writer and the reader, the layout of `docs/INTEGRATION.md`, chunk-bounded memory, the manifest and the visibility rule, the strict resume | 2 | released 21 November 2026 |
| 0.4.0 | Checkpoints of real models, and abm-io as a package: enumerations, maps, nested records and lists of behaviours in checkpoints; the reader's check of format and version; install rules and `find_package(abmio)`; abm-io's half of the BioDynaMo adapter, BioDynaMo's types and the `abm-gen` build step, tested on the fork's headers | 2, and 5 and 6 in part | released 13 December 2026 |
| 0.5.0 | Structures and identifiers: networks in checkpoints, checked on writing and reading; the next identifier of every space, agents included; identifier columns shuffled before LZ4; small tables without whole chunks | 2, and the note on structures (not a milestone) | released 13 December 2026 |
| 0.5.1 | A correction: a checkpoint cut short by a full disk is refused instead of accepted | | released 26 December 2026, from `maint/0.5` |
| 0.5.2 | A correction: descriptions of BioDynaMo's classes compile with GCC | | released 2 January 2027, from `maint/0.5` |
| 0.6.0 | Exchange as a library API on the schema, with delta encoding per neighbour, behind a transport interface (#84) | 3 | next |
| 0.7.0 | Visualization files: VTKHDF for agents and continuum fields | 4 | |
| 0.8.0 | Adapters: the rest of BioDynaMo's (the fork's half), PhysiCell by hand, MultiCellDS in and out | 5 | |
| 0.9.0 | Packaging: conda-forge and Spack; Linux distribution packages through the Open Build Service, as aimed for BioDynaMo ([fork issue #11](https://github.com/markomanka/biodynamo/issues/11)); and the rules a package's release follows | 6 | |

**Renumbered on 13 December 2026.** Until then 0.4.0 was exchange, and every version after it one lower.
What arrived after 0.3.0 changed formats (maps, enumerators checked on resume) and interfaces (new
headers, an installed package, the build step), which a patch version may not; and the BioDynaMo fork,
which finds abm-io with `find_package(abmio)`, needed a version number that tells it apart from 0.3.0.
So 0.4.0 was released for what had arrived, and the plan moved up by one. Milestones keep their numbers
(`docs/ROADMAP.md`); versions and milestones no longer correspond one to one.

**Renumbered again on 13 December 2026, in the evening.** What arrived after 0.4.0 again changed the format
(`/identifiers`, `/structures`) and the interface (`WriteNetwork`, `SetNextIdentifier`), which a patch
version may not; and the fork, writing the agents' next identifier in its restore glue, was told it could
ask for tag `v0.5.0` before that tag existed, when 0.5.0 was still exchange. Pinning a commit instead
would have had `find_package(abmio 0.4)` accept a build that was not 0.4.0. So 0.5.0 was released for
what had arrived, and the plan moved up by one again: exchange is 0.6.0, visualization 0.7.0, adapters
0.8.0, packaging 0.9.0.

**Where the road to 1.0.0 stands, 26 December 2026.** The first promise below needs a released BioDynaMo
that saves and restores through abm-io. At the BioDynaMo consortium meeting of 15 December 2026 the fork
(`markomanka/biodynamo`) was presented as a candidate for technical review, BioDynaMo's current dependency
was said to remain in its core input and output and in its reflection while a replacement is developed, and
standardised input and output was named among the consortium's priorities for 2027–2029. On 26 December
2026 the consortium's chair reported that work had begun on merging the fork's v1.7 into BioDynaMo's
official release. abm-io's plan does not change: each version above is delivered and tested here, and
validation inside a released BioDynaMo remains part of what 1.0.0 means. For 0.7.0, a standalone VTK
exporter now exists in a contributor's fork of BioDynaMo; abm-io's VTKHDF goes ahead independently, and the
interface abm-io proposed for sharing member lookups with that exporter is in `docs/GENERATOR.md`.

**Continuum fields in checkpoints: decided on 28 December 2026.** `/environment` is specified and not in the library, and no version
above said when it comes. It comes after the exchange of 0.6.0 and before the VTKHDF files of 0.7.0, which need the same description of a
grid. The exchange goes first because running on many processes matters to every user of a simulator, while the model that needs these fields,
ATHEoRyOfeverything, is still being tuned; if its port were ready to save substances before the exchange is finished, the order would be
looked at again. It changes the format, so it needs a minor version, and its number is chosen then. What its design must leave
room for is in `docs/STRUCTURES.md`: grids attached to tissue that moves, and statements of what a field's numbers are. Regular grids come first.

**When a save fails: decided on 28 December 2026** (`docs/SAVE-FAILURES.md`). The part for a single process is built before the exchange and
released with it, in 0.6.0.

Install rules and the CMake package (`find_package(abmio)`) were planned for packaging and arrived after
0.3.0, on 12 December 2026, because the BioDynaMo fork consumes abm-io as an installed package rather than
as sources (`docs/RATIONALE.md`, decision 15).

Distribution packages ask more of the build than `find_package` does. What stands on 12 December 2026:
the build downloads nothing and needs GoogleTest only for the tests, as an offline package build requires;
`-DBUILD_SHARED_LIBS=ON` builds, installs and links, but the library carries no versioned SONAME yet, which
distributions expect, and which before 1.0.0 would follow the minor version. Both are for 0.9.0.

A patch version fixes something without changing a format or an interface.

**Formats may change before 1.0.0**, and when one does, its version number in the file or the message is
raised and the change is recorded in `CHANGELOG.md` and in `docs/INTEGRATION.md`. A reader of an older
version says so rather than guessing.

## What 1.0.0 promises

Not a date and not a feature count. Five things, each of which can be checked:

1. **A simulator uses it in earnest.** BioDynaMo saves and restores a real simulation through abm-io, in a
   released version of BioDynaMo, and a second simulator reads those files.
2. **The file format is frozen.** Any 1.x reader reads any 1.y file. Fields may be added; nothing is
   removed or reinterpreted without a 2.0.0.
3. **The API is frozen** in the same sense: additions only within 1.x.
4. **Every decision stands or is marked superseded.** `docs/RATIONALE.md` carries no entry still described
   as open, and the Rust experiment of milestone R has ended in a recorded decision either way.
5. **The quality gates run where they mean something**: the benchmarks on a dedicated machine against
   recorded baselines, not on a shared runner.

Until all five hold, the version stays below 1.0.0 however complete the library looks.

## Cutting a version

The numbers appear in these places and must agree. The checklist:

1. `CMakeLists.txt`: `project(abmio VERSION x.y.z …)`.
2. `CITATION.cff`: `version` and `date-released`.
3. `CHANGELOG.md`: a section for the version, dated, listing what changed, the decisions it rests on by
   their entry in `docs/RATIONALE.md`, and the measurements behind them by their section in
   `docs/FINDINGS.md`. This section is the release's description, and is what Zenodo preserves.
4. `.zenodo.json`: nothing version-specific, but check the authors and the related identifiers.
5. `README.md`: the *Status* paragraph, and the version in the `find_package` example and the sentence after it.
6. `docs/INTEGRATION.md`: the table and the list under *What is built*, read against the code.

A patch version is made on a branch `maint/x.y`, started at the tag it corrects, when `main` already holds
what a patch version may not carry; the correction goes to `main` as well.

Then tag `vx.y.z` on `main`, or on that branch, create the GitHub release with the changelog section as its body, and let the
Zenodo integration mint the DOI. `CITATION.cff` keeps the concept DOI, which resolves to the newest
version; a release's own DOI appears on Zenodo afterwards.

Every check must have passed on the tagged commit, by the rule in `docs/QUALITY-GATES.md`: `skipped` and
`neutral` are acceptable, `cancelled` is not.
