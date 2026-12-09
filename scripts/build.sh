#!/usr/bin/env bash
# Builds The Archipelago on Linux.
#
#   scripts/build.sh [debug|release|dev] [--run [app arguments]]
#
# dev is the build to work in: its launcher rebuilds the app before starting an island. Start it
# with --run, so the launcher can find the compiler.
#
# vcpkg is cloned into ~/vcpkg on first use unless VCPKG_ROOT points at one already. A checkout
# on a Windows drive under WSL (/mnt/...) builds in ~/.cache/archipelago instead, because building
# across the drive boundary is slow.
set -euo pipefail

config="${1:-debug}"
shift || true
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

export VCPKG_ROOT="${VCPKG_ROOT:-$HOME/vcpkg}"
if [ ! -x "$VCPKG_ROOT/vcpkg" ]; then
  [ -d "$VCPKG_ROOT" ] || git clone https://github.com/microsoft/vcpkg "$VCPKG_ROOT"
  "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics
fi

preset="linux-$config"
case "$root" in
  /mnt/*) build="$HOME/.cache/archipelago/build/$preset" ;;
  *) build="$root/build/$preset" ;;
esac

cmake -S "$root" --preset "$preset" -B "$build"
cmake --build "$build"

if [ "${1:-}" = "--run" ]; then
  shift
  exec "$build/bin/archipelago" "$@"
fi
