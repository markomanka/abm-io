# Findings

Measurements and observations that shaped the design in `docs/INTEGRATION.md`.

## Exchange performance

Measured with the benchmark in `bench/`, on one core of a 2.8 GHz Xeon, for 20,000 to 1,000,000 synthetic
agents shaped like typical cells (position, diameter, several scalar fields and behaviours):

| Operation | Time per agent |
| --- | --- |
| Gather bound: reading the fields involved, the minimum any encoder pays | 27–55 ns |
| Packing into rows | 38–67 ns |
| Receiving into reused, receiver-owned memory | 17–46 ns |

Packing therefore stays within 1.25–1.55× of the gather bound. The library's target is 1.6×.

**Delta encoding.** Successive iterations change agents only slightly. Encoding each frame as the difference from
the previous one (XOR of consecutive frames, byte shuffling, then LZ4) brings the steady-state exchange down to
about 25 bytes per agent in the benchmark scenario, measured at iteration 25. The idea of exploiting the
iterative nature of agent-based simulations follows TeraAgent [2]; the method here is independent.

## Robustness

Messages between processes, and later files, must be treated as untrusted input. Every decoder checks counts,
offsets, type identifiers and indices before using them, and rejects malformed input without reading or writing
outside the buffer. Corruption tests and fuzzing under AddressSanitizer and UBSan cover every decoder.

## Behaviour at boundaries

Results only compare across simulators if boundaries behave physically. The physics tests in `tests/physics`
reproduce four effects that make agents accumulate at borders:

- **Clamping positions at closed walls** concentrates agents on the wall: 2.7 times the expected density in
  the test. Reflection plus a contact force at the wall removes the effect, at no measurable cost.
- **Chemotaxis at full speed along any normalized gradient**, however small, puts 41% of the agents in the
  first layer even when the gradient is flat. Scaling the speed with the gradient's magnitude,
  speed × |∇c| / (K + |∇c|), avoids it.
- **One-sided gradients at the edge of a grid** that ignore the boundary condition bias movement near the
  walls; ghost cells fix it.
- **A grid that grows with the colony** in open space makes the colony's edge a boundary; padding the grid fixes
  it.

These match the community benchmark's observation [1] that differences between simulators often come from
modelling and numerical choices rather than from the biology.

## Dependencies

Everything abm-io and its users need is packaged by community-maintained ecosystems. On conda-forge, for Linux
and macOS (October 2026): HDF5 2.2.0, HighFive 3.3.0, nlohmann_json 3.12.0, LZ4, GoogleTest, and ParaView 6.2.0
for viewing VTKHDF files. Spack packages the same libraries for HPC clusters, and also Catalyst 2
(`libcatalyst`) for in-situ visualization.

## Checkpoint compression, before the container was written

Tested with HDF5 1.10.10 and liblz4 1.9.4 on Linux, to settle how checkpoints would be compressed before any
container code existed:

| Question | Answer |
| --- | --- |
| Can a dataset declare the registered LZ4 filter (32004) without it being installed? | No. With a mandatory filter, dataset creation fails: "required filter 32004 is not registered" |
| Can abm-io provide the filter itself? | Yes, with `H5Zregister` and the LZ4 it already links; `H5Zfilter_avail` then reports it available |
| Does a round trip through HDF5 preserve the data? | Yes, byte for byte, 8192 doubles |
| How well does it compress? | 65,536 bytes of data to a 7,113-byte file, with 1,024-element chunks |
| Can a third party read it? | Yes: `h5py` with `hdf5plugin` returns identical values and reports the filter as 32004 |

So the compression decision costs abm-io no new dependency and keeps the files readable by the usual Python
tools. The filter's format, which had to be matched exactly for that last row to hold, is the total decoded
size as a big-endian 64-bit integer, the block size as a big-endian 32-bit integer, then each block as its
big-endian 32-bit compressed size followed by its bytes.

The direct chunk write (`H5Dwrite_chunk`) was tried first and works, but it does not avoid registering the
filter, so it was dropped in favour of HDF5's ordinary paths.

## Where the compression crossover lies

The arithmetic behind the compression policy, from one measured number and two that are not yet measured
here and must be before the defaults are trusted:

| Quantity | Value | Source |
| --- | --- | --- |
| Gather bound, reading the fields of an agent | 27–55 ns | measured, see above |
| Checkpointed state per agent | about 120 bytes | fifteen fields of a cell-like agent |
| LZ4 compression rate, one core | about 500 MB/s assumed; 0.8–1.0 GB/s measured through HDF5's filter pipeline | the binding comparison below: the LZ4 write of 44 MB took 44 ms longer than the uncompressed one in the sandbox and 53 ms longer on the laptop |
| LZ4 decompression rate, one core | several GB/s | typical, to measure |

For a million agents: the gather costs about 55 ms, compressing the resulting 120 MB about 240 ms, and
writing the compressed 15 MB almost nothing. Uncompressed, the same checkpoint costs the gather plus
writing 120 MB. Compression therefore pays when the storage is slower than roughly a gigabyte per second,
and costs about a factor of two on faster storage; the binding comparison below measured that factor on
two machines, 2.0 and 1.8, with the compressor faster than assumed, so the crossover moves up with it and
the rule stands. Restoring is the easier direction, since LZ4
decompresses several times faster than it compresses, and is bound by scattering values back into agents.

**What writing the properties found, before any container existed.** Two faults, neither of which a test of
the decision's output would have caught:

- the comparison in the rule was inverted, so the policy would have compressed exactly when it should not.
  A test comparing the integer rule against the timing it was derived from caught it;
- an unknown compression ratio leaned towards not compressing while every other unknown leaned towards
  compressing. Since zero sits at the bottom of an ordered field, the monotonicity property rejected it
  immediately. All unknowns now lean the same way.

## What a reader sees when a checkpoint is interrupted

A writer killed in the middle of a checkpoint is the normal case on a busy cluster or on preemptible cloud
instances, not an edge case. Two layouts were compared by killing a writer at a random moment, a hundred
times each, and asking what a reader then observes. Sixteen ranks, 150,000 agents each, five fields: about
93 MB and 0.12 s per checkpoint, with kills uniformly inside that window.

| Writer | Complete | Partial | Corrupt |
| --- | --- | --- | --- |
| Pointer moved first, each rank written straight to its final name | 15 | 81 | 4 |
| Temporary names renamed, manifest written last, pointer replaced last | **100** | 0 | 0 |

*Complete* means the reader restored a whole checkpoint, *partial* that the pointer named a checkpoint whose
parts were not all there, and *corrupt* that a file was listed and could not be opened at all.

The four corrupt cases are the ones that matter. A partial checkpoint announces itself; a corrupt one is
discovered only when a job has already queued, started and taken its nodes. With the manifest, the reader
always saw a complete checkpoint, falling back to the previous one when the new one had not finished: 100
times out of 100, where the naive layout managed 15.

