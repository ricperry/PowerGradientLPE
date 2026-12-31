#!/usr/bin/env bash
# Build an account-local patch against the exact Fedora 45 source package.
set -euo pipefail
cd "$(dirname "$0")/../.."
version=1.4.4-5.fc45
lib=libinkscape_base.so.1.4.4.0
name=PowerGradient-$version.x86_64
base=build/fedora
src=$base/source
rpm=$base/rpms/inkscape-$version.src.rpm
out=build/$name
[[ $(rpm -q inkscape inkscape-libs) == "inkscape-$version.x86_64"$'\n'"inkscape-libs-$version.x86_64" ]] || {
    echo "Requires Inkscape $version.x86_64" >&2
    exit 1
}
mkdir -p "$base/rpms" "$base/upstream" "$src"
if [[ ! -e $rpm ]]; then
    curl -fL --retry 2 "https://mirror.cs.princeton.edu/pub/mirrors/fedora/linux/releases/45/Everything/source/tree/Packages/i/${rpm##*/}" -o "$rpm.part"
    mv "$rpm.part" "$rpm"
fi
echo "9a72493150557ea20b6c072aa0ed244291364d8757b8909a39704c4577015fcd  $rpm" | sha256sum -c
rpmkeys --checksig "$rpm"
rpm2cpio "$rpm" | (cd "$base/upstream" && cpio -idm --quiet)
if [[ ! -e $src/CMakeLists.txt ]]; then
    tar xf "$base/upstream/inkscape-1.4.4.tar.xz" -C "$src" --strip-components=1
fi
for patch in "$base"/upstream/inkscape-*.patch scripts/fedora/restore-environment.patch; do
    if ! git apply --check --reverse --directory="$src" "$patch" 2>/dev/null; then
        git apply --directory="$src" "$patch"
    fi
done
scripts/prepare-lpe.sh "$src"
f=$PWD/build/fedora/sdk/usr
s=$PWD/build/sdk/usr
export PKG_CONFIG_PATH=$f/lib64/pkgconfig:$s/lib64/pkgconfig
export CMAKE_PREFIX_PATH=$f:$s
export LIBRARY_PATH=$f/lib64:$s/lib64
cmake -S build/fedora/source -B build/fedora/native -G Ninja \
 -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_CXX_COMPILER=/usr/bin/g++ -DCMAKE_C_COMPILER=/usr/bin/gcc \
 -DCMAKE_POLICY_VERSION_MINIMUM=3.10 -DCMAKE_SKIP_RPATH=ON \
 -DCMAKE_CXX_FLAGS_RELEASE="-O2 -g0 -DNDEBUG -include cstdint -include algorithm -fstack-clash-protection -fcf-protection -fno-omit-frame-pointer -fstack-protector-strong -D_FORTIFY_SOURCE=3" \
 -DCMAKE_SHARED_LINKER_FLAGS="-L$f/lib64 -L$s/lib64 -Wl,--as-needed,-z,relro,-z,now" -DCMAKE_EXE_LINKER_FLAGS="-L$f/lib64 -L$s/lib64" \
 -DENABLE_POPPLER=ON -DWITH_NLS=ON -DWITH_IMAGE_MAGICK=OFF -DWITH_GRAPHICS_MAGICK=ON -DBUILD_TESTING=OFF
for feature in ENABLE_POPPLER ENABLE_POPPLER_CAIRO WITH_GNU_READLINE WITH_GSPELL WITH_GSOURCEVIEW \
               WITH_GRAPHICS_MAGICK WITH_LIBCDR WITH_LIBWPG WITH_LIBVISIO WITH_NLS WITH_OPENMP; do
    grep -q "^$feature:BOOL=ON" "$base/native/CMakeCache.txt" || {
        echo "Missing $feature. Check development packages." >&2
        exit 1
    }
done
cmake --build "$base/native" --target inkscape_base --parallel "${JOBS:-6}"
mkdir -p "$out/lib"
strip --strip-unneeded -o "$out/lib/$lib" "$base/native/lib64/$lib"
if readelf -d "$out/lib/$lib" | grep -E 'RPATH|RUNPATH'; then
    echo "Unexpected runtime library search path" >&2
    exit 1
fi
cp scripts/fedora/{power-gradient,README.md} examples/{Materials,Orbit,Ribbons,Studio}.svg "$out/"
(
    cd "$out"
    sha256sum power-gradient "lib/$lib" /usr/bin/inkscape "/usr/lib64/inkscape/$lib" >SHA256SUMS
    ./power-gradient status
)
tar -C build -cJf "build/$name.tar.xz" "$name"
sha256sum "build/$name.tar.xz" >"build/$name.tar.xz.sha256"
