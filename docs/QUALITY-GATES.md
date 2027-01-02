# Test environment and quality gates

Almost every check runs on GitHub-hosted runners. Two need machines you provide: a dedicated benchmark
server, because shared runners are too noisy to catch 5–10% slowdowns, and an HPC allocation, because
hosted runners have neither several nodes nor real interconnects. Both workflows stay idle until you set
the repository variables below.

## Checks

| Layer | Workflow · job | Runs on | When | Guards |
| --- | --- | --- | --- | --- |
| Policies (no global allocator hooks, SPDX headers) and formatting | `ci.yml` · Policy and format | GitHub-hosted | every push and PR | all |
| Build matrix: Ubuntu 24.04 and 26.04 × GCC and Clang; macOS 15 | `ci.yml` · Build and test | GitHub-hosted | every push and PR | all |
| Build and tests with conda-forge packages (`environment.yml`): Ubuntu 24.04 and macOS 15; macOS 26 | `conda.yml` | GitHub-hosted | every push and PR; macOS 26 daily and by hand | packaging |
| `abm-gen` on the BioDynaMo fork's own classes, from its headers at a pinned commit, against a hand-checked expected output, which then compiles with Clang and with GCC 14 and 15 | `conda.yml` · abm-gen on BioDynaMo's classes | GitHub-hosted | every push and PR (not the macOS 26 runs) | generator |
| Install rules and CMake package: abm-io installed, then `tests/install` built and run against it with `find_package(abmio)`; Ubuntu 24.04 and macOS 15 | `ci.yml` · Install and find_package | GitHub-hosted | every push and PR | packaging |
| Unit, corruption, codec and physics tests (CTest) | `ci.yml` · Build and test | GitHub-hosted | every push and PR | all |
| HDF5 tests (label `container`): the LZ4 filter, the binding comparison on the C API; with HighFive too in `conda.yml`, followed by `bench/h5binding/compare.py` | `ci.yml`, `conda.yml` | GitHub-hosted | every push and PR | checkpoints |
| AddressSanitizer + UBSan | `ci.yml` · Sanitizers | GitHub-hosted | every push and PR | all |
| MPI correctness with MPICH and Open MPI, 2 ranks | `ci.yml` · MPI | GitHub-hosted | every push and PR | exchange |
| Jobs that no machine was found for, started again; the verdict on the daily macOS 26 run | `no-machine.yml` | GitHub-hosted | after every run of `ci.yml` and `conda.yml` that did not succeed | all |
| Line coverage ≥ 85% | `ci.yml` · Coverage | GitHub-hosted | every push and PR | all |
| Fuzzing under address and undefined sanitizers | `cflite-pr.yml` (5 min), `cflite-batch.yml` (1 h) | GitHub-hosted | PRs touching code; nightly | security |
| CodeQL, security-extended queries | `codeql.yml` | GitHub-hosted | push, PR, weekly | releases |
| OSV-Scanner | `osv-scanner.yml` | GitHub-hosted | push, PR, weekly | releases |
| OpenSSF Scorecard | `scorecard.yml` | GitHub-hosted | weekly; push to `main` | releases |
| Benchmarks against a stored baseline (±5%) | `benchmarks.yml` | your benchmark machine | nightly; PRs labelled `run-benchmarks` | performance |
| Multi-node MPI | `hpc.yml` | your HPC allocation | weekly; manual | exchange at scale |

`CI passed` aggregates all `ci.yml` jobs; branch protection requires it. `conda.yml` is not part of it yet:
it can join once it has run reliably, so that a shortage of macOS runners cannot block merges. All third-party actions are
pinned to commit hashes of releases at least two weeks old; Dependabot proposes updates weekly.

## Platforms

The same policy holds in the BioDynaMo fork (`CI-COVERAGE.md` there), since the two are to be adopted
together; a change to it is made in both repositories, by a pair of pull requests.

- **Ubuntu: the two newest LTS releases GitHub hosts**, today 24.04 and 26.04, on every pull request.
- **macOS 15 on every pull request**, through conda-forge, unless it changes only documentation (`*.md` files
  and `CITATION.cff`): text needs no Mac, and Macs are few.
