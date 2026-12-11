# Galaxy Tab S10 FE port

The test device is an SM-X520 (Exynos 1580, firmware identifier `s5e8855`) running Android 16 on ARM64 with 4 KiB pages and SELinux enforcing. ADB reported secondary user 10 as active. Test installs, launches, and app files are scoped to user 10. The app must resolve private data and sockets from its Android context, including on secondary users where `/data/data` is unsuitable as a configured path.

## Device and graphics findings

- SurfaceFlinger reports Samsung ANGLE, OpenGL ES 3.2, and Xclipse 540 on Vulkan 1.3.279. This is a system process result. Validate EGL extensions and rendering separately in the APK.
- The Android Vulkan loader exposes `VK_KHR_android_surface`. The Vulkan device exposes `VK_ANDROID_external_memory_android_hardware_buffer`, `VK_KHR_external_memory_fd`, `VK_KHR_external_semaphore_fd`, `VK_EXT_external_memory_dma_buf`, `VK_EXT_image_drm_format_modifier`, and `VK_EXT_physical_device_drm`. These capabilities still need allocation, rendering and synchronization tests in the app.
- `renderD128` belongs to Samsung `sgpu`. `renderD129` belongs to `exynos-drm`. Both carry the `gpu_device` SELinux label. Node presence does not establish app access or a compatible Mesa kernel interface. The tablet has DMA heaps and no KGSL or Mali node.

## On-device probes

- The v1.0.1 release rootfs passed its published SHA-256 check, then was extracted into the app's private files for user 10. `liblotfixrun.so` under `run-as` executed ARM64 Arch programs with UID 1010365. Git 2.56.0 initialized, wrote and committed to a temporary guest repository. The stock Mesa fork reported llvmpipe with `MESA_LOADER_DRIVER_OVERRIDE=swrast` and `LIBGL_KOPPER_DISABLE=1`.
- The initial Bionic EGL probe ran under the same app UID (SELinux `runas_app`). It opened both render nodes and received permission denied on the system DMA heap. Its GLES 3.2 context used Samsung ANGLE and rendered the expected pixels into an AHardwareBuffer.
- The [cross-process EGL probe](../probes/android-egl.c) passed under Android user 10 on the Galaxy Tab S10 FE. The producer rendered to an AHardwareBuffer and sent the handle and a native fence over a Unix socket. The receiver imported the same buffer into its own EGL context, queued a GPU wait on the fence, and read back the expected RGBA bytes `255 0 255 255`. The readback verifies the handoff.
- The debug APK Surface probe passed on user 10. The Activity spawned a separate producer that rendered a green and magenta pattern with Samsung ANGLE on Xclipse 540. The producer first drew into a private RGBA8 texture and used a GLES framebuffer blit to copy it into the AHardwareBuffer. The Activity received the AHardwareBuffer and its acquire fence over a Unix socket, submitted both directly to SurfaceFlinger, and received a signalled present fence. The test uses one frame with no CPU readback or per-pixel copy in the presentation path. Hyprland integration, buffer reuse across frames, and performance still need validation.

Compile the probe with the NDK's `aarch64-linux-android30-clang` and link `-lEGL -lGLESv3 -landroid -llog`. Run the binary from the private files of the debuggable APK using `run-as andro.marchy --user 10`. Read the `AndromarchyGpuProbe` logcat tag for results.

To repeat the presentation test, install a debug APK on user 10 and unlock that user. Copy the standalone probe into the app's private files as `files/gpu-buffer-probe` and make it executable before starting the Activity.

```sh
adb shell -T 'run-as andro.marchy --user 10 sh -c "cat > files/gpu-buffer-probe && chmod 700 files/gpu-buffer-probe"' < ./gpu-buffer-probe
adb shell am start -W --user 10 -n andro.marchy/.GpuSurfaceProbeActivity
adb logcat -s AndromarchyGpuProbe
```

Check the two-color test window and a signalled present fence in the log.

