#!/usr/bin/env bash
# Build the current dependency with Prism's generic scene optimization.
# Native: script archive work prefix; cross: append --cross-file machine.ini.
set -euo pipefail
if [[ $# -lt 3 ]]; then
    echo 'usage: build-wlroots.sh wlroots-0.18.2.tar.bz2 work-dir install-prefix [meson setup options]' >&2
    exit 2
fi
archive=$(realpath "$1")
work=$(realpath -m "$2")
prefix=$(realpath -m "$3")
shift 3
repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
expected=a28061f7778f28f7be377fd4d6f0ebd58cb2a63b52460e9fde28e2ab43e80cab
[[ $(sha256sum "$archive" | cut -d ' ' -f 1) == "$expected" ]] || { echo 'Wrong source archive' >&2; exit 1; }
[[ ! -e "$work" ]] || { echo 'Use a new work directory' >&2; exit 1; }
mkdir -p "$work"
tar -xjf "$archive" -C "$work"
patch --batch --fuzz=0 -p1 -d "$work/wlroots-0.18.2" < "$repo/patches/wlroots/0001-skip-transparent-scene-draw.patch"
meson setup "$work/build" "$work/wlroots-0.18.2" --prefix "$prefix" \
    --buildtype=release --wrap-mode=nofallback -Dexamples=false "$@"
meson compile -C "$work/build" -j "${PRISM_BUILD_JOBS:-4}"
meson install -C "$work/build" --no-rebuild
sha256sum "$archive" "$repo/patches/wlroots/0001-skip-transparent-scene-draw.patch" > "$work/inputs.sha256"
