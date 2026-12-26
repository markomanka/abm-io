#!/usr/bin/env bash
# Prints true if the commit checked out changes nothing but documentation, and
# false otherwise or when in doubt: macOS runners are few, and text needs none
# (docs/QUALITY-GATES.md, "Platforms"). Used by ci.yml and conda.yml.
#
# It compares a merge commit with its first parent. That is what GitHub checks
# out for a pull request (with fetch-depth: 2), and what a merge leaves on main.
# Anything else, a run started by hand or a daily one among them, gets false.
set -euo pipefail
case "${1:-}" in
  pull_request | push) ;;
  *) echo false; exit 0 ;;
esac
if ! git rev-parse -q --verify 'HEAD^2' > /dev/null; then
  echo false; exit 0
fi
changed=$(git diff --name-only 'HEAD^1' HEAD)
if [ -n "$changed" ] && ! grep -qvE '(\.md|^CITATION\.cff)$' <<< "$changed"; then
  echo true
else
  echo false
fi
