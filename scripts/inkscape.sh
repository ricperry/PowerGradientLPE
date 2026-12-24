#!/usr/bin/env bash
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
export INKSCAPE_PROFILE_DIR="$root/build/profile"
mkdir -p "$INKSCAPE_PROFILE_DIR"
if [[ $# == 0 ]]; then
    set -- "$root/examples/PowerGradient.svg"
fi
exec "$root/build/native/bin/inkscape" --app-id-tag=PowerGradient "$@"
