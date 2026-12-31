#!/usr/bin/env bash
# Run from the project root. Upgrade older extracted trees in patch order.
set -euo pipefail
src=$1
applied() {
    git apply --reverse --check --directory="$src" "$1" 2>/dev/null
}
if ! applied inkscape-1.4.4-desktop.patch && ! applied inkscape-1.4.4-studio.patch; then
    if ! applied inkscape-1.4.4-quality.patch; then
        if ! applied inkscape-1.4.4-mesh.patch; then
            if ! applied inkscape-1.4.4.patch; then
                git apply --directory="$src" inkscape-1.4.4.patch
            fi
            git apply --directory="$src" inkscape-1.4.4-mesh.patch
        fi
        if ! applied inkscape-1.4.4-parallel.patch; then
            git apply --directory="$src" inkscape-1.4.4-parallel.patch
        fi
        git apply --directory="$src" inkscape-1.4.4-quality.patch
    fi
    if ! applied inkscape-1.4.4-opacity.patch; then
        git apply --directory="$src" inkscape-1.4.4-opacity.patch
    fi
    git apply --directory="$src" inkscape-1.4.4-studio.patch
fi
if ! applied inkscape-1.4.4-unfolded.patch; then
    if ! applied inkscape-1.4.4-guides.patch; then
        git apply --directory="$src" inkscape-1.4.4-guides.patch
    fi
    git apply --directory="$src" inkscape-1.4.4-unfolded.patch
fi
if ! applied inkscape-1.4.4-desktop.patch; then
    git apply --directory="$src" inkscape-1.4.4-desktop.patch
fi
if ! applied inkscape-1.4.4-export.patch; then
    git apply --directory="$src" inkscape-1.4.4-export.patch
fi
if ! applied inkscape-1.4.4-text.patch; then
    git apply --directory="$src" inkscape-1.4.4-text.patch
fi
if ! applied inkscape-1.4.4-convert.patch; then
    git apply --directory="$src" inkscape-1.4.4-convert.patch
fi
if ! applied inkscape-1.4.4-shapes.patch; then
    git apply --directory="$src" inkscape-1.4.4-shapes.patch
fi
for file in src/powergradient-text.h src/lpe-powergradient.{cpp,h} src/powergradient-export.{cpp,h} src/powergradient-editor.cpp src/powergradient-profile.h src/powergradient-sampling.h; do
    dest="$src/src/live_effects/${file##*/}"
    cmp -s "$file" "$dest" || cp "$file" "$dest"
done
table="$src/src/live_effects/powergradient-materials.inc"
python3 scripts/materials.py --header >"$table.tmp"
if cmp -s "$table.tmp" "$table"; then
    unlink "$table.tmp"
else
    mv "$table.tmp" "$table"
fi
# Embed icons and the native preview atlas in the library.
icons="$src/src/live_effects/powergradient-icons.c"
glib-compile-resources src/icons/powergradient.gresource.xml --sourcedir=src/icons --sourcedir=src/materials \
    --generate-source --c-name=powergradient --target="$icons.tmp"
if cmp -s "$icons.tmp" "$icons"; then
    unlink "$icons.tmp"
else
    mv "$icons.tmp" "$icons"
fi
