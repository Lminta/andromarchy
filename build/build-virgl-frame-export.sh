#!/usr/bin/env bash
# Cross-build the experimental Android VirGL renderer for the APK.
set -euo pipefail

if [[ $# != 3 ]]; then
    echo "Usage: $0 TERMUX_PATCHED_VIRGL_SOURCE ANDROID_NDK OUTPUT_BUNDLE" >&2
    exit 2
fi

repo=$(cd "$(dirname "$0")/.." && pwd)
source_dir=$(realpath "$1")
ndk=$(realpath "$2")
output=$(realpath -m "$3")
toolchain=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin
test -f "$source_dir/COPYING-gl4es"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
stage=$work/install
src=$work/source
mkdir "$src"
cp -a "$source_dir/." "$src"

# The Termux recipe also builds for older API levels. API 30 provides timespec_get.
sed -i "s/foreach f : \['strtok_r'\]/foreach f : ['strtok_r', 'timespec_get']/" "$src/meson.build"
for patch_file in "$repo"/patches/virglrenderer/*.patch; do
    patch -d "$src" -p1 --batch < "$patch_file"
done
cp "$repo"/native/virgl/andromarchy_android_frame.{c,h} "$src/src/vrend/"

cat > "$work/android.ini" <<EOF
[binaries]
c = '$toolchain/aarch64-linux-android30-clang'
cpp = '$toolchain/aarch64-linux-android30-clang++'
ar = '$toolchain/llvm-ar'
strip = '$toolchain/llvm-strip'
pkg-config = '$(command -v pkg-config)'
[properties]
needs_exe_wrapper = true
pkg_config_libdir = '$stage/lib/pkgconfig'
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
EOF

meson setup "$work/epoxy" "$src/libepoxy" --cross-file "$work/android.ini" \
    --prefix "$stage" --libdir lib -Degl=yes -Dglx=no -Dx11=false
ninja -C "$work/epoxy" install
meson setup "$work/virgl" "$src" --cross-file "$work/android.ini" \
    --prefix "$stage" --libdir lib -Dvenus=false -Dplatforms=egl -Dbuildtype=release
# Install the targets to replace build-machine library paths with the APK runpath.
ninja -C "$work/virgl" install

lib=$output/jniLibs/arm64-v8a
licenses=$output/assets/licenses/virglrenderer-android
install -Dm755 "$stage/bin/virgl_test_server" "$lib/libvirglserver.so"
install -m755 "$stage/lib/libvirglrenderer.so" "$stage/lib/libepoxy.so" "$lib/"
install -Dm644 "$src/COPYING" "$licenses/COPYING-virglrenderer"
install -m644 "$src/libepoxy/COPYING" "$licenses/COPYING-libepoxy"
install -m644 "$src/COPYING-gl4es" "$licenses/COPYING-gl4es"
printf '%s\n' \
    'VirGL 1.3.0 and libepoxy 1.5.10, with Termux Android patches and Andromarchy frame export patches.' \
    'https://github.com/termux/termux-packages/tree/c9e1b12fdf3483d4a66b0b19bf752098a39f8815/packages/virglrenderer-android' > "$licenses/SOURCE"
printf '%s\n' 'Andromarchy VirGL frame export' > "$output/desktop-frame-export"
