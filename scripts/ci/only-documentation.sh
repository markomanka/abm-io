#!/usr/bin/env bash
# Prints true for a pull request that changes nothing but documentation, and
# false otherwise or when in doubt: macOS runners are few, and text needs none
# (docs/QUALITY-GATES.md, "Platforms"). Used by ci.yml and conda.yml.
#
# It compares the merge commit that GitHub checks out for a pull request (with
# fetch-depth: 2) with its first parent. Everything else gets false, a push to
# main above all: a push cancels the run of the one before it, so a merge of
# text would leave the code merged just before without a macOS run on main.
set -euo pipefail
if [ "${1:-}" != pull_request ]; then
  echo false; exit 0
fi
if ! git rev-parse -q --verify 'HEAD^2' > /dev/null; then
  echo false; exit 0
fi
changed=$(git diff --name-only 'HEAD^1' HEAD)
if [ -n "$changed" ] && ! grep -qvE '(\.md|^CITATION\.cff)$' <<< "$changed"; then
  echo true
else
  echo false
fi
