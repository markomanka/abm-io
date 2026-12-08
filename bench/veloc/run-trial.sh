#!/bin/bash
# Experiment 5 of docs/LATENCY.md; see README.md. Usage:
#   run-trial.sh TRIAL VELOC_PREFIX WORKDIR SCRATCH AGENTS STEPS EVERY WORK STOP
# SCRATCH stands for node-local storage (/dev/shm on a runner), WORKDIR for
# the persistent file system. For each way of checkpointing: a run straight
# through, and a run stopped at STOP (a checkpoint step), its node-local
# copies deleted, and resumed; with VeloC's asynchronous modes the stopped run
# leaves its last flush unfinished and the backend is killed at once. Every
# final state must equal that of a run without checkpoints.
set -uo pipefail
TRIAL=$1 PREFIX=$2 W=$3 SCRATCH=$4 N=$5 STEPS=$6 EVERY=$7 WORK=$8 STOP=$9
MPIRUN=(mpirun -np 2 ${MPI_EXTRA:-})
export VELOC_BIN=$PREFIX/bin PATH=$PREFIX/bin:$PATH
export LD_LIBRARY_PATH=$PREFIX/lib:${LD_LIBRARY_PATH:-}
mkdir -p "$W"
fail=0
states=()

run() {  # label, then the trial's arguments
  local label=$1; shift
  echo "## $label"
  "${MPIRUN[@]}" "$TRIAL" "$@" | grep -v '^\[BENCHMARK\|^\[INFO' | tee "$W/last.txt"
  local rc=${PIPESTATUS[0]}
  if [ "$rc" -ne 0 ]; then echo "FAILED: $label (exit $rc)"; fail=1; fi
}
state() { grep -o 'state=[0-9a-f]*' "$W/last.txt" || echo "state=none"; }
fresh() {
  pkill -x veloc-backend; sleep 1
  rm -rf "$W/run" "$SCRATCH" /dev/shm/veloc-*
  mkdir -p "$W/run/out" "$SCRATCH"
  cd "$W/run" || exit 1
}
config() {  # mode
  echo "scratch = $SCRATCH"
  echo "persistent = $W/run/persistent"
  echo "ec_interval = -1"
  echo "log_prefix = $W/run"
  if [ "$1" = threaded ]; then echo "mode = async"; echo "threaded = true"; else echo "mode = $1"; fi
}
listing() { echo "-- $1"; ls -l --time-style=+%T "$1" | tail -n +2; }

echo "## machine"
uname -r; nproc; free -m | head -2; df -h "$W" /dev/shm | cat

fresh
run "no checkpoints" direct "$W/run/store" "$N" "$STEPS" 0 "$WORK"
reference=$(state)

fresh
run "direct: abm-io's own store, straight" direct "$W/run/store" "$N" "$STEPS" "$EVERY" "$WORK"
states+=("direct straight $(state)")
fresh
run "direct: stopped at $STOP" direct "$W/run/store" "$N" "$STEPS" "$EVERY" "$WORK" "$STOP"
run "direct: resumed" direct "$W/run/store" "$N" "$STEPS" "$EVERY" "$WORK"
states+=("direct resumed $(state)")

for mode in sync async threaded; do
  fresh
  config "$mode" > veloc.cfg
  run "veloc $mode, straight" veloc veloc.cfg "$N" "$STEPS" "$EVERY" "$WORK"
  states+=("veloc-$mode straight $(state)")
  # VeloC's copy must be the file abm-io wrote, byte for byte.
  for f in "$SCRATCH"/trial-*.dat; do
    v=$(basename "$f" | sed -E 's/^trial-([0-9]+)-([0-9]+)\.dat$/\2_\1/')
    if cmp "$f" "out/trial_$v.h5"; then echo "same bytes: $(basename "$f") out/trial_$v.h5"
    else echo "FAILED: copy differs"; fail=1; fi
  done
  if [ "$mode" = sync ]; then
    h5dump -A -g / "out/trial_${STEPS}_0.h5" | head -n 12
  fi

  fresh
  config "$mode" > veloc.cfg
  if [ "$mode" = sync ]; then
    run "veloc $mode, stopped at $STOP" veloc veloc.cfg "$N" "$STEPS" "$EVERY" "$WORK" "$STOP"
  else
    export ABANDON=1
    run "veloc $mode, stopped at $STOP, last flush abandoned" \
      veloc veloc.cfg "$N" "$STEPS" "$EVERY" "$WORK" "$STOP"
    unset ABANDON
    pkill -9 -x veloc-backend
    echo "backend killed at $(date +%T.%N)"
    listing out; listing persistent
  fi
  rm -rf "$SCRATCH"; mkdir -p "$SCRATCH"  # the node is lost; only flushed copies remain
  before=$fail
  run "veloc $mode, resumed from persistent" veloc veloc.cfg "$N" "$STEPS" "$EVERY" "$WORK"
  if ! grep -q '^end ' "$W/last.txt"; then
    fail=$before  # a finding, not a failure of the trial
    # Seen on 8 December 2026: a killed backend leaves its socket and ready
    # file in /dev/shm, and the next run cannot start one. Recorded, then
    # cleared, so that the restore itself is still tested.
    echo "-- left by the killed backend:"; ls /dev/shm | grep veloc
    rm -f /dev/shm/veloc-socket-* /dev/shm/veloc-backend-ready-*
    run "veloc $mode, resumed from persistent, after clearing them" \
      veloc veloc.cfg "$N" "$STEPS" "$EVERY" "$WORK"
  fi
  states+=("veloc-$mode resumed $(state)")
  echo "-- VeloC's logs"; tail -n 8 "$W"/run/veloc-*.log
done
pkill -x veloc-backend

echo "## states (reference $reference)"
for s in "${states[@]}"; do
  echo "$s"
  case "$s" in *"$reference") ;; *) echo "FAILED: differs from the reference"; fail=1 ;; esac
done
echo "finished, failures: $fail"
exit $fail
