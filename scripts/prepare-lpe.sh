#!/usr/bin/env bash
# Run from the project root. The second patch also upgrades an older build tree.
set -euo pipefail
src=$1
applied() {
    git apply --reverse --check --directory="$src" "$1" 2>/dev/null
}
if ! applied inkscape-1.4.4-mesh.patch; then
    if ! applied inkscape-1.4.4.patch; then
        git apply --directory="$src" inkscape-1.4.4.patch
    fi
    git apply --directory="$src" inkscape-1.4.4-mesh.patch
fi
for file in src/lpe-powergradient.{cpp,h}; do
    dest="$src/src/live_effects/${file##*/}"
    cmp -s "$file" "$dest" || cp "$file" "$dest"
done