The optional VirGL mode sends a real VirGL clear command, obtains its renderer-owned GLES texture, and blits that texture into the Android hardware buffer. On the Tab S10 FE, the receiving GL context read the expected magenta pixel under Android user 10. The Surface Activity also displayed the magenta image and received a signalled present fence on that device. This probe supplies a synthetic command stream.

Build the VirGL mode by defining `ANDROMARCHY_VIRGL_PROBE`, adding the matching virglrenderer 1.3.0 source headers in `src/` and the generated `virgl-version.h` to the include path, and linking `-lvirglrenderer -lepoxy` from the Android VirGL bundle. Use `LD_LIBRARY_PATH` containing the installed app's native library directory for the standalone test. For the Surface Activity, link the probe with an explicit runpath to that directory so its child process can load the same libraries.

Stock Mesa in the Arch guest forwarded a `GL_KHR_debug` marker to Android VirGL on the Tab S10 FE. With the renderer [frame marker patch](../patches/virglrenderer/0001-identify-marked-compositor-target.patch) applied after the pinned Termux patches, the Android renderer identified the marked guest test framebuffer and its color texture at 64×64. The [Hyprland marker patch](../patches/hyprland/0008-mark-virgl-output-frames.patch) emits the same marker immediately after the final desktop draw when `ANDROMARCHY_VIRGL_FRAME_MARKER` is set.

The [frame export patch](../patches/virglrenderer/0002-send-marked-frames-to-android.patch) uses the active host framebuffer as the source of a GPU blit into an AHardwareBuffer, then sends the buffer and fence together. Apply it after the renderer marker patch and copy the [Android exporter sources](../native/virgl/) into virglrenderer's `src/vrend/` before building. Start the renderer with `ANDROMARCHY_VIRGL_FRAME_MARKER=1` and set `ANDROMARCHY_VIRGL_FRAME_SOCKET` to the app-private destination socket.

On a Linux x86-64 build host with Meson, Ninja, pkg-config and PyYAML, [build-virgl-frame-export.sh](../build/build-virgl-frame-export.sh) prepares an APK-compatible bundle. Its first argument is the VirGL 1.3.0 source tree prepared with the pinned Termux Android patches, libepoxy 1.5.10 in `libepoxy/`, and the recipe's `COPYING-gl4es` in the root. Pass the Android NDK as the second argument and the output bundle directory as the third. Use that bundle with `-PandromarchyVirglBundle` for an experimental APK. This build enables GLES VirGL and omits Venus.

On the Tab S10 FE, an Arch guest EGL client cleared a real VirGL framebuffer and sent the marker using the system Mesa. The patched Android renderer sent the resulting 64×64 buffer, and a separate Android EGL process using `gpu-buffer-probe --receive-frame SOCKET` imported it and verified RGBA `255 0 255 255` after waiting on the fence. The debug Activity also accepts an external frame with `--ez external_frame true`, using the app-private `files/gpu-frame-probe.sock`. This debug Activity tests a single frame.

For a compositor experiment, use a debug APK with the frame-export renderer and Hyprland built with the frame marker patch. Create the private flag file `files/run/debug-virgl-frames` with `run-as` before starting a fresh session on a device that uses software presentation by default. The debug session tries VirGL for Hyprland, and if it exits, starts the regular software compositor. This setting keeps the ordinary display path attached during frame export, so it cannot be used to measure the latency of a readback-free desktop yet.

Create `files/run/debug-virgl-capture` before opening the app to capture one GPU frame on the main desktop Surface. The debug build consumes the flag when the Surface is created. On the Tab S10 FE, a marked Hyprland build rendered a 1440×900 frame through VirGL, the Android renderer exported it, and SurfaceFlinger signalled the presentation fence. The captured frame remains above the regular desktop until the Surface closes. This test confirms a compositor frame reaches the Android display. It does not measure continuous presentation, input latency, or the cost of framebuffer readback.