- **macOS 26 every day**, at 03:17 UTC on the default branch, and by hand on any branch (`conda.yml`, "Run
  workflow", with "newest macOS" ticked), through conda-forge. It reports and does not block merges,
  because macOS runners are often short.
- **A release, or a recommendation of a commit, needs a passing macOS 26 run on that exact commit**,
  linked where the release or recommendation is stated. A run that never got a machine (cancelled with
  runner `none`, or queued with no jobs) is a missing check, not a pass; so is a pass on another commit.
- **A job that no machine was found for is started again**, twice at most, and a real failure never is (*When no
  Mac is free*, below).
- **Both move together.** When GitHub hosts a new Ubuntu LTS or macOS release, both repositories take
  it, and drop the oldest, in the same pair of pull requests.

Until 11 December 2026 the macOS 26 run was weekly (Mondays at 04:00 UTC). What the fork's record showed
then: its scheduled runs of 23 and 30 November 2026 passed; GitHub created them about ten hours late, between
14:01 and 14:54 UTC; its run of 7 December stayed queued four days with no jobs at all. GitHub-hosted runners
have no queue priority, and scheduled runs start on the default branch only, so a release branch, should this
repository have one, gets macOS 26 by hand. A daily run at an off-peak minute leaves at most a day without a
result when one run is lost. Should hosted capacity stay short, a paid larger macOS runner or a Mac someone
provides would take the scheduled and by-hand runs, never pull requests.

### HDF5 from conda-forge, with and without MPI

conda-forge builds HDF5 three times, and a plain `hdf5` lets the solver choose. Reported by the BioDynaMo fork, and tried on 2 January 2027 on
Linux, with HDF5 2.3.1, GCC 15.3 and HighFive 3.3.0:

| Build of HDF5 | abm-io with HighFive | abm-io without HighFive |
| --- | --- | --- |
| without MPI (`nompi_*`) | builds, tests pass | (not tried apart) |
| with MPICH | builds, tests pass | (not tried apart) |
| with Open MPI, C library 2.39 | CMake stops in HighFive's own package | builds, tests pass |
| with Open MPI, C library 2.17 (`sysroot_linux-64=2.17`) | not tried | programs do not link: `libfabric` needs `getrandom@GLIBC_2.25` |

So `environment.yml` takes the one without MPI, as the fork does. abm-io uses nothing of HDF5's MPI part, and MPI itself may be installed beside it. All the builds
that were looked at are thread-safe. The `conda.yml` jobs on Linux had been given the one with MPICH until then, and no longer test it.

### When no Mac is free

GitHub gives up on a job after about fifteen minutes without a machine: it is cancelled before its first step,
with the message "The job was not acquired by Runner of type hosted even after multiple attempts". Seen here
on 26 December 2026, on a pull request that changed only text, and on most days by the fork's daily run, as its
owner reports. An account on GitHub's Free, Pro or Team plan may also run five macOS jobs at a time
(https://docs.github.com/en/actions/reference/limits), which the two repositories share; one pull request
here asks for three.

`no-machine.yml` looks at every run of `ci.yml` and `conda.yml` that did not succeed (`scripts/ci/no-machine.sh`):

- **only jobs without a machine**: they are started again, up to three attempts in all;
- **anything else**: nothing is started again, so that a real failure is never retried until it passes;
- **the daily macOS 26 run**: its verdict is that of the *Restart jobs that got no machine* run after it. It
  fails for a real failure, or when no daily run has passed for three days, and otherwise says "NOT RUN, no
  machine was free". A *Restart jobs that got no machine* run that succeeds is not a pass on macOS 26, and
  does not count as one for a release.

Seen working on 26 December 2026, the afternoon it was merged. It started again a job of pull request 145 that
had found no machine, and the second attempt passed without anyone's help; two runs on `main` were started
again too. The end of a second attempt calls the workflow once more, so all three attempts are available. The
two on `main` were then cancelled by the next merge, which the workflow told apart from a missing machine and left
alone. Pull request 146, documentation only, asked for no Mac.

**Corrected on 27 December 2026.** Pushes to `main` that changed only documentation skipped macOS too. A
push cancels the run of the push before it, so on 26 December the merge of pull request 146, text alone,
cancelled the macOS jobs of 145 on `main` and asked for none itself. The same content had passed on macOS 15
in pull request 145, so no code went untested, but `main` had no such run of its own. Now only pull requests
skip macOS, and the last push to `main` always asks for it. The workflow that starts jobs again was called
*No machine*, which read like a result; it tests nothing, and its name and each run's title now say so.

Here, Ubuntu 24.04 also keeps Ubuntu's HDF5 1.10 in the matrix, and 26.04 brings a newer HDF5 from Ubuntu
itself; conda-forge provides HDF5 2.x. Ubuntu 22.04 was dropped on 21 November 2026, as in the fork on
17 November. A macOS 15 build with Homebrew's packages also runs in `ci.yml`.

## Repository variables

| Variable | Set by | Effect |
| --- | --- | --- |
| `PUBLIC_REPO` | `scripts/bootstrap-github.sh` | Enables CodeQL, Scorecard and OSV-Scanner, which are free only on public repositories |
| `HAS_BENCHMARK_RUNNER` | you, after registering the machine | Enables `benchmarks.yml` |
| `HAS_HPC_RUNNER` | you, after preparing the site | Enables `hpc.yml` |

## Adding the benchmark machine

1. Bare metal with two sockets and 32 or more cores. Fix the CPU frequency, turn off turbo and SMT,
   and run nothing else on it.
2. Register a self-hosted runner (Settings → Actions → Runners → New self-hosted runner) with the
   label `benchmark`. Prefer ephemeral mode (`./config.sh --ephemeral`) under a service that re-registers.
3. Install CMake, Ninja, pkg-config, LZ4, HDF5, GoogleTest and Python 3.
4. `gh variable set HAS_BENCHMARK_RUNNER --body true`
5. Run Actions → Benchmarks → Run workflow with `record = true`, download the artifact and commit
   `bench/baseline/<host>.json`. That completes milestone 0.

## Adding the HPC allocation

- Many centres forbid persistent runners on login nodes. Use a runner (label `hpc`) on a CI node that can
  submit Slurm jobs, or the centre's own CI integration (for example Jacamar CI for GitLab) mirroring
  this repository.
- Adapt `scripts/hpc/multinode.sbatch` to the site's modules and partitions, then
  `gh variable set HAS_HPC_RUNNER --body true`.

## Safety rules for self-hosted runners

- Never run code from forks. `benchmarks.yml` runs only on schedules, manual dispatch, or pull requests
  from branches of this repository that carry the `run-benchmarks` label.
- Keep Settings → Actions → General → "Require approval for all outside collaborators" enabled.
- Use ephemeral runners, an isolated network and no credentials beyond what the job needs.
