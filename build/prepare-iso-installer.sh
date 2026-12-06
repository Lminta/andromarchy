#!/usr/bin/env bash
# Bundle the rootless ISO tools and the Android-specific part of a tested ARM64 guest.
set -euo pipefail
cd "$(dirname "$(realpath "$0")")/.."
repo=$PWD
: "${1:?usage: build/prepare-iso-installer.sh BASE_ROOTFS PATCHED_GRAPHICS OUTPUT}"
base=$(realpath "$1")
graphics=$(realpath "${2:?patched graphics tree required}")
output=$(realpath -m "${3:?output directory required}")
packages=$repo/out/iso-tools/packages
mkdir -p "$packages" "$output"
work=$(mktemp -d "$output/.stage.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work"/{alpine,runtime,assets/iso-tools,jniLibs/arm64-v8a}

while read -r hash package; do
  cached="$packages/$package"
  if [[ ! -f $cached ]]; then
    curl -fsSL --retry 2 "https://dl-cdn.alpinelinux.org/alpine/edge/main/aarch64/$package" -o "$cached.part"
    mv -f "$cached.part" "$cached"
  fi
  printf '%s  %s\n' "$hash" "$cached" | sha256sum -c --status
  bsdtar -xf "$cached" --exclude '.SIGN.*' --exclude '.PKGINFO' -C "$work/alpine"
done < build/iso/alpine-arm64.sha256

cp -L "$work/alpine/lib/ld-musl-aarch64.so.1" "$work/jniLibs/arm64-v8a/libiso-musl.so"
cp -L "$work/alpine/sbin/btrfs" "$work/assets/iso-tools/"
for name in bsdtar unsquashfs; do
  cp -L "$work/alpine/usr/bin/$name" "$work/assets/iso-tools/"
done
for directory in "$work/alpine/lib" "$work/alpine/usr/lib"; do
  find "$directory" -maxdepth 1 \( -name '*.so.*' -o -name 'libc.musl-*.so.1' \) -print0 |
    while IFS= read -r -d '' library; do
      cp -L "$library" "$work/assets/iso-tools/"
    done
done

while read -r path; do
  [[ $path && $path != \#* ]] || continue
  install -D -m 755 "$base/$path" "$work/runtime/$path"
done < build/iso/runtime-files
for path in usr/bin/Hyprland usr/bin/hyprctl usr/lib/libaquamarine.so.0.16.0 usr/lib/hyprland-plugins/libhyprgrass.so; do
  install -D "$graphics/$path" "$work/runtime/$path"
done
mkdir -p "$work/runtime/root/.local/share"
cp -a "$base/root/.local/share/squeekboard" "$work/runtime/root/.local/share/"
cp -a "$base/root/.config/omarchy/plugins" "$base/root/.config/omarchy/hooks" "$work/runtime/root/.config/omarchy/"
ln -s libfakeroot-0.so "$work/runtime/usr/local/lib/libfakeroot.so"
tar -C "$work/runtime" --hard-dereference -cf "$work/assets/iso-tools/guest-runtime.tar" .
cp build/iso/guest-abi "$work/assets/iso-tools/guest-abi"
cp build/iso/alpine-arm64.sha256 "$work/assets/iso-tools/alpine-arm64.sha256"
rm -rf -- "$output/assets/iso-tools"
mkdir -p "$output/assets" "$output/jniLibs/arm64-v8a"
mv "$work/assets/iso-tools" "$output/assets/"
mv -f "$work/jniLibs/arm64-v8a/libiso-musl.so" "$output/jniLibs/arm64-v8a/"
