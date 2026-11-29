> [!WARNING]
> **AI-built project for personal use.** This experimental port was implemented entirely by AI and is provided as-is,
> with no guarantees of reliability, device compatibility, or support.

# Andromarchy for ARM64 Android

<p align="center">
  <img src="docs/images/andromarchy-logo.png" alt="Andromarchy’s green ouroboros woven into the Omarchy emblem" width="330"><br>
  <img src="docs/images/andromarchy-wordmark.png" alt="ANDROMARCHY" width="285">
</p>

**[Download the latest ARM64 APK](https://github.com/Lminta/andromarchy/releases/latest)** ·
[Getting started](#getting-started) ·
[Releases](https://github.com/Lminta/andromarchy/releases)

Andromarchy runs **Omarchy**, an Arch Linux ARM desktop with the Hyprland Wayland compositor, inside an app
for ARM64 Android devices. It runs in Android’s app sandbox and requires no root access, bootloader unlock,
custom kernel, or virtual machine.

**Verified on the Samsung Galaxy Tab S10 FE** with Exynos 1580 and Xclipse 540, running stock One UI in a
secondary Android user. [Port notes and test results](docs/xclipse-port.md)

You can use a Linux terminal, Git, and other ARM64 Linux apps alongside Android. Andromarchy forwards touch,
mouse, keyboard, and clipboard input to the desktop. A connected hardware keyboard suppresses the automatic
on-screen keyboard. Open Omarchy’s menu with **Super + Space** and end the Linux session with **Stop Linux** in
the Android notification.

[Watch the desktop demo](Andromarchy_demo.webm)

## Getting started

1. Install the APK on an **ARM64 device running Android 11 or later**. Allow about **25 GiB** of free space for
   the Omarchy ISO download, extraction, and installed system.
2. On first launch, choose a Linux username and password, timezone, Git name and email, and keyboard layouts.
   The setup password is also the guest’s `sudo` password.
3. Let Andromarchy download and verify the ISO. You can pause and resume the download. **Settings → Omarchy ISO**
   lets you check the upstream release and delete the cached installer.
4. Once the desktop opens, update the installed guest with `omarchy update`. Its Linux files and preferences
   persist across ordinary app and guest package updates. Clearing Android app storage removes the guest and the ISO cache.

[User guide](docs/user-guide.md)

## Portable graphics

Automatic VirGL acceleration for the Hyprland desktop is available on compatible devices running
Android 16 or later. Andromarchy also supports Qualcomm Adreno via KGSL and software rendering via llvmpipe.

Hyprland switches to direct Android GPU presentation after the first confirmed frame. If VirGL stops presenting
while Hyprland continues drawing, the app resumes the shared-memory display path. To use software rendering from
startup, go to **Andromarchy Settings → Connection**, enable **Force software rendering**, and restart the app.

Supported Linux OpenGL apps can use GPU acceleration when launched with `andromarchy-virgl PROGRAM`.
[Graphics notes and build instructions](docs/xclipse-port.md#portable-gpu-release-build)

## Synthetic performance tests

On the Tab S10 FE at 1440×900 in Performance mode, Andromarchy sustained **89.9 presented FPS** on a 90 Hz display during an animated Wayland workload with two background CPU workers. The p95 frame interval was **11.2 ms**.

A separate test with 20 injected keypresses measured **35.9 ms median** and **41.2 ms p95** to the visible response in Android display capture. [Benchmark setup and detailed results](docs/xclipse-port.md#repeatable-performance-comparison)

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

## License and credits

Andromarchy is licensed under the GPL-3.0. It builds on the original Andromarchy, lfdevs’s Android graphics work,
Omarchy, Hyprland, Arch Linux ARM, Mesa, Squeekboard, hyprgrass, PipeWire, Flatpak, and fakechroot.
[License](LICENSE) · [anland-termux](https://github.com/lfdevs/anland-termux) · [Omarchy](https://github.com/omacom/omarchy)
