#!/usr/bin/env bash
# Check that a staged Windows install tree can run on its own.
#
#   scripts/check-windows-stage.sh build-release/_nsi_stage
#
# On a user's machine there is no Qt or MinGW on PATH to fall back on, and a
# Store package never searches PATH at all, so every DLL that mdv.exe, the Qt
# DLLs and the plugins import has to be either in the stage's bin/ or part of
# Windows. A library that is linked but not staged otherwise builds and
# packages cleanly and then fails on launch with "X.dll was not found".
#
# This reads the import tables (objdump, from MinGW's binutils) instead of
# starting the app: a missing DLL makes Windows show a modal error box, which
# on a build machine would hang the job rather than fail it.
set -euo pipefail

stage=${1:?usage: check-windows-stage.sh <staged install dir>}
[ -f "$stage/bin/mdv.exe" ] || { echo "no bin/mdv.exe under $stage" >&2; exit 2; }
sys32="$(cygpath -u "${SYSTEMROOT:-C:\\Windows}")/System32"

shopt -s nullglob globstar nocasematch
missing=0
for file in "$stage"/bin/*.exe "$stage"/bin/*.dll "$stage"/**/plugins/**/*.dll; do
  while read -r dll; do
    # API sets (api-ms-win-*, ext-ms-*) are resolved by Windows itself.
    [[ $dll == api-ms-* || $dll == ext-ms-* ]] && continue
    [ -e "$stage/bin/$dll" ] && continue
    [ -e "$sys32/$dll" ] && continue
    echo "MISSING: $dll (imported by ${file#"$stage"/})"
    missing=1
  done < <(objdump -p "$file" | sed -n 's/^[[:space:]]*DLL Name: //p' | tr -d '\r')
done

if [ "$missing" -ne 0 ]; then
  echo "The staged app would not start: the DLLs above are neither staged nor part of Windows." >&2
  exit 1
fi
echo "ok: every imported DLL is staged or part of Windows"
