# Roadmap

abm-io aims to give agent-based simulators of multicellular biology, starting with BioDynaMo and PhysiCell,
checkpoint and restart, efficient exchange of agents between processes, and self-describing files for
visualization, without slowing them down. `docs/INTEGRATION.md` specifies the design.

Each milestone below is a GitHub milestone with one issue per piece of work. A milestone is done when its
issues are closed and its *done when* check passes.

Milestones map to version numbers in [VERSIONS.md](VERSIONS.md), which also says what 1.0.0 promises
and what to do when a version is cut.

| Milestone | Work | Done when |
| --- | --- | --- |
| 0 · Test bed and baselines | CI on every change (build matrix, sanitizers, fuzzing, MPI, coverage, static analysis); a dedicated benchmark machine; a multi-node allocation | Baselines recorded on the benchmark machine; CI green |
| 1 · Schema and generator | Type and field descriptions with roles; the visitor protocol; `abm-gen`, which generates visitor functions from C++ headers; validation on BioDynaMo's agent and behaviour classes | Generated descriptions match hand-checked ones for every class of the test models |
| 2 · Checkpoints | HDF5 checkpoint files: writer, reader, schema evolution, parallel writing | Save and restore reproduce the state exactly; files from older schema versions load |
| 3 · Exchange | The library API for exchanging agents, built on the schema; delta encoding per neighbour; an optional MPI module | Multi-process tests pass; packing stays within 1.6× of the gather bound |
| 4 · Visualization files | VTKHDF output for agents (point data) and continuum fields (image data) | Files open in ParaView and PyVista and match the simulation state |
| 5 · Adapters | BioDynaMo adapter (generated) and PhysiCell adapter (hand-written); MultiCellDS import and export; boundary-behaviour consistency tests | In each simulator, a run continued from a checkpoint matches the uninterrupted run |
| 6 · Release and packaging | Install rules and CMake package (delivered early, after 0.3.0); conda-forge and Spack packages; Linux distribution packages through the Open Build Service, as for BioDynaMo; a DOI per release | Installable from conda-forge, Spack and the Open Build Service; release 1.0 |
| R · Rust decoder experiment | The message and delta decoders in Rust behind a C interface, optional and off by default; Kani proofs of memory safety and round trip on bounded inputs; differential fuzzing and benchmarks against the C++ decoders | The proofs pass, fuzzing finds no divergence, and the decision is recorded: the codec core moves to Rust, or stays in C++ with CBMC and fuzzing |
| Decisions | The open questions of `docs/INTEGRATION.md` | Each decision recorded in its issue |
| *(not scheduled)* | Learned operations and live data from experiments: what to keep possible, in [LEARNED-OPERATIONS.md](LEARNED-OPERATIONS.md) | A design note, not a milestone |
| *(not scheduled)* | Storage backends, and what transfers from the database world, in [STORAGE-BACKENDS.md](STORAGE-BACKENDS.md) | A design note, not a milestone |
| *(for 0.6.0)* | What to do when a checkpoint cannot be saved: fallback folders and a hook, in [SAVE-FAILURES.md](SAVE-FAILURES.md) | Decided on 28 December 2026; the part for a single process was built first, and is complete since 2 January 2027 |
| *(not scheduled)* | Latency and threading, and the experiments deciding them, in [LATENCY.md](LATENCY.md) | A design note, not a milestone |
| *(not scheduled)* | Models as code: what descriptions would need for generated interfaces, typed analysis in Python, traces, and recorded external decisions, in [AUTHORING.md](AUTHORING.md) | A design note, not a milestone |
| *(not scheduled)* | Networks and meshes: the matrix, vessels and scaffolds, and the tools that produce them, in [STRUCTURES.md](STRUCTURES.md) | A design note, not a milestone; networks in checkpoints arrived in 0.5.0 |

Milestones 1 to 4 can overlap; milestone 5 needs 1 and 2 for checkpoints, and 3 for exchange.
Milestone R runs alongside the others: it touches only the decoders, whose message format is fixed
by tests and fuzzing seeds.

## Principles

- **Performance is a requirement.** Changes are to be benchmarked on a dedicated machine, and a slowdown
  beyond the agreed tolerance is to block them. There is no such machine yet (`docs/QUALITY-GATES.md`), so
  today nothing blocks a slowdown.
- **Untrusted input is expected.** Every decoder validates its input and is fuzzed.
- **Formats are documented and versioned.** Files carry their schema, and readers keep supporting older versions.
- **Simulators keep their models.** Adapters describe existing types; models need no changes.

## How progress is tracked

`scripts/bootstrap-github.sh` creates the labels, milestones and issues. It is safe to re-run: existing
milestones and issues are skipped. When the plan changes, update this file, the script and the matching issues
in the same pull request.
