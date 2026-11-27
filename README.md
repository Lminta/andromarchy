
# Andromarchy

**The Samsung Galaxy Tab S10 FE (Xclipse 540) port was implemented entirely by AI.** It builds on the original Andromarchy project and the upstream work credited below.

**Omarchy (Arch Linux + Hyprland) on Android, as one app. No root, no proot, no virtual machine.**

Andromarchy runs a full Arch Linux ARM desktop on an Android tablet. Linux programs run directly on the device.
The desktop supports touch, an on-screen keyboard, sound, and cameras. You get Omarchy's
desktop with its apps, the Flatpak store, Brave, VS Code, and anything else from Arch Linux ARM.

<img width="800" height="450" alt="andromarchy_demo" src="https://github.com/user-attachments/assets/61e4b65d-52a7-4d93-b21b-31fb3c5ac1d8" />

Watch full Demo on Youtube: (https://youtu.be/V79Su8oHRUI)

## Requirements

- ARM64 Android 11 or later.
- About 15 GB of free space.
- Wi-Fi for the first launch, which downloads the system (about 1.9 GB).

| Tested device | Graphics |
| --- | --- |
| POCO Pad 2 Pro (Adreno 810, HyperOS) | KGSL acceleration |
| Samsung Galaxy Tab S10 FE (Xclipse 540, One UI) | llvmpipe composition with optional VirGL acceleration for Linux apps |

The Tab S10 FE desktop, input, and VirGL were verified on the primary Android user. On a secondary user, the desktop booted after an in-place APK upgrade and the Arch runtime, Git, and package update preview passed.

## Install

1. Install `Andromarchy.apk`. For Adreno devices, use the [latest release](../../releases/latest). For the Tab S10 FE, use the APK and matching rootfs built from this port. The [device notes](docs/xclipse-port.md) explain how to build the pair and supply the rootfs to the installer.
2. Open it. The first-launch screen asks for your name, email and keyboard layouts, then downloads and unpacks the
   system.
3. The desktop appears. Omarchy's menu opens with **Super + Space**.

The [user guide](docs/user-guide.md) explains the touch gestures, the on-screen keyboard, the Android settings to
change (HyperOS/MIUI take some gestures for themselves), installing apps, and the self-test.

## Xclipse 540 GPU acceleration

With VirGL bundled in the APK, launch a Linux application from a terminal with `andromarchy-virgl PROGRAM [ARGS...]` to use the Xclipse 540 GPU. This path was verified with a Wayland app on the tablet. Hyprland and apps launched normally use llvmpipe software rendering. Guest Vulkan acceleration remains unverified. See the [VirGL build instructions](docs/xclipse-port.md#optional-virgl-for-linux-applications).

## How it works

- **No proot.** Programs run under a patched glibc loader, with `fakechroot` (made thread-safe) and `fakeroot` over
  TCP for the root filesystem view. A preloaded library (`native/android-compat.c`) covers what Android forbids to
  apps: blocked syscalls, hard links, `O_TMPFILE`, `/proc/self/exe`. Programs that make system calls themselves (Go,
  Bun, Free Pascal) get the same translation through a seccomp trap.
- **Display:** Hyprland on an Android backend for aquamarine. The app shows the output as an Android surface and
  forwards touch, keyboard, mouse and the clipboard.
- **Graphics:** Adreno uses Mesa Freedreno or Turnip via KGSL, with accelerated XWayland. The software
  backend uses llvmpipe and shared-memory frames and runs XWayland without glamor.
- **Flatpak** without user namespaces: sandboxes are built as trees of links (`native/bwrap-flatpak.py`), with a
  document portal and `flatpak-spawn` stand-ins.
- **Updates:** The Omarchy update menu runs the Arch guest's package updater. Pacman holds and hooks preserve the
  patched graphics stack and fakechroot across updates.

## Known limits

- Flatpak apps are not isolated from each other: Android gives apps no way to build real sandboxes.
- YouTube in Brave decodes video on the processor (hardware decoding works in `mpv` and `ffmpeg`).
- Old games that change the screen resolution (Allegro 4 and similar) are drawn full-screen but don't receive taps
  yet. Play them in windowed mode.
- There is no real administrator account: `sudo` installs and configures Linux software but cannot change Android.

## Building

`build/build-rootfs-native.sh` builds the system image on the device itself, inside a running Andromarchy, with
`build/build-inside.sh` (Mesa, XWayland, Hyprland, Squeekboard, fakechroot, Omarchy). The APK builds with Gradle in
`apk/`. The patches to upstream projects are in `patches/`.

The guest builder resolves the latest stable release from [`omacom/omarchy`](https://github.com/omacom/omarchy/releases/latest) before installing its desktop into the Arch ARM rootfs and applying the Android patches. It records the resolved ref and commit in `/etc/lotfix-omarchy-version`. Set `OMARCHY_REF` to an exact release tag to reproduce the Omarchy source checkout. The APK's first-launch downloader uses the paired Andromarchy rootfs archive configured with `andromarchyRootfsUrl`.

## License and credits

GPL-3.0 (see [LICENSE](LICENSE)). The Android app is based on
[lfdevs/anland-termux](https://github.com/lfdevs/anland-termux) (GPL-3.0). Andromarchy uses lfdevs's Mesa for
Android, termux-va and XWayland patches, and builds on [Omarchy](https://github.com/basecamp/omarchy), Hyprland,
Arch Linux ARM, Mesa, Squeekboard, hyprgrass, PipeWire, Flatpak and fakechroot.
