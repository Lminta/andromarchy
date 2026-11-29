> [!WARNING]
> **AI-built project for personal use.** This experimental port was implemented entirely by AI and is provided as-is,
> with no guarantees of reliability, device compatibility, or support.

# Andromarchy for ARM64 Android

<p align="center">
  <img src="docs/images/andromarchy-logo.png" alt="Andromarchy’s green ouroboros woven into the Omarchy emblem" width="330"><br>
  <img src="docs/images/andromarchy-wordmark.png" alt="ANDROMARCHY" width="285">
</p>

**[Download the 1.1.5 ARM64 APK](https://github.com/Lminta/andromarchy/releases/download/v1.1.5/Andromarchy-1.1.5.apk)** ·
[Release notes](https://github.com/Lminta/andromarchy/releases/tag/v1.1.5) ·
[Getting started](#getting-started)

Andromarchy runs **Omarchy**, an Arch Linux ARM desktop with the Hyprland Wayland compositor, inside an app
for ARM64 Android devices. It runs in Android’s app sandbox and requires no root access, bootloader unlock,
custom kernel, or virtual machine.

**Verified on the Samsung Galaxy Tab S10 FE** with Exynos 1580 and Xclipse 540, running stock One UI in a
secondary Android user. [Port notes and test results](docs/xclipse-port.md)

You can use a Linux terminal, Git, and other ARM64 Linux apps alongside Android. Andromarchy forwards touch,
mouse, keyboard, and clipboard input to the desktop. A connected hardware keyboard suppresses the automatic
on-screen keyboard. Open Omarchy’s menu with **Super + Space** and end the Linux session with **Stop Linux** in
the Android notification.

## Getting started

1. Install the ARM64 APK and allow about **25 GiB** of free space for the Omarchy ISO download, extraction, and
   installed system.
2. On first launch, choose a Linux username and password, timezone, Git name and email, and keyboard layouts.
   The setup password is also the guest’s `sudo` password.
3. Let Andromarchy download and verify the ISO. You can pause and resume the download. **Settings → Omarchy ISO**
   lets you check the upstream release and delete the cached installer.
4. Once the desktop opens, update the installed guest with `omarchy update`. Its Linux files and preferences
   persist across ordinary app and guest package updates. Clearing Android app storage removes the guest and the ISO cache.

## Portable graphics

Automatic VirGL acceleration for the Hyprland desktop is available on compatible devices running
Android 16 or later. It retains the original Qualcomm Adreno KGSL backend and a software rendering path.

Hyprland switches to direct Android GPU presentation after the first confirmed frame. If VirGL stops presenting
while Hyprland continues drawing, the app resumes the shared-memory display path. To use software rendering from
startup, go to **Andromarchy Settings → Connection**, enable **Force software rendering**, and restart the app.

Supported Linux OpenGL apps can use GPU acceleration when launched with `andromarchy-virgl PROGRAM`.
The 1.1.3 APK remains available for software composition on Xclipse. [Graphics notes and build instructions](docs/xclipse-port.md#portable-gpu-release-build) · [1.1.3 release](https://github.com/Lminta/andromarchy/releases/tag/v1.1.3)

## Synthetic performance tests

On the Tab S10 FE at 1440×900 (Performance mode) and 90 Hz, 1.1.5 presents the next VirGL frame as soon as Android commits the preceding one. It also reuses GPU buffer imports. Both builds used the same resolution and pixel format.

| Metric | 1.1.4 | 1.1.5 |
| --- | ---: | ---: |
| Presented FPS under load | 45.1 | 89.9 |
| p95 frame interval under load | 22.4 ms | 11.2 ms |
| Median key-to-visible latency | 71.6 ms | 35.9 ms |
| p95 key-to-visible latency | 83.4 ms | 41.2 ms |

The FPS test used an animated Wayland window and two guest CPU workers. The separate latency test measured 20 injected keypresses per build through Android’s virtual display capture. One run immediately after startup still had a 255 ms frame gap before settling near 90 FPS. [Full results and reproducible test steps](docs/xclipse-port.md#repeatable-performance-comparison)

## How it works

- **Installation.** The app resolves the latest stable Omarchy ARM64 release and verifies the ISO against its published
  SHA-256. It extracts the packaged Arch filesystem into private Android app storage, creates your Linux account,
  and applies the Android compatibility patches. The ISO must match the compositor versions supported by the APK.
- **Linux runtime.** A native launcher starts ARM64 Linux programs with a patched glibc loader. `fakechroot` gives
  them a Linux filesystem view inside the app’s private files. `fakeroot` lets package tools and `sudo` perform
  guest administration under the Android app UID. Each Android user has its own app data. Linux apps, including
  Flatpak apps, share the Android app’s access.
- **Display and graphics.** Hyprland uses a patched Aquamarine backend. Mesa llvmpipe renders software sessions,
  and those frames reach the Android app through shared memory. In a portable GPU session, VirGL renders
  through Android EGL/GLES and passes Android hardware buffers and their fences to SurfaceFlinger.
  [Graphics notes and benchmarks](docs/xclipse-port.md#optional-virgl-for-linux-applications)
- **Guest updates.** Omarchy and Pacman update the guest from their signed repositories. Package holds preserve the
  patched graphics stack, and package hooks and app startup reapply the managed compatibility files.

This fork builds on the original Andromarchy and its upstream projects. It is licensed under the GPL-3.0. [License](LICENSE)

<details>
<summary>Original README</summary>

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
- About 25 GiB of free space for a fresh official ISO install, including temporary extraction space. The legacy
  Andromarchy archive installer needs about 15 GB.
- Wi-Fi for the first launch. The official Omarchy 4.5.0 ARM64 ISO download is about 5.7 GiB.

| Tested device | Graphics |
| --- | --- |
| POCO Pad 2 Pro (Adreno 810, HyperOS) | KGSL acceleration |
| Samsung Galaxy Tab S10 FE (Xclipse 540, One UI) | llvmpipe composition with optional VirGL acceleration for Linux apps |

The Tab S10 FE desktop, input, and VirGL were verified on the primary Android user. On a secondary user, the desktop booted after an in-place APK upgrade and the Arch runtime, Git, and package update preview passed.

## Install

1. Install `Andromarchy.apk`. For the Tab S10 FE, build it with the [official ISO installer bundle](docs/xclipse-port.md#official-iso-installer). Adreno devices can continue using the [legacy Andromarchy installer](../../releases/latest).
2. Open it. The official ISO setup asks for a Linux username and password, timezone, Git identity, and keyboard layouts. Use that Linux password when `sudo` prompts. You can pause the download and resume it using the saved bytes.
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
- **Updates:** ISO guests use Omarchy's signed package repositories, update command and migrations. Pacman holds and hooks preserve the patched graphics stack and restore Android compatibility after transactions. The Android app can check and clear its ISO cache from **Settings → Omarchy ISO**. The ISO is used for fresh installs.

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

The legacy guest builder resolves the latest stable release from [`omacom/omarchy`](https://github.com/omacom/omarchy/releases/latest) before installing its desktop into the Arch ARM rootfs and applying the Android patches. It records the resolved ref and commit in `/etc/lotfix-omarchy-version`. Set `OMARCHY_REF` to an exact release tag to reproduce the Omarchy source checkout. The legacy APK downloader uses the paired Andromarchy rootfs archive configured with `andromarchyRootfsUrl`.

## License and credits

GPL-3.0 (see [LICENSE](LICENSE)). The Android app is based on
[lfdevs/anland-termux](https://github.com/lfdevs/anland-termux) (GPL-3.0). Andromarchy uses lfdevs's Mesa for
Android, termux-va and XWayland patches, and builds on [Omarchy](https://github.com/basecamp/omarchy), Hyprland,
Arch Linux ARM, Mesa, Squeekboard, hyprgrass, PipeWire, Flatpak and fakechroot.

</details>
