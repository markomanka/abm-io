# Latency: what a step waits for, and what threading may change

A design note, not a plan. It records what the latency literature says that applies to a simulation step,
what does not, and the experiments that will decide each question. Nothing is decided here without a
measurement; each experiment states what it decides and, where one can be fixed in advance, the threshold.

Related: [STORAGE-BACKENDS.md](STORAGE-BACKENDS.md) (stragglers and multilevel checkpointing),
[RATIONALE.md](RATIONALE.md) entries 9 and 10 (whether to compress; visibility of a checkpoint),
`bench/straggler_bench.cc` (experiment 1).

## The point: a step is as slow as its slowest worker

Between the operations of a step, threads wait for each other; between steps, ranks do. A step therefore
lasts as long as its slowest participant, and the rare slow case of one participant becomes the common case
of the whole: at a thousand participants, an event that strikes one worker in a thousand strikes almost
every step. The same arithmetic governs services that fan a request out to many servers [1, 2]. What matters
is the maximum per step, not the mean per worker, and that is what our measurements must report.

## What the sources say that applies

- **Interference, not the work, makes the tail** [2]. On a server whose own processing was nearly constant,
  the 99.9th percentile exceeded the ideal set by a queueing model by two to three orders of magnitude; the
  causes were background processes, scheduling order, interrupts, memory placement across NUMA nodes and
  CPU power saving. Each was removed in turn until the measurement met the model. The method transfers: an
  ideal to compare against, and the environment recorded with every number.
- **Static partitioning gives up pooling** [2]. Workers that each own a fixed share of the work behave, for
  the tail, like independent single workers: adding workers raises throughput without improving the tail. A
  simulation that gives each core a fixed region of space is in that situation when cells cluster.
- **Thread-per-core with shared-nothing data lowered tail latency** [3], by up to 71% for updates against a
  conventional multi-threaded store, but was worse when the work did not reach every core, and paid for
  moving requests between cores (wake-ups, and copies for large messages).
- **Writes can be hidden, at a stated cost** [4]. Write-behind acknowledges a write before it reaches the
  backing store; the cost is what a crash can lose. Here entry 10 already bounds that cost: an unfinished
  checkpoint is never visible, so the previous one stands.
- **A dedicated I/O core frees compute cores only in a narrow regime** [5]. In the measurements published on
  22 July 2026, offloading I/O gained when requests carried 1–4 µs of computation, not at 8 µs and above;
  one I/O core per four compute cores spent 40–50% of its cycles copying memory and became the bottleneck;
  disk I/O showed no difference. A simulation makes few large transfers per step after long computation, so
  what a separate thread could gain here is overlap, not fewer system calls.

## What does not transfer

Request hedging (a step's exchange is deterministic and happens once), quorums and arbiters (a checkpoint
needs every rank; see STORAGE-BACKENDS.md), and every remedy that needs administrator rights: realtime
priority, interrupt routing, disabling power-saving states. Neither users' laptops nor cluster accounts
grant them. What a user can do without them, pinning threads and placing memory, is measured below.

## The rule for the biology

Threading may change who computes what and when, never what an agent sees. Three conditions make results
independent of the thread count: a fixed update semantics (agents see their neighbours' previous state, or
an in-place order that is defined), random numbers drawn per agent and step rather than per thread, and
sums taken in a fixed order. The test is experiment 2.

## The experiments

1. **Straggling within a node.** `bench/straggler_bench.cc`: W workers pack their own agents each step and
   wait for each other; it reports each worker's times, the per-step maximum, and the loss, the mean step over
   the median worker time, minus one. An optional thread compresses continuously, standing in for a checkpoint
   written behind the simulation, unpinned or on a chosen CPU. The output records kernel, CPU and NUMA counts,
   SMT, frequency governor and load. Run on a dedicated machine, with W equal to the cores and to the cores
   less one, pinned and not, with no compressing thread, one on a spare core and one sharing a worker's core.
   It decides, with thresholds fixed on 7 December 2026 before any run (by judgement: no cost reference was
   found to derive them from): if the pinned loss without the compressing thread is below 5%, reworking the
   threading of BioDynaMo is not where the time goes; if the compressing thread on a spare core adds less than
   2% to the loss, a checkpoint thread needs a spare core and nothing more; if it adds more, its placement and
   priority become experiment 3's first question. Status: harness written; a run on a two-CPU virtual machine
   shows it separating the cases, which is not a finding.