What this does not cover, and why the contract states a property rather than this mechanism, is in
[STORAGE-BACKENDS.md](STORAGE-BACKENDS.md), together with the two experiments still outstanding.

The mechanism is ordinary and cheap. Renaming within a directory is atomic on POSIX file systems:
a reader opening the name finds either the old content or the new one, never a mixture. Writing the parts under temporary names, then the
manifest, then the pointer, makes that atomicity cover the whole checkpoint rather than one file.

## HighFive or the C API: the comparison, first run

The rule is `docs/RATIONALE.md` entry 12, written before this ran. The harness is `bench/h5binding/`: the
same checkpoint writer and reader on the C API and on HighFive 3.3.0 behind one interface, five agent
columns written one chunk at a time into extendable datasets, a record and two tables with variable-length
strings, read back block by block and checked against the generator. `abmio_h5binding_compare` times each
phase in a child process and reports its peak resident size; `compare.py` runs it and then `h5diff`,
`h5dump -pH`, `cmp` and `h5py` on the files. Run here on a shared sandbox (Ubuntu 24.04, HDF5 1.10.10,
GCC 13), which settles the capability and file questions and nothing about speed.

**1. What each can do without the C API.** Of the four things the rule names, HighFive does three natively
(the chunk cache through `Caching`, variable-length strings through `std::vector<std::string>`, chunk-bounded
writing through `resize` and `select(...).write_raw`) and the LZ4 filter through one escape hatch: it has
properties for gzip, szip and shuffle but none for a filter by identifier, so the filter is a class of our
own with `apply(hid_t)` around `H5Pset_filter`, which `DataSetCreateProps::add` accepts. That is the hatch
HighFive documents, and it passes the rule as written.

The measurement then found two more C calls the rule had not listed, both in `bench/h5binding/highfive.cc`,
marked where they occur. **Fill time**: HDF5 leaves the unwritten part of a partial last chunk
uninitialised unless told to fill on allocation, so the same agents gave files that differed in 17 bytes
from one run to the next, in bytes nobody wrote; `H5Pset_fill_time(H5D_FILL_TIME_ALLOC)` fixes it, and
HighFive has `AllocationTime` but no property for the fill time. This is a finding about the container
rather than the binding, since the C API needs the same call and a checkpoint must be reproducible byte for
byte. **Listing a dataset's filters on reading**: HighFive reports gzip and shuffle as properties, not an
arbitrary filter's identifier, so the test that checks the filter went in uses `H5Pget_filter2` on the
`hid_t` HighFive exposes. Counting everything, HighFive needed three C calls where the rule allowed for one
and named four capabilities; whether the two it did not name count against HighFive is for the decision to
say, and it is recorded here so that it can.

**2. Whether the files are the same.** Byte for byte identical, compressed and uncompressed, once both
fill on allocation: `cmp` finds no difference, `h5diff -c` no difference in contents or properties,
`h5dump -pH` the same structure and layout. Each binding reads the other's files. `h5py` with `hdf5plugin`
reads all four, reports the filter as 32004, the chunks as declared and `affects_results` as booleans
(both bindings write the enumeration h5py uses, HighFive natively, the C API by eight lines). The HDF5
command-line tools decode the LZ4 datasets only with the plugin on `HDF5_PLUGIN_PATH`, which `hdf5plugin`
ships; without it `h5diff` exits 2 on these files. One more thing fell out: `h5diff` finds the compressed and
the uncompressed file of the same binding identical in contents, which is the compression invariant of
`INTEGRATION.md` observed at the file level.

**3. Throughput and peak memory, indicative only.** A million agents, 44 bytes each, chunks of 16,384:

| Phase | C API | HighFive |
| --- | --- | --- |
| Write, uncompressed | 1,084 MB/s | 1,240 MB/s |
| Write, LZ4 | 519 MB/s | 543 MB/s |
| Read, uncompressed | 1,108–1,712 MB/s | 1,465–1,701 MB/s |
| Read, LZ4 | 804–819 MB/s | 746–788 MB/s |
| Peak resident size, any phase | 15–17 MiB | 15–17 MiB |

The differences are inside the run-to-run noise of a shared machine; the rule's thresholds (5 % and 10 %)
wait for the dedicated machine. Two things do hold whatever the noise. **The chunk bounds the memory:** at
ten million agents the files are 497 MB and 126 MB and the peak stays at 17–18 MiB, as the contract
requires. **LZ4 costs a factor of two on fast local storage**, 519 against 1,084 MB/s, which is what the
compression policy's arithmetic predicted and the reason `auto` exists.

**4. Build and packaging cost.** HighFive 3.3.0 is on conda-forge (six platforms) and in Spack; it is not
in Ubuntu 24.04's archive, so the Ubuntu jobs of the CI build only the C side and the conda jobs build both;
Homebrew was not checked from where this ran. It supports HDF5 2.x, which conda-forge ships, and 1.10, which
Ubuntu does. The HighFive implementation is 252 lines of code against 415 (blank lines and comments excluded), forty per cent fewer, over the
rule's one third; its translation unit compiles in 4.6 s against 1.6 s, the price of a header-only template
library, paid once per file that includes it. One C API detail the comparison surfaced: `H5Dvlen_reclaim`,
which frees the strings HDF5 allocates on reading, was renamed `H5Treclaim` in 1.12 and the old name is
gone from 2.x, so the C side carries a version check that HighFive hides.

**Second run, on a laptop.** The same build on an i9-12900HK under Ubuntu 26.04 (20 threads, `powersave`
governor, nothing else running, files on a tmpfs, chosen so that no disk sits between the bindings), from
conda-forge packages: HDF5 2.2.0, HighFive 3.3.0, h5py 3.16 with hdf5plugin 7.1. Everything above held
again: all tests pass on HDF5 2.x, the files are byte for byte identical, h5py reads all four, each binding
reads the other's. Five runs of a million agents, each binding reading its own file; medians, with the
spread between the fastest and the slowest run of the five. **The rates are to memory, not to a disk:**
they measure the binding and HDF5, and say nothing about the laptop's storage.

| Phase | C API | HighFive | HighFive against C API | Spread within a binding |
| --- | --- | --- | --- | --- |
| Write, uncompressed | 69 ms, 637 MB/s | 73 ms, 599 MB/s | +5.8 % | 14 % and 23 % |
| Write, LZ4 | 122 ms, 360 MB/s | 128 ms, 344 MB/s | +4.9 % | 16 % and 17 % |
| Read, uncompressed | 58 ms, 752 MB/s | 54 ms, 810 MB/s | −6.9 % | 33 % and 35 % |
| Read, LZ4 | 87 ms, 507 MB/s | 89 ms, 493 MB/s | +2.3 % | 13 % and 10 % |
| Peak resident size | 45–50 MiB | 46–50 MiB | within 1 % | |

