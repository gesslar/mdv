#!/usr/bin/env bash
#
# dist.sh — build Linux artifact(s) (deb, rpm, AppImage, Flatpak) inside pinned
# containers: Fedora (docker/Dockerfile) for the rpm, AppImage and Flatpak, and
# Ubuntu (docker/Dockerfile.deb) for the deb. Wrapped by `make linux`.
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
# Ubuntu release:
#   DEB_RELEASE    Ubuntu release the .deb is built on  (default: 26.04)
# The .deb links the system Qt, so it is built on the OLDEST release we support
# and runs there and on anything newer (later Ubuntu, Debian testing). See
# docker/Dockerfile.deb.
#
# The per-format invocation is what the CI workflow uses so it can matrix the
# four builds over their own runners in parallel rather than chain them in one
# container.
#
# Docker-flavoured on purpose: Docker is the most widely available engine, and
# Docker Desktop runs Linux containers on Windows too, so a dev on either OS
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
BASE_RELEASE="${BASE_RELEASE:-44}"      # Fedora release for AppImage/Flatpak
DEB_RELEASE="${DEB_RELEASE:-26.04}"     # Ubuntu release the .deb is built on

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
[[ "$DEB_RELEASE" =~ ^[0-9]+\.[0-9]+$ ]] \
  || { echo "not an Ubuntu release number: $DEB_RELEASE" >&2; exit 2; }

# Is this Fedora release one we build an .rpm for?
wants_rpm() {
  local release="$1" r
  for r in "${RPM_RELEASE_LIST[@]}"; do
    [[ "$r" == "$release" ]] && return 0
  done
  return 1
}

# What to build on a given Fedora release: the AppImage and Flatpak only on
# BASE_RELEASE, the rpm on every release in RPM_RELEASES. Prints the formats,
# or nothing when that release has no work for the requested FORMAT. (The deb
# is not built on Fedora at all — see the Ubuntu step at the bottom.)
formats_for() {
  local release="$1" out=""
  if [[ "$release" == "$BASE_RELEASE" ]]; then
    case "$FORMAT" in
      all) out="appimage flatpak" ;;
      appimage|flatpak) out="$FORMAT" ;;
    esac
  fi
  if [[ "$FORMAT" == all || "$FORMAT" == rpm ]] && wants_rpm "$release"; then
    out="$out rpm"
  fi
  echo "$out"
}

# Build one image and run the given formats in it.
#   build_in <image tag> <Dockerfile> <build arg> <label> <formats>
build_in() {
  local image="$1" dockerfile="$2" build_arg="$3" label="$4" formats="$5"

  echo "==> build image: $image"
  "$DOCKER" build -f "$dockerfile" --build-arg "$build_arg" -t "$image" docker/

  mkdir -p "$FLATPAK_CACHE"
  echo "==> build [ ${formats# } ] on $label in $image (as uid $(id -u))"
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
    -e MDV_FLATPAK_SIGN_KEY -e GPG_PRIVATE_KEY -e GPG_PASSPHRASE \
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
          # Signing key for the Flatpak (release workflow only): import it
          # into a throwaway keyring and unlock it in gpg-agent, since flatpak
          # signs through the agent and cannot be handed a passphrase.
          if [ -n "${MDV_FLATPAK_SIGN_KEY:-}" ]; then
            export GNUPGHOME=/tmp/gnupg
            mkdir -p "$GNUPGHOME" && chmod 700 "$GNUPGHOME"
            # The agent forgets a passphrase after 10 minutes by default, and
            # signing only happens after the whole flatpak-builder build: keep
            # it for two hours so it outlasts a slow (cold-cache) build.
            printf "default-cache-ttl 7200\nmax-cache-ttl 7200\n" > "$GNUPGHOME/gpg-agent.conf"
            printf "%s\n" "$GPG_PRIVATE_KEY" | gpg --batch --quiet --import
            echo unlock | gpg --batch --quiet --pinentry-mode loopback \
              --passphrase "$GPG_PASSPHRASE" --local-user "$MDV_FLATPAK_SIGN_KEY" \
              --sign --output /dev/null
          fi
          make flatpak
          ;;
      esac
    '
}

built=0
for release in $(printf '%s\n' "$BASE_RELEASE" "${RPM_RELEASE_LIST[@]}" | sort -un); do
  formats="$(formats_for "$release")"
  [[ -n "${formats// /}" ]] || continue
  build_in "mdv-build:f$release" docker/Dockerfile "FEDORA=$release" \
           "Fedora $release" "$formats"
  built=1
done
if [[ "$FORMAT" == all || "$FORMAT" == deb ]]; then
  build_in "mdv-build:ubuntu$DEB_RELEASE" docker/Dockerfile.deb \
           "UBUNTU=$DEB_RELEASE" "Ubuntu $DEB_RELEASE" "deb"
  built=1
fi
[[ "$built" == 1 ]] || { echo "nothing to build for: $FORMAT" >&2; exit 2; }

echo "==> artifacts in dist/:"
ls -1 dist/*.deb dist/*.rpm dist/*.AppImage dist/*.AppImage.zsync dist/*.flatpak 2>/dev/null || true
