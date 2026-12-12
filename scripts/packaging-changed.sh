#!/usr/bin/env bash
#
# packaging-changed.sh — print "run=true" if anything that goes into the Linux
# packages changed since BASE, else "run=false". The Packages workflow appends
# this to $GITHUB_OUTPUT and skips its build and test steps on "false", so its
# jobs always report and can be required checks.
#
#   scripts/packaging-changed.sh <base-commit>
#
# An empty or all-zero base (a manual run, a new branch) means "run".
set -euo pipefail

BASE="${1:-}"
if [ -z "$BASE" ] || [ -z "${BASE//0/}" ] || ! git cat-file -e "$BASE^{commit}" 2>/dev/null; then
  echo "run=true"
  exit 0
fi

PATTERN='^(CMakeLists\.txt|cmake/|Makefile|docker/|scripts/|resources/dev\.gesslar\.mdv\.|dev\.gesslar\.mdv\.yml$|\.github/workflows/(Packages|Release)\.yml$)'
CHANGED="$(git diff --no-renames --name-only "$BASE" HEAD)"
if printf '%s\n' "$CHANGED" | grep -qE "$PATTERN"; then
  printf '%s\n' "$CHANGED" | grep -E "$PATTERN" | sed 's/^/packaging change: /' >&2
  echo "run=true"
else
  echo "nothing packaging-related changed; skipping" >&2
  echo "run=false"
fi