The differences between the bindings are smaller than the differences between two runs of the same
binding, and their sign changes with the phase; at ten million agents they were −7 %, +5 %, +9 % and −2 %
in the same four phases. The peak resident size is the same to within a mebibyte, and still bounded by
the chunk: 46 to 52 MiB from one million agents to ten (the baseline is higher than the sandbox's 17 MiB
because HDF5 2.2 and the conda-forge runtime are larger, by the same amount for both). Writing to
memory rather than a disk, LZ4 still halves the write rate, 360 against 637 MB/s.

**What is decided and what is not.** Questions 1 and 2 are answered, and 4 except for Homebrew. On
question 3 the two machines agree: no systematic difference can be seen, and what can be seen is the
noise of the machine, which on the laptop is 10 to 35 % between runs. The rule asks for the dedicated
machine's 5 %, and a laptop with a boosting clock cannot resolve 5 %; what it can say is that a
systematic cost of that size would have to hide inside a spread three times larger and change sign from
phase to phase, which is not what a cost does. The reason is visible in the code: both bindings make the
same five `H5Dwrite` calls per block of 16,384 agents, and HighFive adds a few function calls around each,
nanoseconds against milliseconds. So the evidence supports the decision, and the two unlisted C calls
are the one fact the rule did not foresee; they are left for the decision to weigh rather than folded
into the rule after the event.

## VeloC as the carrier of a checkpoint file

Experiment 5 of [LATENCY.md](LATENCY.md), run on 8 December 2026 with VeloC 1.8 (commit `977eb74`) and the
harness in `bench/veloc/`. Two ranks each wrote one abm-io checkpoint file of 3,000,000 agents every ten
steps, either through abm-io's store or through VeloC's file-based interface, which takes the file on
node-local storage (here `/dev/shm`) and copies it to persistent storage. One run, on a shared GitHub
runner (`ubuntu-24.04`): indicative, not a measurement on a dedicated machine. A step took 0.060 s.

| Way of checkpointing | Simulation waits per checkpoint | Of which writing the file | Left to the background |
| --- | --- | --- | --- |
| abm-io's store, on the runner's disk, with `fsync` | 0.51–1.09 s | the same | nothing |
| VeloC, synchronous | 0.41–0.46 s | 0.33–0.38 s, to `/dev/shm` | nothing |
| VeloC, active backend or in-process thread | 0.33–0.39 s | the same | about 0.08 s, the copy |

- **The file travels unchanged.** VeloC's copies were the files abm-io wrote, byte for byte, and every run,
  straight or resumed from the persistent copies after the node-local ones were deleted, ended in the
  state of the run without checkpoints. abm-io's format needs nothing to be carried by VeloC.
- **What VeloC moves to the background is the copy, a fifth of the wait.** The rest is producing the file,
  which the application must finish before `VELOC_Checkpoint_end`. Hiding that needs the state copied at
  the step boundary and the file produced by another thread: experiment 3, not something the file-based
  interface offers.
- **The copy is not durable.** VeloC 1.8 never calls `fsync`; 0.08 s for files of this size is a copy into
  the operating system's cache. Much of the difference from abm-io's store is that `fsync`, which the run
  did not time separately. During a background copy the slowest step rose from 0.061 s to about 0.097 s.
- **A flushed checkpoint counts once a link to it exists**, made after the copy, so a copy cut short leaves
  the previous checkpoint in force. On a two-CPU virtual machine (kernel 6.18), a run stopped with the
  in-process thread's last copy unfinished resumed from the checkpoint before it and ended in the reference
  state. On the runner the copy finished before the backend was killed, so this was not observed there.
  The copy's destination is opened without `O_TRUNC`, so a shorter file written over an older one of the
  same name would keep the older one's tail.
