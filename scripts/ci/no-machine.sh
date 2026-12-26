#!/usr/bin/env bash
# What to make of a workflow run that did not succeed: a real failure, or jobs
# that GitHub never found a machine for (docs/QUALITY-GATES.md, "When no Mac is
# free"). Called by no-machine.yml when a run has completed.
#
#   no-machine.sh RUN_ID ATTEMPT EVENT
#
# Runs without a machine are started again, up to MAX_ATTEMPTS in all, and
# only if nothing in the run really failed. For the daily run the exit status is
# the verdict: 1 for a real failure, or when macOS 26 has had no result
# for MAX_DAYS days; 0 otherwise, which is not a pass. For other runs it is
# always 0, since their own checks already say what happened.
set -euo pipefail
run=$1 attempt=$2 event=$3
: "${REPO:?}" "${MAX_ATTEMPTS:=3}" "${MAX_DAYS:=3}"
say() { echo "$1"; echo "$1" >> "${GITHUB_STEP_SUMMARY:-/dev/null}"; }

# "CI passed" only repeats what the other jobs say.
jobs=$(gh api --paginate "repos/$REPO/actions/runs/$run/attempts/$attempt/jobs?per_page=100" \
  --jq '.jobs[] | select(.name != "CI passed")
        | select(.conclusion | IN("success", "skipped", "neutral") | not)
        | "\(.id)\t\(.conclusion)\t\(.steps | length)\t\(.name)"')
without=0 other=0
while IFS=$'\t' read -r id conclusion steps name; do
  [ -n "$id" ] || continue
  # Cancelled before its first step, and GitHub says why. A job cancelled by
  # hand or by a newer push has no such message.
  why=
  if [ "$conclusion" = cancelled ] && [ "$steps" = 0 ]; then
    why=$(gh api "repos/$REPO/check-runs/$id/annotations" --jq '.[].message')
  fi
  if [[ "$why" == *"not acquired by Runner of type hosted"* ]]; then
    without=$((without + 1)); say "NOT RUN, no machine was free: $name"
  else
    other=$((other + 1)); say "$conclusion: $name"
  fi
done <<< "$jobs"

if [ "$other" -gt 0 ]; then
  say "Not started again: something other than a missing machine happened."
  if [ "$event" = schedule ]; then
    echo "::error::the daily run failed, and not for want of a machine"; exit 1
  fi
  exit 0
fi
if [ "$without" = 0 ]; then
  say "Nothing to do."; exit 0
fi
if [ "$attempt" -lt "$MAX_ATTEMPTS" ]; then
  gh api -X POST "repos/$REPO/actions/runs/$run/rerun-failed-jobs" > /dev/null
  say "Started again: attempt $((attempt + 1)) of $MAX_ATTEMPTS."
  exit 0
fi
say "Given up after $attempt attempts. This is a missing check, not a pass."
if [ "$event" = schedule ]; then
  last=$(gh api "repos/$REPO/actions/workflows/conda.yml/runs?event=schedule&status=success&per_page=1" \
    --jq '.workflow_runs[0].created_at // "1970-01-01T00:00:00Z"')
  days=$((($(date +%s) - $(date -d "$last" +%s)) / 86400))
  say "Last daily run that passed: $last."
  if [ "$days" -ge "$MAX_DAYS" ]; then
    echo "::error::no daily result on macOS 26 for $days days"; exit 1
  fi
fi