The compositor keeps VirGL scoped to its own rendering. Hyprland's normal app launcher restores llvmpipe for child processes, while `andromarchy-virgl` remains available for explicit per-app use. The Tab S10 FE produced a fresh Omarchy desktop-ready marker and a signalled 1440×900 present fence together after this change.

Use `files/run/debug-virgl-stream` for continuous presentation and `files/run/debug-virgl-direct` to pause the CPU copies after the first signalled present fence. The receiver keeps one SurfaceControl layer. On Android 16 it returns release fences so the exporter can safely reuse its three hardware buffers.

Build with `-PandromarchyVirglDesktop=true`, a frame-export bundle, and a guest graphics overlay built with the Hyprland patches to try automatic selection on Android 16. **Force software rendering** and an accessible KGSL device take priority. On the Tab S10 FE in Android user 10, the desktop selected VirGL without debug flags and stayed accelerated through idle. Removing the export socket during a Wayland animation left Hyprland running. Its shared-memory frame commits let the app detect the stalled GPU stream, retire the GPU layer, and resume CPU readback and Android software copies.

## Qualcomm dependencies

The native launcher and legacy Termux scripts force KGSL, Freedreno or Zink over Turnip. The APK's display consumer uses private Android window functions and extracts the first gralloc FD as linear RGBA with no offset. Aquamarine imports those FDs, and Hyprland forces DMA-BUF support and synthetic DRM feedback. XWayland has KGSL glamor/DRI3 patches. Mesa is built from the pinned Android-container fork with Freedreno, Zink, VirGL and llvmpipe. Chromium has a KGSL render-node override and ioctl shim. Flatpak injects a KGSL Mesa and Turnip ICD. MediaCodec's termux-va bridge receives a KGSL allocator selection. Package protection and the session self-test reflect those choices.

## Implementation and verification order

1. Build a debuggable APK and use the published v1.0.1 rootfs to verify the existing fakechroot loader on user 10 independently of display. Check UID, files, executable children, Git and the JavaScript runtime. Inspect Android logs for process kills under the stock policy.
2. Select the software backend when the app cannot open KGSL. Keep Freedreno and the existing Turnip/Zink option for KGSL. Make the APK and guest agree on the output type. Keep the display daemon and its existing input, audio, clipboard, resize and pacing channels.
3. Present software frames through sealed memfd buffers and public NativeWindow APIs. Use Mesa llvmpipe with surfaceless EGL, a regular framebuffer and CPU readback. Advertise Wayland shared-memory client buffers and use XWayland without glamor. Keep the APK and software-capable rootfs paired.
4. Boot the rebuilt userspace on the tablet. Verify a desktop frame, terminal launch, keyboard, pointer, touch, clipboard, rotation and reconnect, then run Git and a coding-agent CLI. Check for process deaths and repeat a cold launch. Verify the APK remains absent for user 0.
5. Probe public Android EGL/GLES and AHardwareBuffer in the app context. Try a minimal VirGL renderer over Android EGL with guest Mesa virpipe. Keep accelerated application rendering and compositor presentation as separate milestones. Investigate Zink only after proving a usable Vulkan ICD across the glibc/Bionic boundary, including memory sharing and fences. Keep llvmpipe selectable even if acceleration works.

## Reference implementations

