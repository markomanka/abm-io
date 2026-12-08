# VeloC carrying an abm-io checkpoint file

Experiment 5 of [docs/LATENCY.md](../../docs/LATENCY.md); the results are in
[docs/FINDINGS.md](../../docs/FINDINGS.md), *VeloC as the carrier of a checkpoint file*. Kept so that the
numbers can be reproduced rather than remembered. Nothing here is built unless `ABMIO_VELOC_TRIAL` is set,
and no workflow runs it.

- `build-veloc.sh PREFIX [SRC]` builds VeloC 1.8 and its six components at fixed tags, with `POSIX_IO=rw`
  (the default method failed; see the findings).
- `veloc_trial.cc` steps a model on each rank and writes one abm-io checkpoint file per rank, through
  abm-io's store or through VeloC's file-based interface; its head gives the arguments.
- `run-trial.sh` runs every way of checkpointing straight through and stopped, then resumed from the
  persistent copies, and checks each final state against a run without checkpoints.

The run of 8 December 2026 was a GitHub Actions job on `ubuntu-24.04`:

```
sudo apt-get install -y --no-install-recommends cmake ninja-build pkg-config liblz4-dev libhdf5-dev \
  hdf5-tools libopenmpi-dev openmpi-bin libssl-dev
bash bench/veloc/build-veloc.sh "$HOME/veloc" "$RUNNER_TEMP/veloc-src"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DABMIO_BUILD_TESTS=OFF \
  -DABMIO_BUILD_BENCHMARKS=OFF -DABMIO_VELOC_TRIAL=ON -DCMAKE_PREFIX_PATH="$HOME/veloc"
cmake --build build
bash bench/veloc/run-trial.sh "$PWD/build/bench/veloc/veloc_trial" "$HOME/veloc" \
  "$RUNNER_TEMP/trial" /dev/shm/abmio-veloc 3000000 40 10 4 30
```
