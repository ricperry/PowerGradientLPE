#!/usr/bin/env bash
# Build against the official tarball, using the matching installed data files.
set -euo pipefail
cd "$(dirname "$0")/.."
archive=build/inkscape-1.4.4.tar.xz
source_dir=build/inkscape-1.4.4_2026-05-05_dcaf3e7d9e
patch=inkscape-1.4.4.patch
mkdir -p build
if [[ ! -f $archive ]]; then
    curl -fL --retry 2 https://inkscape.org/gallery/item/59505/inkscape-1.4.4.tar.xz -o "$archive.part"
    mv "$archive.part" "$archive"
fi
echo "bbce5753a1e08b871a5cf16c665eb060700aaab9a6a379dc63f4c4d9b3b8856e  $archive" | sha256sum -c
if [[ ! -d $source_dir ]]; then
    tar -xf "$archive" -C build
fi
if ! git apply --reverse --check --directory="$source_dir" "$patch" 2>/dev/null; then
    git apply --directory="$source_dir" "$patch"
fi
for file in src/lpe-powergradient.{cpp,h}; do
    dest="$source_dir/src/live_effects/${file##*/}"
    cmp -s "$file" "$dest" || cp "$file" "$dest"
done

extra=()
sdk="$PWD/build/sdk/usr"
if [[ -d $sdk/lib64/pkgconfig ]]; then
    export PKG_CONFIG_PATH="$sdk/lib64/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
    export CMAKE_PREFIX_PATH="$sdk${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
    export LIBRARY_PATH="$sdk/lib64${LIBRARY_PATH:+:$LIBRARY_PATH}"
    extra+=("-DCMAKE_EXE_LINKER_FLAGS=-L$sdk/lib64" "-DCMAKE_SHARED_LINKER_FLAGS=-L$sdk/lib64")
fi
cmake -S "$source_dir" -B build/native -G Ninja \
    -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCMAKE_C_COMPILER=/usr/bin/gcc \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.10 -DCMAKE_CXX_FLAGS_RELEASE="-O0 -g0 -DNDEBUG -include cstdint -include algorithm" \
    -DENABLE_POPPLER=OFF -DWITH_NLS=OFF -DWITH_IMAGE_MAGICK=OFF -DWITH_GRAPHICS_MAGICK=OFF \
    -DBUILD_TESTING=OFF "${extra[@]}"
cmake --build build/native --target inkscape --parallel "${JOBS:-6}"
build/native/bin/inkscape --version