- [android-glibc-samsung-exynos](https://github.com/mshzhb/android-glibc-samsung-exynos) documents a Mobox/Termux:X11 deployment and distributes a backup via an external download. The public repository has no visible license or driver source and documents global process-policy changes. Treat it as evidence of a different X11/DRI3 setup.
- [Mali-gpu-bridge](https://github.com/andrewkozzz-cloud/Mali-gpu-bridge) is an MIT-licensed recipe for virglrenderer over Android GLES/ANGLE with a socket to Mesa virpipe in proot. Its reported test uses Mali-G57 on Unisoc, Termux:X11 and XFCE. The service topology is relevant. Its fence behavior and Wayland compatibility need separate tests.
- [mesa-unified-drivers](https://github.com/JimVulkan/mesa-unified-drivers) is an MIT-licensed Mesa fork with Android ARM64 RADV and RadeonSI ports for Xclipse 920 and 530. Its documentation excludes other Xclipse models. The NDK-built Android drivers and their Samsung kernel interface would both need verification for Xclipse 540 and a glibc consumer.
- [android-on-linux](https://github.com/Meapri/android-on-linux) is MIT-licensed and provides a native ARM64 glibc runtime and in-app Wayland compositor. Its documented legacy GPU path uses a GLES command ring and AHardwareBuffer, with GPU evidence on Mali-G615. Use the public-API boundary as a reference while retaining Andromarchy's fakechroot and Hyprland.


## Software desktop milestone

The patched APK and rootfs booted Hyprland and Quickshell on the physical tablet in Android user 0. The tablet displayed the Omarchy desktop at 2304×1440 using llvmpipe. The software consumer keeps one shared frame buffer and waits for readback before posting it through a public Android NativeWindow. One UI reports callbacks at the current surface size after format changes. The APK specifies RGBA on the holder and preserves the consumer on redundant software callbacks.

Users with working KGSL keep the existing display transport by default. The Android app's connection settings have a software override that takes effect when the app process restarts. A working software session requires a matching guest build with the patched Hyprland and Aquamarine. Build the guest components with `build/build-hyprland.sh`, include them in the archive with `build/build-rootfs.sh`, and build the APK from this checkout. The installer accepts a local archive named `lotfix-rootfs.tar.gz` in the app's private files or app-specific external directory. The upstream v1.0.1 archive alone has the old compositor.

The APK includes the guest updater and command compatibility fixes. It applies them when it first starts each guest and when the bundled files change. User settings remain in the guest. To embed rebuilt graphics files, pass `-PandromarchyGuestGraphics=/path/to/staged-rootfs` to Gradle. The 4.6 build uses `usr/bin/Hyprland`, `usr/bin/hyprctl`, `usr/lib/libaquamarine.so.0.16.0`, and `usr/lib/hyprland-plugins/libhyprgrass.so` from the matching guest build. For online setup, use `-PandromarchyRootfsUrl=https://…/lotfix-rootfs.tar.gz` to point the APK at the paired archive. Use `ANDROMARCHY_SIGNING` with the release signing configuration when building an APK for distribution.

The fakechroot launcher and EGL probe initially ran under user 10. After USB transport instability during user switches, the first desktop and input tests ran under user 0 at the owner's request. The 1.0.2 in-place APK upgrade was later verified under user 10, including the bundled file checksums, the visible 1440×900 desktop, llvmpipe, Git, and `omarchy update --check`.

### Official Omarchy 4.5.0 ISO experiment

The official `omarchy-4.5.0-aarch64.iso` booted as an Andromarchy guest on Android user 10. Its `arch/aarch64/omarchy-root.img.zst` contains a Btrfs image. Btrfs-progs 7.3 restored subvolume 256 without mounting it. The test started from that installed package database, including `omarchy 4.5.0-3` and `omarchy-settings 4.5.0-3`.

The test used a separate `andro.marchy.iso` debug APK. The guest used its own glibc with Andromarchy's syscall patch, the fakechroot runtime, the patched compositor, and Andromarchy's startup helpers and desktop configuration overrides. It kept the ISO's Mesa and Quickshell. The Android copy omitted the Linux boot files, kernel modules, and firmware. The optional settings notification was turned off in the test app after permission prompts interrupted display delivery.

Foot accepted keyboard input, touch changed workspaces, and Git created a local commit. At 1152×720 the ISO guest presented 49.9 FPS in a single Wayland benchmark, compared with 48.4 FPS for the existing guest in the same workload. The package update preview passed after holding the patched Hyprland and Aquamarine packages. The preview proposed 260 packages. A full update on the ISO-based guest is still unverified.


## Wi-Fi ADB verification

On Android user 0, a touchscreen tap switched Omarchy workspaces, and Android key events typed into Foot created a file in Arch. A temporary Android `uinput` mouse sent relative movement through the standard input pipeline and moved the Hyprland cursor. XWayland GLX initialized with llvmpipe on `:0`. The ARM64 Codex CLI ran and reported version 0.172.0. The static executable needed app-private host paths for `HOME` and `TMPDIR` to create its helper aliases. An authenticated coding session remains untested.

## Optional VirGL for Linux applications

`build/prepare-virgl-android.sh` fetches and verifies the pinned ARM64 Bionic Termux package. Use the printed `-PandromarchyVirglBundle=…` option when building the APK. The bundle includes upstream license notices and links to the source recipe. On devices using shared-memory presentation, the app starts the packaged server in its own sandbox with a private Unix socket. The **Force software rendering** setting disables the server on restart.

In the guest, run `andromarchy-virgl PROGRAM [ARGS...]` to opt in. The app-only VirGL bundle uses llvmpipe for the desktop compositor. Use the regular application launcher for software rendering.

On the Tab S10 FE the guest reported `virgl (ANGLE ((Samsung Xclipse 540) on Vulkan 1.3.279))` and OpenGL ES 3.1. A glibc GLES program cleared an EGL pbuffer to magenta and read back RGBA 255, 0, 255, 255. A separate SDL Wayland client displayed the same color and completed 180 buffer swaps against the packaged server. Guest Vulkan acceleration remains unverified.

## Desktop frame rate

Measured on the physical Tab S10 FE under Android user 0 with the same animated 960×540 SDL Wayland client. The client requested swap interval 1. Its first three seconds were warm-up. Over the next eight seconds, ADB sampled the SurfaceFlinger latency history for the Andromarchy SurfaceView. The table counts unique Android presentation timestamps within that interval.

| Compositor build | Output resolution | App renderer | Presented FPS | 95th-percentile frame interval |
| --- | --- | --- | ---: | ---: |
| Full repaint on every frame | 2304×1440 | llvmpipe | 11.5 | 88.6 ms |
| Full repaint on every frame | 2304×1440 | VirGL | 11.4 | 88.7 ms |
| Damage tracking with retained buffer | 2304×1440 | llvmpipe | 19.1–20.0 | 55.4–55.5 ms |
| Damage tracking with retained buffer | 2304×1440 | VirGL | 21.9 | 55.4 ms |
| Damage tracking with retained buffer | 1440×900 | llvmpipe | 30.4–39.8 | 33.3–33.5 ms |
| Damage tracking with retained buffer | 1440×900 | VirGL | 29.1–37.0 | 33.2–44.3 ms |

These earlier measurements include an experimental retained-buffer path. On user 10 it caused missing Foot windows and partially drawn borders, so Andromarchy 1.0.3 restored full repaints of the software output. In the same 960×540 workload, user 10 measured 23.9 FPS on 1.0.2 at 1440×900. The corrected build measured 19.9 FPS shortly after startup and 34.0 FPS on a repeat at 1440×900. At 1152×720 it measured 48.4 FPS with a 22.3 ms 95th-percentile frame interval. Both test terminals rendered visibly with full borders after the packaged fix.

In **Settings → Display → Display Resolution**, **Screen × 0.5** selects 1152×720 on the Tab S10 FE. **Screen × 0.625 (Performance)** selects 1440×900 for greater sharpness.

The [Wayland FPS probe](../probes/wayland-fps.c) prints client swaps per second and the monotonic start and end nanoseconds used to filter `dumpsys SurfaceFlinger --latency`. Use the second timestamp column for actual presents. Client swaps can outnumber Android presents. Fullscreen games and different window sizes can produce different results.

Experimental partial GL readback had little effect at native resolution. Starting Hyprland through VirGL reached 23.9 FPS with the llvmpipe test client, with a 110.7 ms 95th-percentile frame interval. The experiment was reverted because the frame pacing was less consistent. Hyprland still transfers frames through shared memory, and the Android consumer copies each full frame into its NativeWindow. A useful follow-up is to measure copying only changed regions into the Android surface or prototype a GPU compositor that presents Android hardware buffers directly.


A temporary timing build at 2304×1440 measured about 42–45 ms in Hyprland's draw and compositing calls and about 5 ms in GL readback after warm-up. Android spent about 3–4 ms locking, copying and posting each frame. Overlapping the Android post with the next draw produced no gain. Limiting llvmpipe to two, four or six workers also provided no improvement over Mesa's default for this workload. A prototype bypassing Hyprland's intermediate framebuffer improved one llvmpipe sample. The version that retained the necessary color-management checks did not repeat that gain.

### Repeatable performance comparison

Compare builds on the same tablet, at the same desktop resolution and refresh rate, with the same compositor and client renderers. Use the same guest background task if testing with concurrent load. Record the renderers, workload, and any thermal throttling. Repeat each run at least three times.

1. Copy `probes/wayland-fps.c` into the guest and build it with `cc wayland-fps.c -lSDL2 -lGLESv2 -o wayland-fps`. The old 960×540 animation is the default workload. The third argument sets the measured seconds after the three-second warm-up.
2. On the host, run `adb shell dumpsys SurfaceFlinger --list` and copy the full name of Andromarchy's active desktop layer. For a line such as `RequestedLayerState{Andromarchy VirGL stream#12345 parentId=12344}`, use `Andromarchy VirGL stream#12345`. Start `python3 probes/android-display-fps.py capture "$layer" presents.txt --seconds 30`.
3. In the guest, start `SDL_VIDEODRIVER=wayland ./wayland-fps 960 540 15 > probe.log`. On the host, run `python3 probes/android-display-fps.py report presents.txt probe.log` after copying the guest log back. It reports presented FPS and p95, p99 and worst frame interval inside the measured window. Capture must cover the full window. Repeat the sample if the layer is recreated or the desktop switches renderer. A layer that exposes no `--latency` history needs a display trace or external video to measure output.

#### Injected key to Android capture

Run this separately from the FPS measurement because recording the Android display adds work. Use a fresh, focused instance of `SDL_VIDEODRIVER=wayland ./wayland-fps 960 540 60` for each sample. Keep the same guest load, capture size, and display orientation across builds. The host needs a JDK, Android SDK Platform 36 and Build Tools 36.0.0, ADB, Python, and FFmpeg.

```sh
work=$(mktemp -d)
sdk=${ANDROID_SDK_ROOT:-$ANDROID_HOME}
javac --release 8 -classpath "$sdk/platforms/android-36/android.jar" \
  -d "$work" probes/AndromarchyInjectSpace.java
"$sdk/build-tools/36.0.0/d8" --min-api 30 --lib "$sdk/platforms/android-36/android.jar" \
  --output "$work/andromarchy-inject.zip" "$work/AndromarchyInjectSpace.class"
adb push "$work/andromarchy-inject.zip" /data/local/tmp/andromarchy-inject.zip
adb shell '
  screenrecord --size 640x360 --time-limit 24 /data/local/tmp/andromarchy-latency.mp4 &
  recorder=$!
  sleep 3
  CLASSPATH=/data/local/tmp/andromarchy-inject.zip app_process /system/bin AndromarchyInjectSpace 20 950
  wait "$recorder"
' > "$work/actions.txt"
adb pull /data/local/tmp/andromarchy-latency.mp4 "$work/capture.mp4"
python3 probes/android-input-latency.py "$work/capture.mp4" "$work/actions.txt"
```

The injector timestamps each keydown immediately before sending it to Android. The report matches the probe's color changes to the video's embedded Android elapsed-realtime timestamps and counts responses detected within 500 ms. Compare the median, p95, and number of matched actions. This measures the time through Android's virtual display capture. It excludes physical key actuation and panel scanout. [Android screenrecord metadata format](https://android.googlesource.com/platform/frameworks/av/+/refs/heads/main/cmds/screenrecord/screenrecord.cpp#460)

For touch-to-visible-response latency, run the same probe with a 60-second measurement window and keep the background load running. Film the screen and your fingertip from the side at 120 FPS or faster. Tap inside the focused probe window at least 20 times, leaving about a second between taps. The window alternates between red and green and continues animating its blue component. For each tap, count the recorded frames from first contact to the first visible color change at the same spot in the window. Multiply the count by 1000 and divide by the camera's recording FPS. At 240 FPS each frame is about 4.2 ms. Report the median and p95 in milliseconds and count taps with no visible response. The optional `guest_reaction` lines time delivery to the guest probe through return from its EGL swap and can help isolate delay inside the guest.

### Direct VirGL presentation results

The Tab S10 FE ran both builds on Android user 10 at 1440×900 in Performance mode. Hyprland used direct VirGL presentation, and the 960×540 Wayland client used llvmpipe. During the FPS samples the display ran at 90 Hz. The concurrent load added two guest `sha256sum /dev/zero` processes. The table compares one 15-second baseline FPS sample with two 15-second samples of the final build after session startup. The latency run used the animated client by itself and captured all 20 color changes per build.

| Metric | 1.1.4 baseline | Optimized VirGL |
| --- | ---: | ---: |
| Presented FPS, animation and CPU load | 45.13 | 89.89–89.92 |
| p95 frame interval under CPU load | 22.37 ms | 11.18–11.21 ms |
| p99 frame interval under CPU load | 22.56 ms | 11.45–11.46 ms |
| Maximum frame interval under CPU load | 33.30 ms | 22.22–22.32 ms |
| Median injected key to visible capture | 71.59 ms | 35.85 ms |
| p95 injected key to visible capture | 83.40 ms | 41.21 ms |

A separate loaded run immediately after starting the optimized session averaged 70.45 FPS and included a 254.71 ms frame gap. Presentation returned to about 90 FPS during the same run.

After the first frame presents, the optimized build submits the next frame when SurfaceControl commits the preceding frame. It allows up to two pending presentations. The VirGL exporter reuses EGL imports for its three RGBA buffers and retains the GPU blit and acquire/release fences. The resolution and pixel format are the same in both builds. The latency measurements include Android virtual display capture. Physical touch and panel scanout were outside this test.

## Official ISO installer

A fresh guest can bootstrap from the official Omarchy 4.6.1 ARM64 ISO. The app resolves the latest stable Omarchy release, fetches the published SHA-256, and checks the entire file before restoring it. Libarchive extracts `omarchy-root.sfs`, and `unsquashfs` extracts the Btrfs image before Btrfs-progs restores subvolume 256 under the Android app UID. Setup prepares a new Linux home, password hash, Git identity, timezone and keyboard layouts before activating the guest. [Omarchy ISO build and release layout](https://github.com/omacom/omarchy-iso)

Build the installer bundle from a guest tree produced with the existing rootfs builder and the graphics tree containing the patched Hyprland, Aquamarine and hyprgrass builds. The 4.6.1 ISO includes Hyprland `0.57.2-12.1` and Aquamarine `0.16.0-1.4`. Build against the ARM64 ISO's libraries so Omarchy's 4.6 title-bar plugin and the rebuilt compositor agree on the ABI.

```sh
build/prepare-iso-installer.sh /path/to/guest-rootfs /path/to/patched-graphics "$PWD/out/iso-bundle"
cd apk
./gradlew assembleDebug \
  -PandromarchyIsoBundle="$PWD/../out/iso-bundle" \
  -PandromarchyGuestGraphics=/path/to/patched-graphics
```

Add `-PandromarchyIsolatedInstall` for a debug APK with package ID `andro.marchy.setup`. Existing Snapdragon installations and builds without an ISO bundle keep using the prebuilt Andromarchy guest. The ISO bundle validates the upstream compositor package versions before applying the Android builds. If Omarchy ships an ISO with a new compositor ABI, rebuild the patch payload and update `build/iso/guest-abi` before testing it.

The cache stays in the app's private files and survives app updates. **Settings → Omarchy ISO** shows its size and offers a release check and cache deletion. Android removes private files when the app is uninstalled or its storage is cleared.

After bootstrap, `omarchy update` uses the ISO's stable Omarchy and Arch Linux ARM repository templates. The app holds the patched compositor and its ABI dependencies. Package hooks and session startup restore the compatibility scripts and patched glibc. The guest uses the Android app UID, and `sudo` uses fakeroot. The setup password belongs to the guest account.

The verified 4.6.0 ARM64 ISO restored into the isolated app on Android user 10 of the Galaxy Tab S10 FE. The tablet booted the Omarchy desktop, loaded both the packaged title bars and rebuilt hyprgrass, and opened Foot from the dock. A cold launch switched to direct VirGL presentation and paused CPU readback. Rotating the display from 2304×1440 to 1440×2304 and back resized the compositor and its exported frames. Hyprland reported that FP16 buffers were unavailable on the VirGL path. The tested output used 8-bit sRGB.

The 4.6.1 ARM64 ISO changes the Hyprland and Aquamarine package revisions, so the Andromarchy 1.1.6 installer rejects it after restore. With the updated package checks and rebuilt Aquamarine, a clean install booted on the same tablet and loaded both title bars and hyprgrass. A cold launch presented 2304×1440 VirGL frames with CPU readback paused.

The extraction bundle uses pinned Alpine ARM64 packages. The package list and hashes are in [alpine-arm64.sha256](../build/iso/alpine-arm64.sha256). [Alpine package recipes and source references](https://gitlab.alpinelinux.org/alpine/aports)

On Android user 10 of the Tab S10 FE, the APK downloaded and verified the official 4.5.0 ISO. The transfer resumed after both an app restart and an APK upgrade. A retry reused the completed ISO, and the guest booted Hyprland with the selected account, timezone and Git identity. Omarchy's updater completed an 18-package upgrade. Reinstalling the signed Omarchy package triggered the repair hook and preserved the user's configuration. The ISO settings were also tested with a disposable cache entry.

## Portable GPU release build

Prepare the [ISO installer bundle](#official-iso-installer), build the guest graphics overlay with all the Hyprland and Aquamarine patches, and build the frame-export bundle with [build-virgl-frame-export.sh](../build/build-virgl-frame-export.sh). Set `ANDROMARCHY_SIGNING` to a local properties file with `storePath`, `storePassword`, `keyAlias` and `keyPassword`. Reuse the signing key from the installed APK to allow in-place upgrades.

From the `apk/` directory, run the release build with absolute paths to the three bundles.

```sh
./gradlew assembleRelease \
  -PandromarchyIsoBundle=/path/to/iso-bundle \
  -PandromarchyGuestGraphics=/path/to/patched-graphics \
  -PandromarchyVirglBundle=/path/to/virgl-frame-export \
  -PandromarchyVirglDesktop=true
```

Gradle writes the signed APK to `apk/build/outputs/apk/release/Andromarchy-release.apk`.

The signed 1.1.4 release candidate upgraded the existing 1.1.3 installation in place on Android user 10 of the Tab S10 FE. The existing Omarchy desktop appeared and Android confirmed VirGL presentations with the software copy paused.

On the Android Studio API 37 x86-64 virtual device, the APK installed in a secondary user and the Arch shell and Git ran through Android's ARM64 translation layer. The rebuilt VirGL server loaded its APK libraries and opened its socket. The full Omarchy configuration still failed during Hyprland startup under translation, so desktop and GPU validation comes from the physical ARM64 tablet.
