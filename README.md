# abm-io

[![CI](https://github.com/markomanka/abm-io/actions/workflows/ci.yml/badge.svg)](https://github.com/markomanka/abm-io/actions/workflows/ci.yml)
[![DOI](https://zenodo.org/badge/DOI/10.5281/zenodo.23731697.svg)](https://doi.org/10.5281/zenodo.23731697)

Checkpoints, exchange of agents between processes, and files for visualization, for agent-based simulators of
multicellular biology. abm-io is built for BioDynaMo and PhysiCell first, and is meant to be adopted by other
simulators as well.

**Status:** early development; the newest release is 0.5.2. Released: the schema, the generator `abm-gen`,
checkpoint files, networks in them, the CMake package, and abm-io's half of the BioDynaMo adapter. In this
repository's tests, a restored run ends exactly like an uninterrupted one; inside BioDynaMo that is still to
be shown. The exchange is a prototype on a test model. Visualization files and the PhysiCell adapter are not
built yet. `docs/VERSIONS.md` has the plan, and `docs/INTEGRATION.md`, *What is built*, the state of each
part. The API and the file formats may change before 1.0.

## Why

Simulators of multicellular systems share needs that lie outside their core algorithms:

- **Checkpoint and restart**, so long simulations can stop and resume exactly. A community benchmark of
  cell-based simulation tools [1] lists neither BioDynaMo nor PhysiCell as supporting it.
- **Consistent, self-describing output**, so results can be compared across tools, as the same benchmark
  recommends, and opened by standard tools.
- **Efficient exchange of agents** when a simulation runs on many processes. TeraAgent [2] showed that
  serialization tailored to the agent model, and delta encoding that exploits how little agents change between
  iterations, make simulations of half a trillion agents possible.

abm-io provides these once, in one library, behind a thin adapter per simulator. It follows principles
published in [1] and [2] and shares no code with the tools described there. `docs/INTEGRATION.md` specifies how
simulators connect.

## What is here

| Path | Content |
| --- | --- |
| `include/abmio/`, `src/` | The library: codecs (rows, columns, delta encoding, compression), exchange with receiver-owned memory, the LZ4 filter for HDF5 |
| `tests/` | Unit, corruption, codec, physics and MPI tests |
| `fuzz/` | Fuzz harnesses for every decoder |
| `bench/` | Benchmarks and baselines; `bench/h5binding/`, the HighFive-or-C-API comparison |
| `tools/abm-gen/` | The generator `abm-gen`, and BioDynaMo's side file |
| `rust/` | The Rust decoder experiment and its proofs, off by default |
| `docs/INTEGRATION.md` | The integration contract: schema, checkpoint files, exchange, visualization files |
| `docs/ROADMAP.md` | Milestones and how progress is tracked |
| `docs/FINDINGS.md` | Measurements and observations behind the design |
| `docs/QUALITY-GATES.md` | The checks every change passes, and how to add the benchmark machine |
| `docs/VERSIONS.md` | What each version number delivers, what 1.0.0 promises, and how a version is cut |
| `CHANGELOG.md` | What each version delivered, the decisions it rests on and the measurements behind them |
| `docs/RATIONALE.md` | Decisions that were questioned: what was rejected, why, and what would change our mind |
| `docs/GENERATOR.md` | How `abm-gen` writes type descriptions from a simulator's C++ headers |
| `docs/STORAGE-BACKENDS.md` | A design note: one contract, several places to put the bytes |
| `docs/LATENCY.md` | A design note: what a step waits for, what threading may change, and the experiments deciding it |
| `docs/AUTHORING.md` | A design note: what descriptions would need so that tools above abm-io can be generated from them |
| `docs/LEARNED-OPERATIONS.md` | A design note: keeping learned operations and live experimental data possible |
| `docs/SAVE-FAILURES.md` | Built for a single process: another folder, or a question to the user, when a checkpoint cannot be saved, and how the user is told |
| `docs/STRUCTURES.md` | A design note: networks and meshes, for the matrix, vessels and scaffolds around cells |

## Build and test

With conda-forge, on any platform (the route BioDynaMo uses):

```bash
conda env create -f environment.yml     # or mamba / micromamba
conda activate abm-io
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

With system packages instead, install the dependencies, then run the same three commands:

```bash
sudo apt-get install cmake ninja-build pkg-config liblz4-dev libhdf5-dev libgtest-dev   # Ubuntu
brew install cmake ninja lz4 hdf5 googletest pkgconf                                    # macOS (Homebrew)
```

To use abm-io from another CMake project, install it and find it as a package:

```bash
cmake -S . -B build -G Ninja -DABMIO_BUILD_TESTS=OFF -DABMIO_BUILD_BENCHMARKS=OFF -DCMAKE_INSTALL_PREFIX=<prefix>
cmake --build build && cmake --install build
# in the other project, configured with -DCMAKE_PREFIX_PATH=<prefix>:
#   find_package(abmio 0.5 REQUIRED)
#   target_link_libraries(my_target PRIVATE abmio::abmio)
```

Before 1.0.0 a request for 0.5 accepts 0.5.x only, since a minor version may change formats and the API.
`abmio_HDF5` tells the other project whether the installation has the checkpoint container. `tests/install`
is such a project, built by CI against an installation.

`CONTRIBUTING.md` covers sanitizer, fuzzing and MPI builds. `-DABMIO_HIGHFIVE=ON` adds the HighFive side of
the binding comparison (`docs/RATIONALE.md`, entry 12); conda-forge and Spack package HighFive, Ubuntu does not.

## Why the design is as it is

[docs/RATIONALE.md](docs/RATIONALE.md) records the decisions that have been questioned: what was chosen,
what was rejected, why, and what would change our mind. Criticism is welcome from anyone, with or without
a patch; specificity is the only thing asked in return.

## Contributing and security

Contributions are welcome; see `CONTRIBUTING.md`. Report vulnerabilities privately, as described in
`SECURITY.md`.

## Citing

Cite abm-io with the DOI https://doi.org/10.5281/zenodo.23731697, which always resolves to the latest version. Each
release also has its own DOI; version 0.5.2 is https://doi.org/10.5281/zenodo.25893567. `CITATION.cff` has the details.

## Licence

Apache-2.0, see `LICENSE`.

## References

1. Ntiniakou T, Osborne J, Zhao J, et al. *Open Benchmarking for Cell-Based Multiscale Models: Lessons from a
   Community Initiative.* bioRxiv 2025.07.16.664358 (2025). https://doi.org/10.1101/2025.07.16.664358
2. Breitwieser L, Hesam A, Yağlıkçı AG, Sadrosadati M, Rademakers F, Mutlu O. *TeraAgent: A Distributed
   Agent-Based Simulation Engine for Simulating Half a Trillion Agents.* arXiv:2509.24063 (2026); accepted
   for publication in IEEE Access. https://arxiv.org/abs/2509.24063
