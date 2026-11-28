#!/usr/bin/env bash
# Prepare the optional ARM64 Bionic VirGL server for apk/build.gradle.
set -euo pipefail

repo=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$repo/out/virgl-android}
version=1.3.0-1
package=virglrenderer-android_${version}_aarch64.deb
url=https://packages.termux.dev/apt/termux-main/pool/main/v/virglrenderer-android/$package
checksum=f1a7297bc0edf701b2955fcc9ba679707e092e1b78d9f1d620ba9e4567aa0c5b
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
curl -fsSL -o "$work/$package" "$url"
printf '%s  %s\n' "$checksum" "$work/$package" | sha256sum -c -
ar p "$work/$package" data.tar.xz | tar -xJf - -C "$work"

prefix=$work/data/data/com.termux/files/usr
libs=$out/jniLibs/arm64-v8a
licenses=$out/assets/licenses/virglrenderer-android
install -Dm755 "$prefix/bin/virgl_test_server_android" "$libs/libvirglserver.so"
install -m755 "$prefix/opt/virglrenderer-android/lib/"{libepoxy,libvirglrenderer}.so "$libs/"
mkdir -p "$licenses"
install -m644 "$prefix/share/doc/virglrenderer-android/"COPYING-* "$licenses/"
printf '%s\n' "Termux $package" "$url" \
    "Source recipe and patches: https://github.com/termux/termux-packages/tree/c9e1b12fdf3483d4a66b0b19bf752098a39f8815/packages/virglrenderer-android" \
    > "$licenses/SOURCE"
printf 'Build the APK with -PandromarchyVirglBundle=%s\n' "$(realpath "$out")"