2. **Thread-count invariance** (in BioDynaMo's fork). The same model and seed on 1, 4 and N threads,
   checkpointed at step k, compared bit for bit. It decides whether BioDynaMo is deterministic across
   thread counts today, which any change to its threading presupposes.
3. **Write-behind checkpoints.** Writing synchronously against copying at the step boundary and writing
   from another thread: the distribution of compute steps, the time to a published checkpoint, how busy the
   writing thread is, and restored states compared for identity. A run stopped right after a checkpoint is
   requested must still publish it, so the simulation waits for the writer at exit. It decides whether
   abm-io offers write-behind, and what its memory costs against the chunk-bounded writer. The rule, fixed on
   26 December 2026 before any run (by judgement, as in experiment 1): with a core to spare, it is offered if
   every restore is identical and the last checkpoint requested is published, what checkpoints add to the run
   is at most half of what they add when written synchronously, and the median step taken while one is being
   written is at most 10% longer than the median quiet step. Its memory is reported, without a threshold.
   Status: run on 26 December 2026 on a shared two-CPU virtual machine (`bench/write_behind.cc`; results in
   FINDINGS.md, *Checkpoints written behind the simulation*). Every restore was exact and every last checkpoint
   published; the simulation's wait fell from 0.29 s to 0.03 s per checkpoint, for one more copy of the state;
   but the steps taken meanwhile were as fast as quiet ones in some series and half as long again in others,
   on the same machine. Not decided: to be run again on the dedicated machine, with experiment 1. Still to
   weigh then: a copy of columns, which a library can make for any type, costs four times the objects' copy.
   An alternative not tried: a forked process, whose copy the operating system makes page by page as the
   simulation writes; forking a process that has threads or MPI is what speaks against it.
4. **Exchange tails.** The exchange benchmark (0.6.0) reports, per rank and per step, the 99th percentile and the
   maximum of packing, transfer and unpacking, not only time per agent.
5. **Borrow or build.** VeloC writes checkpoints to node-local storage and flushes them to external storage
   in the background, one file per process, and is packaged in Spack and E4S [6, 7]; SCR caches checkpoints
   on compute nodes and uses components from VeloC [8]. Before experiment 3 builds anything, one of them is
   tried with an abm-io checkpoint file as its payload. It decides whether write-behind is ours to write.
   Status: run on 8 December 2026 with VeloC 1.8 (`bench/veloc/`; results in FINDINGS.md, *VeloC as the
   carrier of a checkpoint file*). VeloC carried abm-io's files unchanged and every restore was exact, but
   what it moves to the background is the copy to persistent storage, about a fifth of the wait; producing
   the file, the larger part, stays on the simulation's path, and the copy is never flushed to disk.
   Decided: write-behind is ours to write, in experiment 3; VeloC remains usable alongside abm-io by
   whoever already runs it.

## References

1. J. Dean and L. A. Barroso, "The tail at scale", Communications of the ACM 56(2):74–80, 2013.
2. J. Li, N. K. Sharma, D. R. K. Ports and S. D. Gribble, "Tales of the tail: hardware, OS, and
   application-level sources of tail latency", ACM SoCC 2014, doi:10.1145/2670979.2670988.
3. P. Enberg, A. Rao and S. Tarkoma, "The impact of thread-per-core architecture on application tail
   latency", ACM/IEEE ANCS 2019, doi:10.1109/ANCS.2019.8901874.
4. P. Enberg, *Latency: Reduce delay in software systems*, Manning, 2026, chapters on caching, concurrency
   and asynchronous processing.
5. M. Bilski, J. Czyszczoń, W. Formański and M. Szopa, "Offloading I/O to dedicated cores: an asymmetric
   io_uring backend for Seastar and ScyllaDB", ScyllaDB blog, 22 July 2026,
   https://www.scylladb.com/2026/07/22/asymmetric-io_uring-backend-seastar/
6. B. Nicolae, A. Moody, G. Kosinovsky, K. Mohror and F. Cappello, "VELOC: VEry Low Overhead Checkpointing
   in the Age of Exascale", SuperCheck'21, arXiv:2103.02131.
7. VeloC documentation, https://veloc.readthedocs.io/, and repository, https://github.com/ECP-VeloC/VELOC
8. Scalable Checkpoint/Restart (SCR), https://github.com/LLNL/scr
