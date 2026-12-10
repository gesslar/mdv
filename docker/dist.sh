#!/usr/bin/env bash
#
# dist.sh — build Linux artifact(s) (deb, rpm, AppImage, Flatpak) inside the
# pinned Fedora container (docker/Dockerfile). Wrapped by `make linux`.
#
# Usage:
#   dist.sh             # all four formats (default; what `make linux` runs)
#   dist.sh deb         # only the .deb
#   dist.sh rpm         # only the .rpm — one per Fedora release in RPM_RELEASES
#   dist.sh appimage    # only the .AppImage
#   dist.sh flatpak     # only the .flatpak
#
# Fedora releases:
#   RPM_RELEASES   releases to build an .rpm for        (default: "44 45")
#   BASE_RELEASE   release the other formats build on   (default: 44)
# e.g. `RPM_RELEASES=45 docker/dist.sh rpm` builds just the Fedora 45 .rpm.
# An .rpm carries its release in the name (mdv-<v>-fc45-x86_64.rpm) and in its
# metadata (Release: 1.fc45). The .deb, AppImage and Flatpak are built once.
#
# The per-format invocation is what the CI workflow uses so it can matrix the
# four builds over their own runners in parallel rather than chain them in one
# container.
#
# Docker-flavoured on purpose: Docker is the most widely available engine, and
# Docker Desktop runs Linux containers on Windows + macOS — so a dev on ANY OS
# can produce the Linux artifacts. A Windows dev builds the native installer
# (`make windows`) AND all four Linux formats (`make linux`) from one box. CD
# uses whatever engine the runner provides.
#
# - Runs as your uid/gid (`--user`) so dist/ artifacts are YOURS, not root. We
#   also bind-mount /etc/passwd read-only: docker's `--user` (unlike podman's
#   keep-id) leaves no passwd entry for the uid, which flatpak-builder wants.
# - The cmake formats (deb/rpm/AppImage) build into a container-local dir
#   (RELEASE_DIR=/tmp/build), so your host build trees are never touched.
# - Flatpak needs the sandbox escape hatches (--privileged, /dev/fuse,
#   seccomp=unconfined, XDG_RUNTIME_DIR) + --disable-rofiles-fuse (in the flatpak
#   target) + a persistent runtime cache so the 1.5 GB org.kde.Platform pull
#   happens only on the first run.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO"
DOCKER="${DOCKER:-docker}"            # override to point at a specific docker CLI
FLATPAK_CACHE="${FLATPAK_CACHE:-$HOME/.cache/mdv-flatpak}"
FORMAT="${1:-all}"
RPM_RELEASES="${RPM_RELEASES:-44 45}"   # Fedora releases that get an .rpm
BASE_RELEASE="${BASE_RELEASE:-44}"      # Fedora release for deb/AppImage/Flatpak

case "$FORMAT" in
  all|deb|rpm|appimage|flatpak) ;;
  *) echo "unknown format: $FORMAT (expected: all | deb | rpm | appimage | flatpak)" >&2; exit 2 ;;
esac
# Split the list ONCE, on any whitespace (spaces, tabs, newlines), and use the
# resulting array everywhere — so however the list was written, validation,
# the build loop and the membership check below all see the same entries.
read -r -d '' -a RPM_RELEASE_LIST <<< "$RPM_RELEASES" || true
for r in "${RPM_RELEASE_LIST[@]}" "$BASE_RELEASE"; do
  [[ "$r" =~ ^[0-9]+$ ]] || { echo "not a Fedora release number: $r" >&2; exit 2; }
done

# Is this Fedora release one we build an .rpm for?
wants_rpm() {
  local release="$1" r
  for r in "${RPM_RELEASE_LIST[@]}"; do
    [[ "$r" == "$release" ]] && return 0
  done
  return 1
}

# What to build on a given Fedora release: the non-rpm formats only on
# BASE_RELEASE, the rpm on every release in RPM_RELEASES. Prints the formats,
# or nothing when that release has no work for the requested FORMAT.
formats_for() {
  local release="$1" out=""
  if [[ "$release" == "$BASE_RELEASE" ]]; then
    case "$FORMAT" in
      all) out="deb appimage flatpak" ;;
      deb|appimage|flatpak) out="$FORMAT" ;;
    esac
  fi
  if [[ "$FORMAT" == all || "$FORMAT" == rpm ]] && wants_rpm "$release"; then
    out="$out rpm"
  fi
  echo "$out"
}

# Build the image for one Fedora release and run the given formats in it.
build_on() {
  local release="$1" formats="$2"
  local image="mdv-build:f$release"

  echo "==> build image: $image"
  "$DOCKER" build --build-arg "FEDORA=$release" -t "$image" docker/

  mkdir -p "$FLATPAK_CACHE"
  echo "==> build [$formats ] on Fedora $release in $image (as uid $(id -u))"
  # --platform=linux/amd64: run as x86_64 regardless of host (no-op on x86_64,
  # emulated on arm64) — matches the pinned-x86_64 image + toolchain above.
  "$DOCKER" run --rm --platform=linux/amd64 \
    --user "$(id -u):$(id -g)" --security-opt label=disable \
    --privileged --device /dev/fuse --security-opt seccomp=unconfined \
    -v "$REPO":/work -w /work \
    -v /etc/passwd:/etc/passwd:ro \
    -e HOME=/tmp/fphome -e XDG_RUNTIME_DIR=/tmp/xdg \
    -v "$FLATPAK_CACHE":/tmp/fphome/.local/share/flatpak \
    -e FORMATS="$formats" \
    "$image" bash -euc '
      mkdir -p /tmp/fphome /tmp/xdg && chmod 700 /tmp/xdg

      # The cmake formats share one release build in a container-local dir;
      # flatpak-builder builds its own copy in its sandbox.
      cmake_formats=""
      for f in $FORMATS; do
        [ "$f" = flatpak ] || cmake_formats="$cmake_formats $f"
      done
      if [ -n "$cmake_formats" ]; then
        make $cmake_formats RELEASE_DIR=/tmp/build
      fi
      case " $FORMATS " in
        *" flatpak "*)
          flatpak --user remote-add --if-not-exists flathub https://flathub.org/repo/flathub.flatpakrepo
          make flatpak
          ;;
      esac
    '
}

built=0
for release in $(printf '%s\n' "$BASE_RELEASE" "${RPM_RELEASE_LIST[@]}" | sort -un); do
  formats="$(formats_for "$release")"
  [[ -n "${formats// /}" ]] || continue
  build_on "$release" "$formats"
  built=1
done
[[ "$built" == 1 ]] || { echo "nothing to build for: $FORMAT" >&2; exit 2; }

echo "==> artifacts in dist/:"
ls -1 dist/*.deb dist/*.rpm dist/*.AppImage dist/*.flatpak 2>/dev/null || true