- **The default build cannot copy from `/dev/shm` to another file system.** VeloC's default transfer
  method (`POSIX_IO=direct`) uses `copy_file_range`, which failed with `EXDEV` ("Invalid cross-device
  link") on the virtual machine and on the runner alike; every flush failed. The harness builds with
  `POSIX_IO=rw`.
- **In the asynchronous modes a failed copy is reported only by `VELOC_Checkpoint_wait`**:
  `VELOC_Checkpoint_end` succeeded, and on the virtual machine a later restart found no checkpoint and
  started from step 0. A caller must check the wait.
- **A killed backend blocks the next one** on the virtual machine: its socket and ready file stay in
  `/dev/shm`, and the next run's client is refused until they are removed.
- **Cost of adoption:** MPI is required, and VeloC with its six components is built from source (about
  40 s on the virtual machine).

So VeloC can carry abm-io's files for a user who already runs it, and restores them exactly; it does not
provide the write-behind that experiment 3 is about, nor the durability that RATIONALE.md entry 10 requires.

## The matrix as fields, as a network, or as agents: the mock run

The mock run that [STRUCTURES.md](STRUCTURES.md) planned (#110), run on 13 December 2026 with
`bench/matrix_mock/matrix_mock.cc`, without a simulator, on a shared sandbox (Ubuntu 24.04, HDF5 1.10.10,
GCC 13, two cores): bytes and counts are what it measures, times are indicative only. Every layout is
written through abm-io's own `CheckpointWriter`, chunks of 16,384 rows, and read back through
`CheckpointReader`.

**What ran.** Two matrices. A *lattice*: simple cubic struts of 10 µm, radius 1 µm, 48³ nodes (324,864
segments) and 70³ (1,014,300). A *fibre network*: straight fibres of 40 µm, radius 0.2–0.5 µm, directions
drawn as an isotropic unit vector plus one along z and normalised (global order parameter 0.23), clipped to
the box, with a cross-link wherever two fibres pass within 1 µm, and each fibre cut into segments at its
cross-links: 23,000 fibres in a 190 µm box (290,243 segments) and 76,000 in a 283 µm box (1,003,678).
Then eight rounds of remodelling at 64 sites that move 5 µm a round, each round 2 % as many operations as
there were segments, each within 15 µm of a site: half are cuts (the nearest segment within 5 µm), 30 %
deposits (an 8 µm segment along the site's axis, each end joined to the nearest node within 3 µm), 20 %
cross-links (two nodes within 3 µm not yet joined); a node left with no segment is removed. After every
round the network is written as **N3** (a node table and a segment table, each row with its own
identifier, endpoints as node identifiers, the next identifiers as a record) in identifier order and in
spatial order (Morton order of nodes and of segment midpoints), as **N1** (nodes as an agent type, segments
as an edge table without identifiers of their own), and as **F** (per 10 µm voxel, length density and the
length-weighted orientation tensor, six components, derived from the network). Random numbers come from
SplitMix64 and exactly rounded arithmetic, so the same options give the same networks everywhere.
`matrix_mock --quick` runs as a test (`matrix_mock.smoke`); `--large` gives the 10⁶ runs.

**1. Exactness and identity hold, for every layout.** Every file, compressed or not, read back bit for bit
after every round, at both sizes, and `h5py` with `hdf5plugin` reads them all. No segment of N3 changed its
two nodes under the same identifier. A resume from round 4, continued to round 8, gave the uninterrupted
run's network bit for bit, whether the next identifiers came from the record or from the largest
identifier in the file (the rule of `INTEGRATION.md`). Through N1, 121 and 154 new segments (lattice,
fibres; 968 and 981 at 10⁶) joined two nodes that a cut segment had joined, and an edge table cannot tell
them from the old one; a simulator that keeps an identifier per segment in memory would have to reissue
all of them on every restore from N1.

**2. Bytes.** At round 0, then how they grew over eight rounds:

| | Lattice, 3.2 × 10⁵ | Fibres, 2.9 × 10⁵ | Lattice, 10⁶ | Fibres, 10⁶ |
| --- | --- | --- | --- | --- |
| N3, LZ4, bytes per segment | 13.9 | 34.1 | 14.1 | 34.0 |
| N1, LZ4, bytes per segment | 9.7 | 30.8 | 9.6 | 30.8 |
| N3 over N1, LZ4 / uncompressed | +44 % / +20 % | +11 % / +16 % | +48 % / +19 % | +10 % / +15 % |
| N3 in spatial order over identifier order, LZ4 | +2.7 % | +8.7 % | +0.9 % | +9.4 % |
| N3, LZ4, growth over eight rounds (segments; nodes) | +12 % (+1.9 %; +13 %) | +8.8 % (+5.5 %; +9.1 %) | +16 % (+4.6 %; +16 %) | +8.9 % (+6.2 %; +9.0 %) |
| F, h = 10 µm, LZ4, round 0 → round 8 | 0.09 → 0.43 MB | 0.40 → 0.40 MB | 0.20 → 0.71 MB | 1.38 → 1.38 MB |

What N3 adds over N1 is the segment identifier: 8 bytes uncompressed, 3 to 4.6 compressed, because LZ4
alone does little with an increasing 64-bit column (a byte shuffle removes nearly all of it: see
*Identifier columns: a byte shuffle before LZ4* below). Bytes grow with the nodes rather than the segments: deposits add nodes off the lattice's grid, whose
positions compress worse. F is small and its uncompressed size does not change with remodelling; it
compresses only where the matrix is regular (the lattice before deposits), and not at all for the fibres.
Uncompressed sizes rise in steps because HDF5 allocates whole chunks.

**3. Partitions.** Segments whose two ends fall in different subdomains of a recursive coordinate
bisection of the nodes:

| Subdomains | 2 | 4 | 8 | 16 | 32 | 64 |
| --- | --- | --- | --- | --- | --- | --- |
| Lattice, 3.2 × 10⁵ | 0.71 % | 1.42 % | 2.13 % | 3.55 % | 4.96 % | 6.38 % |
| Fibres, 2.9 × 10⁵ | 0.70 % | 1.42 % | 2.51 % | 4.04 % | 5.67 % | 7.28 % |
| Lattice, 10⁶ | 0.48 % | 0.97 % | 1.45 % | 2.44 % | 3.43 % | 4.45 % |
| Fibres, 10⁶ | 0.48 % | 0.95 % | 1.65 % | 2.72 % | 3.76 % | 4.84 % |

Remodelling changed these by less than 0.4 points. They fall with size as surface over volume does, and
the fibres' 40 µm reach costs them little more than the lattice's 10 µm struts. For F, the voxels with a
face neighbour in another of 64 subdomains were 34 % and 68 % of its 47³ and 19³ grids, 24 % and 50 % at
69³ and 29³: high because the grids are small, and not comparable row for row with segments. Reading one
subdomain of 64 from a segment table touched 33 % and 99 % of its chunks in identifier order (lattice,
fibres), 19 % and 27 % in spatial order; at 10⁶, 29 % and 99 % against 11 % and 16 %. The lattice's
identifier order is already spatial because it was generated in order; the fibres' is not.

**4. Local queries, counted.** Segments within 10 µm of 10,000 random points (plus each segment's radius):

| | Lattice, 3.2 × 10⁵ | Fibres, 2.9 × 10⁵ | Lattice, 10⁶ | Fibres, 10⁶ |
| --- | --- | --- | --- | --- |
| Found per query | 27.9 | 236 | 29.0 | 253 |
| N3, own index, bins of 5 µm: tested | 125 | 915 | 130 | 996 |
| N3, bins of 10 µm / 20 µm: tested | 262 / 470 | 1,472 / 3,100 | 272 / 490 | 1,603 / 3,409 |
| N1, through an index of nodes: tested | 74 | 4,916 | 77 | 5,439 |

N1 must search nodes within the radius plus half the longest segment: 16 µm on the lattice, where it
tests fewer segments than N3, and 30.5 µm in the fibres, where it tests 5.4 times as many. An index of
segments is therefore what N3 needs where segments are long and uneven, and it lives in the simulator,
not in the file. F answers with one voxel, eight to interpolate, and no segment.

**5. What F loses.** At points sampled along the network by length, *d*ᵀ*Td* measures how well the
voxel's tensor *T* predicts the local fibre direction *d*: 1 if a voxel holds one direction, 1/3 if it is
isotropic. Lattice and fibre values are the same at both sizes to within 0.01, and before and after
remodelling:

| Voxel | Lattice: *d*ᵀ*Td*; principal direction defined | Fibres: *d*ᵀ*Td*; principal direction from the fibre |
| --- | --- | --- |
| 5 µm | 0.66; at 49–50 % of points, within 1.2° | 0.50–0.51; 35° |
| 10 µm | 0.34; at 0.2–3 % of points | 0.40; 43° |
| 20 µm | 0.34; at 0.2–4 % of points | 0.38; 45° |

A principal direction counts as defined where its eigenvalue exceeds the next by 0.1; an axis carrying no
information would lie 57° from the fibre on average. The global order parameter was the same from F as
from the network to four decimals in every case, as it must be, since the tensor is additive: F keeps
bulk alignment and loses the single fibre a cell would follow. Of connectivity it keeps nothing. After
remodelling the networks had 2,885 and 1,088 components (4,077 and 3,330 at 10⁶), the largest holding
98.8–99.5 % of the length; F, at every voxel size, showed one cluster (17 and seven on the lattice at
5 µm, which leaves half the voxels empty). Shortest paths in the largest component were 1.50–1.53 times
the straight distance on the lattice and 1.27–1.41 in the fibres; F has no paths. The decisive case is
degradation: segments cut at random, 5 % at a time, until the network's largest component no longer spans
the box. The lattice stopped spanning between 70 and 75 % cut, where the bond percolation threshold of a
simple cubic lattice, 0.2488 of bonds left (Lorenz and Ziff, 1998), says it should; F stopped at 90 %.
The fibre network stopped between 35 and 40 % cut, at both sizes; F still spanned at 95 %, with 11–15 %
of its voxels empty.

**6. Times, indicative.** Writing or reading any layout of a 10⁶-segment network took 0.04–0.3 s. Since
decision 18 the mock writes and reads N3 through `WriteNetwork` and `ReadNetwork`, which check the network
each way; on 13 December 2026 in the sandbox that added about 55 ms to writing and to reading a network of
3 × 10⁵ segments, about 0.15 µs a row (N3 with LZ4: 24–40 ms → 78–108 ms to write, 15–19 → 68–94 to read).

**What this decides and what not.** F and N3 answer different questions, as `STRUCTURES.md` supposed,
and the numbers say where: F keeps density and bulk alignment for little and constant space, and cannot
tell a matrix that holds together from one that has fallen apart. N3 keeps everything for 14–34 bytes a
segment and restores exactly, its identifiers stable through every kind of remodelling. N1 saves 3–5 bytes
a segment compressed and loses the identity of segments; on fibre networks it also needs the costlier
query. A partition into 64 subdomains cuts 4–7 % of segments at these sizes. Two things the mock cannot
show: what a simulator's own neighbour search costs, and whether a model needs the topology at all. One
thing it did not exercise: the rule that a resumed run starts its identifiers one past the largest in the
checkpoint would reissue the identifier of anything removed before the checkpoint that had been the
newest; it never happened here, and the record of the next identifiers costs one row. The layout
proposed from these results is in `STRUCTURES.md`.

## Identifier columns: a byte shuffle before LZ4

Measured on 13 December 2026 in the sandbox (x86-64, two cores; h5py 3.16 with its own HDF5 2.0.0 and
`hdf5plugin` 7.1.0 for the recompression; abm-io on Ubuntu 24.04's HDF5 1.10.10 for the repeated mock run),
on the files of the matrix mock above at its default size, with
`bench/matrix_mock/identifier_columns.py`. The question left open there: LZ4 alone stored an increasing
64-bit identifier in 4 bytes, and N3's identifier columns were 42–84 % of its file. Each column was
recompressed in chunks of 16,384 rows four ways: LZ4 alone; HDF5's built-in byte shuffle, then LZ4; a delta
down the column, then LZ4; both. The delta is not an HDF5 filter and stands for what a change to the format
would buy.

Bytes per row, round 0 → round 8 of remodelling (identifier order unless stated):

| Column | LZ4 | Shuffle + LZ4 | Delta + LZ4 | Delta + shuffle + LZ4 |
| --- | --- | --- | --- | --- |
| Lattice, node and segment identifiers | 4.00 | 0.07 → 0.11–0.16 | 0.03 → 0.12–0.22 | 0.03 → 0.07–0.11 |
| Lattice, segment endpoints (two per row) | 6.29 → 6.34 | 0.22 → 0.44 | 0.08 → 0.39 | 0.10 → 0.60 |
| Fibres, node and segment identifiers | 4.00 | 0.07 → 0.16–0.26 | 0.03 → 0.18–0.32 | 0.03 → 0.11–0.18 |
| Fibres, segment endpoints | 7.51 → 7.54 | 3.06 → 3.24 | 4.73 → 5.02 | 4.54 → 5.87 |
| Fibres, round 8, spatial order: identifiers / endpoints | 4.20–4.24 / 6.95 | 2.59–2.68 / 5.03 | 4.03–4.47 / 8.02 | 5.12–5.16 / 10.01 |

The shuffle alone did nearly all of it, and was never worse than LZ4 alone on an identifier column, in either
order. The delta beat it only where identifiers were still consecutive, by fractions of a byte; it was worse
on the fibres' endpoints and in spatial order, and it would need either a filter readers lack or a change to
what a column means. Writing and reading a column of 4 × 10⁶ identifiers in memory, the shuffle made both
faster, since LZ4 then had less to do: ascending, 0.86 → 1.69 GB/s writing and 0.59 → 1.17 reading (4.00 →
0.30 bytes per row); in random order, 0.69 → 2.12 and 0.95 → 1.24 (4.97 → 3.04).

On other columns the shuffle is not a gain: on the same files it cut node positions by 11–43 % and a small
integer column by 39–42 %, left another unchanged, and enlarged the segments' radius by 40–143 %, a
column of few distinct values whose 8-byte repeats LZ4 finds before the shuffle splits them.

**With the shuffle on identifier columns only**, the mock run repeated (every layout still restored bit for
bit, and both resumes still matched the uninterrupted run):

| Bytes per segment, LZ4, round 0 → round 8 | Lattice, 3.2 × 10⁵ | Fibres, 2.9 × 10⁵ |
| --- | --- | --- |
| N3, identifier order | 13.9 → 2.6; 15.4 → 4.1 | 34.1 → 22.7; 35.2 → 24.1 |
| N1 | 9.7 → 2.5; 11.1 → 4.0 | 30.8 → 22.9; 31.8 → 23.9 |
| N3 over N1 | +44 % → +2.0 %; +38 % → +2.8 % | +11 % → −1.2 %; +11 % → +0.5 % |
| N3 in spatial order over identifier order | +2.7 % → +99 %; +3.8 % → +71 % | +8.7 % → +43 %; +9.1 % → +40 % |

**What this decides.** Identifier columns are shuffled before LZ4 (`RATIONALE.md`, entry 17): the
segment identifier that N3 keeps and N1 cannot now costs 0–3 % of a segment instead of 11–44 %, and
reading such a file needs nothing new, since the shuffle is HDF5's own filter. It also widens the gap
between identifier and spatial order, which favours identifier order as `STRUCTURES.md` proposed. Not
measured: agents' tables of a real model, whose identifiers a simulator may keep in spatial order, where the
shuffle still took 4.2 bytes to 2.6 here; and offsets of variable-size fields, also increasing 64-bit
integers, which this decision does not touch.

## Small tables took whole chunks

Found on 13 December 2026 in the sandbox, while giving N3 its table of next identifiers: a table of two
rows made every N3 file 131 kB larger uncompressed and 262 kB larger with LZ4. HDF5 allocates a chunked
dataset by whole chunks, and abm-io gave every column a chunk of `chunk_rows` rows, whatever the table
held; a string column is not compressed, and its chunk is one 16-byte slot per row. Measured with abm-io
at `f6e48ff` and with the fix, a checkpoint holding only what every simulation has (the simulation and
provenance records, three random streams, four components):

| `chunk_rows` | 16,384, uncompressed | 16,384, LZ4 | 65,536 (the default), uncompressed | 65,536, LZ4 |
| --- | --- | --- | --- | --- |
| Before | 3.87 MB | 3.20 MB | 15.3 MB | 12.7 MB |
| After | 58 kB | 58 kB | 58 kB | 58 kB |

So every checkpoint written by 0.4.0 or earlier carries up to 13 MB of empty chunks for a few hundred bytes
of records, the same at every step. **The fix:** a column with a row per object takes a chunk no longer
than its table. The elements of variable-size fields and lists keep the full chunk, since their number is
not known when the table is created; a record holding a long vector is not affected either way. Reading is
unchanged, as is everything a file holds; the test `SmallTablesTakeNoWholeChunk` keeps the file under
128 kB.

## Other work read, 15–17 December 2026

Read, not measured; dated, so that later readers can check what has changed.

**A model that restarts by replay.** SkiBiDy (`stanbot8/skibidy`, Apache 2.0, at `6aca820`, 11 October 2026)
is a model of skin built on BioDynaMo, in which agents appear from continuum fields at an event and are
folded back into them afterwards. Its checkpoint (`src/core/checkpoint.h`) holds no simulation state: it
records the configuration, the treatment schedule up to the checkpoint, a hash of the executable and of every
library loaded, and a hash of the state at that step; resuming reruns the run from the start and checks the
hash, which, as its comment says, saves no time. The reason stated in its source is that BioDynaMo's current
backup does not store the contents of `ParallelResizeVector`, which would leave diffusion grids empty after a
restore; we have not yet checked this against BioDynaMo. Two things follow for abm-io. A model has worked
around BioDynaMo's backup rather than relied on it, which is the gap abm-io's restart is meant to close. And a
hash of the whole state at the checkpoint's step, compared after a restore and one step later, is a cheap test
of the restart guarantee that the BioDynaMo adapter's restore test could adopt. Agents that appear and vanish
in bursts each take a new identifier, which the next identifier of decision 18 already covers; what they hand
back lives in fields, which checkpoints already hold.

**A request for distributed BioDynaMo.** In BioDynaMo discussion #452 (20 February 2026) a user asked for MPI
and in-situ ParaView, for which they found no public code; the reply (26 February 2026) was that BioDynaMo
and TeraAgent [2] are different projects. One request, recorded as a sign of demand for 0.6.0 (exchange) and
0.7.0 (visualization); SkiBiDy, by the same author, contains no MPI code at the commit above.

**Deterministic dictionaries.** Yingchareonthawornchai and Zuzic [4] prove that no deterministic structure
keeps a changing set of keys in linear space with constant time per insertion and lookup, even amortized,
except at two extremes of key length; for keys of about log₂ N bits, direct addressing is constant time and
needs no randomness. At abm-io's sizes the bound is a few probes and changes no measurement. It does favour a
rule that abm-io already follows and should keep: a lookup by identifier goes through a dense index (a row,
or BioDynaMo's index with its reuse counter) rather than a hash of a sparse identifier, and where a hash map
is used, its order never reaches a file, since a randomized hash would break bit-for-bit restarts.

**OmniBuf**, not adopted. A binary format, code generator and toolkit under Apache 2.0 that replaces
Protobuf's wire format under the same schemas [5]. It serves messages that need schema evolution and
self-description, which abm-io's files get from HDF5 and its exchange deliberately does without; it does not
claim zero-copy reads; its specification is marked "v1 DRAFT-1" and its speed figures are the vendor's own.
Worth a second look only if a streaming or remote interface (for in-situ visualization, say) is ever designed.

## Other work read, 26 December 2026

**Gell**, a simulator of cells that runs wholly on a GPU [8]; read with its code at `8dbef19`. Its solver
(forces between neighbours, diffusion) is a simulator's business, not abm-io's. Two things concern abm-io.

*The byte shuffle on a real model's columns.* Gell publishes the final state of its tumour spheroid: 914,093
cells, seven columns of single-precision numbers and one of six phases. They were taken from its CSV files
and compressed in chunks of 16,384 rows, as before (*Identifier columns: a byte shuffle before LZ4*). Bytes
per cell, all eight columns:

| Order of the rows | LZ4 | Shuffle, then LZ4 |
| --- | --- | --- |
| As saved: nearly Morton order, since Gell sorts its cells by position | 26.7 | 21.2 |
| Sorted in Morton order | 26.4 | 21.3 |
| Random | 28.2 | 24.0 |

The shuffle took 21 % off, and every column shrank, the phases too. That is unlike the segments' radius
above, which it enlarged, so whether to shuffle a column cannot follow from its type alone. Sorting by
position saved 2.7 bytes a cell with the shuffle, and would cost as much or more wherever it scatters the
identifiers: a column of consecutive ones takes 0.06 bytes a row, one in random order 3.0. Decision 17,
identifier columns only, is unchanged. Before it is reopened for other columns: true double precision, more
than one model, and the speed of writing.

*What a state holds.* Gell sorts its array of cells again at every mechanical step and gives them no
identifier, so a cell's place in the array says nothing of which cell it is. Its files leave out the
previous step's force, which its integrator uses, each cell's clock, and the states of its random numbers,
which belong to places in the array and not to cells. A run cannot be resumed from them. A GPU simulator
that used abm-io would have to declare all three.

Its code has no licence file at that commit, though the paper is CC BY: ideas may be taken from the paper,
code not from the repository. Its reported speed-up, about 150 times, compares a GPU with a four-core CPU.

**Rattle**, a Rust-like language whose programs are proved down to the processor's instructions, published
on 17 December 2026 [9]; its documents read at `3237c14`, nothing built. Considered in place of Rust for the
decoders (entry 6 of [RATIONALE.md](RATIONALE.md)), and **not suitable today**: a program that foreign code
calls into must be built with its proofs off, and such builds guarantee nothing, not even memory safety,
while abm-io's decoders exist to be called from C++. It also targets x86-64 Linux alone, and describes
itself as a research preview, not maintained and not for production. To look at again if proofs come to
cover libraries called from C, on ARM and macOS too. (The assistant that read it is made by the company that
made Rattle.)

Worth keeping from it: its verified zlib is held to a short, slow decoder that states what the format means.
abm-io's formats could have one, against which the C++ and Rust decoders are compared. Entry 6 stands: the
benchmark on the dedicated machine decides.

## NEST: what a restart would take

Assessed on 14 December 2026 and checked against NEST's documentation on 26 December 2026; not measured.
NEST, a simulator of networks of spiking point neurons under GPL-2.0-or-later, states in its store-and-restore
example that it does not support storing the complete state of a simulation so that a run could continue as
if uninterrupted, and that such checkpointing would be very difficult [6]. The example stores what the user
chooses (membrane potentials and synaptic weights, with the connectivity), refuses to restore when more than
one process runs, and a continued run differs from the uninterrupted one, as NEST's users have reported.

What fits abm-io as it is: neurons as agents, described by `abm-gen` from NEST's model state structs with a
side file; connections as a network (decision 18) whose segments carry their own fields, such as weight and
delay. What is missing, and mostly inside NEST: spikes in transit, held in delay buffers; the state of each
thread's random generator; recording devices; and agreement among many parallel writers (#12). abm-io's
exchange does not apply, since NEST exchanges spikes, not neurons. Rough estimate: weeks for the state of
neurons and connections, months for a complete checkpoint. What abm-io would offer is the restart, not a new
format for networks, which SONATA and NWB already provide. GPL-2.0-or-later code can be combined with
Apache 2.0 code under GPLv3 (not legal advice). To be raised with NEST's developers only after abm-io 1.0.

## Mutation testing with Mull: what it finds, and what it cannot

Evaluated on 26 December 2026 with Mull 0.40.0 (Apache 2.0, [7]) and Ubuntu 24.04's Clang 18.1.3, on `d404e86`, in
a sandbox with two cores. Mull makes small changes to the compiled code (`<` to `<=`, `==` to `!=`, a call
removed), runs the tests against each, and reports the changes no test noticed. Line coverage says that a
line ran; this says whether a test would have failed had the line been wrong.

**Result.** 1,269 changes to lines the unit and HDF5 tests reach (operators `cxx_default`, `cxx_logical` and
`cxx_remove_void_call`, on `src/` and `include/`). The tests noticed 1,097 (86 %); 7 more only under the
address and undefined-behaviour sanitizers, which CI runs. Of the 165 left, those of the exchange, the codecs,
the schema and the manifest were read one by one. Most cannot matter: a buffer grown one step early, a limit
of 2 GB no test should reach, a check another check repeats. No defect in the library was found. Four gaps in
the tests were, now closed, which accounts for 18 more changes noticed:

- a behaviour in a corrupt message placed one past its agent's last. The code refuses it; no test would have
  noticed had it not, and it would have written outside the agent's list;
- `Unpack` promises an empty view after an error, and nothing checked it;
- the schema's JSON text, which is part of the file format, was checked only for escaping: its kinds, terms
  and separators could have changed unnoticed. The whole text of a schema is now compared;
- numbers written `00` and `09` in a manifest, and names holding `z` or `Z`, were not tried.

**What must be known to run it.** Each of these gave wrong results here before it was understood:

- *Two workers, one file name.* The HDF5 tests write to fixed names in the temporary directory, so two
  processes locked each other out and 927 of 931 changes looked noticed. Each process needs its own
  `TEST_TMPDIR`.
- *A wrapper must not be a shell script.* Mull selects a change by an environment variable whose name holds
  `:` and `/`; `dash` drops such names, and 918 of 931 changes looked unnoticed.
- *A removed size check can ask for all the memory there is*, and did. The runner needs a memory limit.
- *`cxx_remove_void_call` can remove a destructor and report the call on the same line.* Four "removed"
  `push_back` in `src/records.cc` were reported unnoticed; removing one by hand fails the tests at once.
  Its reports are to be checked by hand. None of this kind was seen among the comparison operators'.

**Cost.** 2 min 20 s to build and about 20 min to run, on two cores.

**Recommended: by hand, not a gate.** Run it before a release and when a decoder changes, and read what is
left. As a check on every pull request it would block merges on changes that cannot matter, and a threshold
on the score would invite tests written for the score. Mull can limit itself to the lines of a diff
(`gitDiffRef`), which is the form to try first should it ever join CI. The pinned Clang matters: each Mull package
is built for one LLVM version.

**What Mull does not do is inject faults at run time**, though it describes itself as a fault injection tool:
it alters abm-io's code, not the system's answers. That is the larger gap. No test reaches the error paths of
`src/durable.cc`: a full disk, a `write` or an `fsync` that fails. A checkpoint that fails there must leave
the previous one in force, which is entry 10's promise, tested so far only against killed writers. (Tested the
same day: next section. It did not hold.)

## A disk that fills up: the promise that did not hold

Found on 26 December 2026, while writing tests for the gap above. **A checkpoint cut short by a full disk could
be accepted, and `latest` moved to a file that cannot be read.** Present since checkpoints exist: 0.3.0, 0.4.0
and 0.5.0.

**How.** HDF5 keeps chunks and metadata in memory and writes them when a dataset or the file closes, so a
write can fail for the first time at that moment. `CheckpointWriter::Close` closed them without looking at
what HDF5 answered, then flushed the cut file, gave it its final name and reported success; the manifest,
which records the size the file has, agreed with it. The manifest and the pointer are small, and fit where
the part did not.

**How often.** With the size of files limited at 60 points between nothing and the whole: a part of
1,000 agents (37 kB, all held in memory until the close) was accepted cut at 59 of them, one of 300,000
(7.2 MB) at 7 of them. At the other points it was refused, as it should be. The same with HDF5 1.10.10 and
2.3.0. The older checkpoints stayed on disk and whole: a store hit by this is repaired by pointing `latest`
at the one before.

**The fix.** `Close` has HDF5 write out all it holds while the columns are still open, and checks that answer
and the file's own close; only then does the part take its name. The files keep their format and size, but
not their exact bytes, since HDF5 now places some blocks in another order; two writes of the same state still
give the same bytes.

**What tests it** (`tests/disk_failure_test.cc`): parts cut at 41 sizes, the last one byte short; each single write
of HDF5 failing in turn (Linux); each of the six `fsync` failing in turn; the next checkpoint in the same process
after a failure. The first two fail on the code before the fix.

- When the last `fsync` fails, the new checkpoint is whole and visible and `CommitCheckpoint` still reports
  an error: it cannot promise that the pointer outlives a power cut. Calling it again is safe.
- A refused checkpoint leaves its `.tmp` file, which takes room on a disk that has none. Saving under the same name
  replaces it; otherwise the caller may delete the directory. *Since 30 December 2026 the writer deletes it* (`docs/SAVE-FAILURES.md`).
  Checked first, since a file that a process still holds open keeps its room after it is deleted: in 123 saves cut at 41
  sizes each, of 200, 20,000 and 300,000 objects, with HDF5 1.10.10, HDF5 had closed the file every time, and the same name could be saved again in
  the same process. The test that guards this also passes with 2.3.1. When not even the first byte fits, HDF5 answers
  that it cannot create the file and leaves an empty one, which the writer deletes too.
- **HDF5 1.10.10 crashes when the process ends** if a file could not be closed (a segmentation fault in its own
  clean-up, after everything else has run); 2.3.0 does not. Checkpoints written after the failure, in the same
  process, are good with both. abm-io cannot prevent it from outside HDF5.

## Checkpoints written behind the simulation: the first run

Experiment 3 of [LATENCY.md](LATENCY.md), run on 26 December 2026 with `bench/write_behind.cc`, on a shared
virtual machine with two CPUs (Xeon, 2.1 GHz; Ubuntu 24.04, HDF5 1.10.10, GCC 13): indicative, not a
measurement on a dedicated machine. A million cells with a list of neighbours each, 124 MB of checkpointed state, a
68 MB file with LZ4, a checkpoint every ten steps for sixty steps, through abm-io's store with its `fsync`.
*Synchronous*: the simulation writes. *Behind*: it copies its state at the step boundary and goes on, while
another thread writes and publishes the copy; one copy exists at a time, and a run ends only once its last
checkpoint is published.

**Exactness holds.** In every run the last checkpoint requested was published and was restored bit for bit;
in runs of 25 steps, restored at step 20 and continued, the end was the uninterrupted run's. Twenty runs killed as soon as they
had asked for a checkpoint left the previous one in force, each restored exactly.

**What the simulation waits for** falls from 0.28–0.30 s per checkpoint to 0.025–0.03 s, the copy (0.08–0.09 s the first
time, when its memory is allocated), plus about 0.2 s once, at the end, for the last one. A checkpoint is
published about 0.03 s later than when written synchronously.

**What the run as a whole gains, and the steps taken meanwhile**, against the rule fixed beforehand (at most
half the added time; steps at most 10 % longer). Medians; each row its own series, runs of the three modes
interleaved:

| Step; CPUs | Runs | Added, synchronous | Added, behind | Behind over synchronous | Step while writing over quiet step |
| --- | --- | --- | --- | --- | --- |
| 0.03 s; one to spare | 3 | 1.72 s | 0.52 s | 30 % | 1.00–1.03 |
| 0.20 s; one to spare | 3 | 1.38 s | 0.70 s | 51 % | 1.00–1.01 |
| the same, again | 8 | 1.67 s | 0.58 s | 35 % | 0.98–1.56 |
| the same, again | 8 | 1.72 s | 0.99 s | 58 % | 1.40–1.59 |
| the same, again | 8 | 1.71 s | 0.69 s | 40 % | 1.38–1.59 |
| the same, threads pinned | 8 | 1.56 s | 0.88 s | 57 % | 1.43–1.56 |
| 0.02 s; none to spare | 3 | 1.77 s | 1.43 s | 81 % | 1.7–1.9 |
| 0.10 s; none to spare | 3 | 1.75 s | 1.12 s | 64 % | 1.4–1.5 |

The 0.20 s case was repeated because its first result fell on the threshold while runs without checkpoints
differed by 0.25 s among themselves; all its series are given. The slowing of the steps comes and goes from
one series to the next. Pinning does not remove it, and the hypervisor reported almost no time taken away.
Two processes that only compute did not slow each other (about 0.20 s a step, alone or together); a computing
process beside a *separate* process writing checkpoints did, at times (steps up to 0.27–0.31 s). So it comes
from what the two CPUs of this machine share while one of them writes, not from the thread living inside the simulation;
which resource it is was not determined.

**What it costs in memory:** one whole copy of the state, 336 MiB at the peak against 186, where the
synchronous writer stays bounded by the chunk.

**The copy a library could make is dearer.** The benchmark copies its own objects, 0.03 s on one thread. abm-io cannot
copy a simulator's agents, which live behind pointers in types of its own; what it can copy, for any
described type, is their columns, with the collector the writer already has. That took 0.10–0.12 s for the
same cells on one thread (0.13–0.16 s the first time): the simulation's wait would fall to about 40 % of the synchronous
one rather than to 10 %, unless the collector is made faster or shared among threads.

**HDF5 is entered by one thread at a time.** Ubuntu's 1.10.10 and conda-forge's 2.3.0 both report
themselves thread-safe, which HDF5 achieves with one lock around the whole library: a simulation that writes
a visualization file while a checkpoint is being written behind it is safe, and waits. A build without that lock
would need abm-io to refuse the combination; `H5is_library_threadsafe` tells them apart.

**What this decides and what not.** The first clause of the rule holds. The second held in three of the six
series with a CPU to spare, and the third in two of the six. So **write-behind is not offered on this
evidence, and not rejected either**: the clause that fails depends on the machine, and this one is not steady
enough to settle it. The question goes, unchanged, to the dedicated machine, together with experiment 1, whose
compressing thread on a spare core asks the same thing. With no CPU to spare it gains little, on any reading.

## References

1. Ntiniakou T, Osborne J, Zhao J, et al. *Open Benchmarking for Cell-Based Multiscale Models: Lessons from a
   Community Initiative.* bioRxiv 2025.07.16.664358 (2025). https://doi.org/10.1101/2025.07.16.664358
2. Breitwieser L, Hesam A, Yağlıkçı AG, Sadrosadati M, Rademakers F, Mutlu O. *TeraAgent: A Distributed
   Agent-Based Simulation Engine for Simulating Half a Trillion Agents.* arXiv:2509.24063 (2026); accepted
   for publication in IEEE Access. https://arxiv.org/abs/2509.24063
3. Lorenz CD, Ziff RM. *Precise determination of the bond percolation thresholds and finite-size scaling
   corrections for the sc, fcc, and bcc lattices.* Phys. Rev. E 57, 230 (1998).
   https://doi.org/10.1103/PhysRevE.57.230
4. Yingchareonthawornchai S, Zuzic G. *Constant-Time Dynamic Dictionaries Need Randomness.* arXiv:2612.15100
   (2026). https://arxiv.org/abs/2612.15100
5. OmniBuf. *OmniBuf* (wire specification v1 DRAFT-1). https://omnibuf.com, read 17 December 2026.
6. NEST Initiative. *Store and restore a network simulation* (PyNEST example `store_restore_network.py`).
   https://nest-simulator.readthedocs.io/en/main/auto_examples/store_restore_network.html, read
   26 December 2026.
7. Denisov A, Pankevich S. *Mull It Over: Mutation Testing Based on LLVM.* IEEE ICSTW 2018, 25–31.
   https://doi.org/10.1109/ICSTW.2018.00024; https://github.com/mull-project/mull
8. Du J, Zhou Y, Jin L, Sheng K. *Gell: A GPU-powered 3D hybrid simulator for large-scale multicellular
   system.* PLoS ONE 18(7): e0288721 (2023). https://doi.org/10.1371/journal.pone.0288721;
   https://github.com/PhantomOtter/Gell
9. Anthropic. *Rattle* (research preview). https://github.com/anthropics/rattle, read 26 December 2026.
