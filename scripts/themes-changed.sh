#!/usr/bin/env bash
#
# themes-changed.sh — print "run=true" if anything the theme contrast check
# depends on changed since BASE, else "run=false": the bundled themes, the
# stylesheet template that decides which colors sit on which backgrounds, the
# check itself, and the workflow that runs it. The Quality workflow appends
# this to $GITHUB_OUTPUT and skips the check on "false", so the job always
# reports and can be a required check (see packaging-changed.sh).
#
#   scripts/themes-changed.sh <base-commit>
#
# An empty or all-zero base (a new branch) means "run".
set -euo pipefail

BASE="${1:-}"
if [ -z "$BASE" ] || [ -z "${BASE//0/}" ] || ! git cat-file -e "$BASE^{commit}" 2>/dev/null; then
  echo "run=true"
  exit 0
fi

PATTERN='^(resources/themes/|resources/content/content\.qss\.template$|scripts/theme-contrast\.py$|Makefile$|\.github/workflows/Quality\.yml$)'
CHANGED="$(git diff --no-renames --name-only "$BASE" HEAD)"
if printf '%s\n' "$CHANGED" | grep -qE "$PATTERN"; then
  printf '%s\n' "$CHANGED" | grep -E "$PATTERN" | sed 's/^/theme change: /' >&2
  echo "run=true"
else
  echo "nothing theme-related changed; skipping" >&2
  echo "run=false"
fi
