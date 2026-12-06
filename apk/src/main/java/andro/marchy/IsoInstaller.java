package andro.marchy;

import android.content.Context;
import android.content.res.AssetManager;
import android.system.ErrnoException;
import android.system.Os;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.FileVisitResult;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.SimpleFileVisitor;
import java.nio.file.StandardCopyOption;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.TimeZone;

final class IsoInstaller {
    private static final String TOOLS = "iso-tools/";
    private static final String ARCHIVE = "arch/aarch64/omarchy-root.sfs";
    private static final String ROOT_IMAGE = "omarchy-root.img";
    private static final String RELEASE_INFO = "opt/lotfix/omarchy-iso";
    private static final String ACCOUNT = "opt/lotfix/account";
    private static final long IMAGE_MAX_BYTES = 12L << 30;
    private static final String[] SKIPPED = {"boot", "usr/lib/modules", "usr/lib/firmware"};

    record Setup(String username, String password, String name, String email, String zone, String layouts) {
        Setup {
            if (!username.matches("[a-z_][a-z0-9_-]{0,30}") || username.equals("root"))
                throw new IllegalArgumentException("Use a Linux username starting with a lowercase letter or underscore.");
            if (password.isEmpty() || password.length() > 128 || password.matches("(?s).*[\\r\\n\\x00].*"))
                throw new IllegalArgumentException("Enter a password of 1–128 characters without line breaks.");
            if (name.trim().isEmpty() || name.length() > 100 || name.matches("(?s).*[\\r\\n\\x00].*"))
                throw new IllegalArgumentException("Enter your full name on one line.");
            if (email.length() > 254 || !email.matches("[^\\s@]+@[^\\s@]+\\.[^\\s@]+"))
                throw new IllegalArgumentException("Enter a valid Git email address.");
            if (!zone.equals("UTC") && (!zone.contains("/") || !List.of(TimeZone.getAvailableIDs()).contains(zone)))
                throw new IllegalArgumentException("Choose a timezone from the list.");
            if (!layouts.matches("[a-z]{2,3}(?:,[a-z]{2,3})*") || layouts.length() > 100)
                throw new IllegalArgumentException("Choose at least one keyboard layout.");
        }

        String config() {
            return "KB_LAYOUTS=" + quote(layouts) + "\nFULL_NAME=" + quote(name) + "\nEMAIL=" + quote(email) + "\n";
        }
    }

    static String installedRelease(Context context) {
        return installedImage(context).split(" ", 2)[0];
    }

    static String installedImage(Context context) {
        Path file = SessionService.rootfs(context).toPath().resolve(RELEASE_INFO);
        try {
            return new String(Files.readAllBytes(file), StandardCharsets.UTF_8).trim();
        } catch (IOException e) {
            return "";
        }
    }

    static String timezone(Context context) {
        Path root = SessionService.rootfs(context).toPath();
        try {
            Path localtime = root.resolve("etc/localtime");
            Path zoneinfo = root.resolve("usr/share/zoneinfo");
            Path zone = localtime.getParent().resolve(Files.readSymbolicLink(localtime)).normalize();
            if (zone.startsWith(zoneinfo))
                return zoneinfo.relativize(zone).toString();
        } catch (IOException ignored) {}
        return TimeZone.getDefault().getID();
    }

    static void clearStaging(Context context) throws IOException {
        Path files = context.getFilesDir().toPath();
        deleteTree(files.resolve("rootfs.partial"));
        Files.deleteIfExists(files.resolve("iso-install/root.sfs"));
        deleteTree(files.resolve("iso-install/image"));
    }

    static void install(Context context, OmarchyIso.Release release, File iso, Setup setup,
                        OmarchyIso.Progress progress) throws IOException, InterruptedException {
        File files = context.getFilesDir();
        Path root = SessionService.rootfs(context).toPath();
        Path stage = files.getCanonicalFile().toPath().resolve("rootfs.partial");
        Path work = files.toPath().resolve("iso-install");
        Files.createDirectories(work);
        File log = work.resolve("install.log").toFile();
        Files.deleteIfExists(log.toPath());
        Path tools = work.resolve("tools");
        copyTools(context.getAssets(), tools);
        Path squashfs = work.resolve("root.sfs");
        Path imageDir = work.resolve("image");
        Path image = imageDir.resolve(ROOT_IMAGE);
        Files.createDirectory(stage);

        String nativeDir = context.getApplicationInfo().nativeLibraryDir;
        String musl = nativeDir + "/libiso-musl.so";
        try {
            progress.report(-1, "Reading the Omarchy system archive", false);
            ProcessBuilder unpack = command(log, musl, "--library-path", tools.toString(),
                    tools.resolve("bsdtar").toString(), "-xOf", iso.getAbsolutePath(), ARCHIVE);
            requireSuccess(unpack.redirectOutput(squashfs.toFile()).start(), "Reading the Omarchy archive", log);

            progress.report(-1, "Unpacking the Omarchy system image", false);
            ProcessBuilder extract = command(log, musl, "--library-path", tools.toString(),
                    tools.resolve("unsquashfs").toString(), "-no-progress", "-no-xattrs", "-processors", "4",
                    "-d", imageDir.toString(), squashfs.toString(), ROOT_IMAGE);
            requireSuccess(extract.redirectOutput(ProcessBuilder.Redirect.appendTo(log)).start(),
                    "Unpacking the Omarchy image", log);
            Files.delete(squashfs);
            if (!Files.isRegularFile(image, LinkOption.NOFOLLOW_LINKS) || Files.size(image) > IMAGE_MAX_BYTES)
                throw new IOException("The Btrfs image is missing or larger than this APK supports");

            progress.report(-1, "Restoring the Linux filesystem", false);
            ProcessBuilder restore = command(log, musl, "--library-path", tools.toString(),
                    tools.resolve("btrfs").toString(), "restore", "-o", "-m", "-S", "-r", "256",
                    image.toString(), stage.toString());
            restore.environment().put("LD_PRELOAD", nativeDir + "/libiso-owner.so");
            requireSuccess(restore.redirectOutput(ProcessBuilder.Redirect.appendTo(log)).start(),
                    "Restoring the Linux filesystem", log);
        } finally {
            Files.deleteIfExists(squashfs);
            deleteTree(imageDir);
        }

        progress.report(-1, "Configuring Linux and applying Android compatibility fixes", false);
        normalizeTree(stage);
        for (String path : SKIPPED)
            deleteTree(stage.resolve(path));
        String mismatch = graphicsMismatch(context.getAssets(), stage);
        if (mismatch != null)
            throw new IOException("This ISO has a different " + mismatch
                    + " package. It needs updated Andromarchy graphics patches before it can boot.");
        Path home = stage.resolve("root");
        Path config = home.resolve(".config");
        Files.createDirectories(config);
        // Use the ISO's user defaults before layering in the Android display and input configuration.
        copyDefaults(stage.resolve("usr/share/omarchy/config"), config);
        try (InputStream input = context.getAssets().open(TOOLS + "guest-runtime.tar")) {
            TarExtractor.extract(input, stage.toFile(), null);
        }
        Files.createDirectories(stage.resolve("opt/lotfix"));
        writeText(stage.resolve(RELEASE_INFO), release.version() + " " + release.sha256() + "\n");
        ensureGlibc(stage);
        Path run = work.resolve("run");
        Files.createDirectories(run);
        String launcher = nativeDir + "/liblotfixrun.so";
        Map<String, String> environment = new HashMap<>(System.getenv());
        environment.put("ARCH_ROOTFS", stage.toString());
        environment.put("ARCH_GPU", "software");
        environment.put("XDG_RUNTIME_DIR", run.toString());
        environment.put("ARCH_EXCLUDE_EXTRA", run.toString());
        environment.put("ANDROMARCHY_UID", Integer.toString(android.os.Process.myUid()));
        environment.put("ANDROMARCHY_GID", Integer.toString(android.os.Process.myUid()));
        environment.put("TZ", setup.zone());
        environment.put("LANG", SessionService.androidLocale(context));
        environment.put("OMARCHY_PATH", "/usr/share/omarchy");
        GuestFixes.installAssets(context, stage);
        String hash = passwordHash(launcher, environment, setup.password(), log);
        setupAccount(stage, setup, hash);

        ProcessBuilder configure = command(log, launcher, "/opt/lotfix/install-iso-guest");
        configure.environment().clear();
        configure.environment().putAll(environment);
        requireSuccess(configure.redirectOutput(ProcessBuilder.Redirect.appendTo(log)).start(),
                "Configuring the Omarchy guest", log);
        normalizeTree(stage);
        Files.move(stage, root, StandardCopyOption.ATOMIC_MOVE);
    }

    private static void requireSuccess(Process process, String stage, File log)
            throws IOException, InterruptedException {
        process.getOutputStream().close();
        int result = process.waitFor();
        if (result != 0)
            throw new IOException(stage + " failed (exit " + result + "). See " + log);
    }

    static String graphicsMismatch(AssetManager assets, Path root) throws IOException {
        try (InputStream input = assets.open(TOOLS + "guest-abi")) {
            String[] packages = OmarchyIso.readSmallText(input, 4096).trim().split("\n");
            for (String entry : packages) {
                String[] fields = entry.split(" ");
                if (!Files.isDirectory(root.resolve("var/lib/pacman/local/" + fields[0] + "-" + fields[1])))
                    return fields[0];
            }
        }
        return null;
    }

    private static void copyDefaults(Path source, Path target) throws IOException {
        Files.walkFileTree(source, new SimpleFileVisitor<>() {
            @Override
            public FileVisitResult preVisitDirectory(Path dir, BasicFileAttributes attrs) throws IOException {
                Files.createDirectories(target.resolve(source.relativize(dir)));
                return FileVisitResult.CONTINUE;
            }
            @Override
            public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
                Path destination = target.resolve(source.relativize(file));
                if (!Files.exists(destination, LinkOption.NOFOLLOW_LINKS))
                    Files.copy(file, destination, LinkOption.NOFOLLOW_LINKS, StandardCopyOption.COPY_ATTRIBUTES);
                return FileVisitResult.CONTINUE;
            }
        });
    }

    private static void normalizeTree(Path root) throws IOException {
        Files.walkFileTree(root, new SimpleFileVisitor<>() {
            @Override
            public FileVisitResult preVisitDirectory(Path dir, BasicFileAttributes attrs) throws IOException {
                ensureOwnerAccess(dir, true);
                return FileVisitResult.CONTINUE;
            }
            @Override
            public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
                if (attrs.isRegularFile())
                    ensureOwnerAccess(file, false);
                if (attrs.isSymbolicLink()) {
                    Path link = Files.readSymbolicLink(file);
                    Path parent = Paths.get("/").resolve(root.relativize(file.getParent()));
                    Path destination = link.startsWith(root)
                            ? Paths.get("/").resolve(root.relativize(link)).normalize()
                            : parent.resolve(link).normalize();
                    String path = destination.toString();
                    Path relative = path.equals("/dev") || path.startsWith("/dev/") ||
                            path.equals("/proc") || path.startsWith("/proc/") ||
                            path.equals("/sys") || path.startsWith("/sys/")
                            ? destination : parent.relativize(destination);
                    if (!link.equals(relative)) {
                        Files.delete(file);
                        Files.createSymbolicLink(file, relative.toString().isEmpty() ? Paths.get(".") : relative);
                    }
                }
                return FileVisitResult.CONTINUE;
            }
        });
    }

    private static String passwordHash(String launcher, Map<String, String> environment, String password, File log)
            throws IOException, InterruptedException {
        ProcessBuilder builder = command(log, launcher, "-c", "exec openssl passwd -6 -stdin");
        builder.environment().clear();
        builder.environment().putAll(environment);
        Process process = builder.start();
        try {
            try (OutputStream input = process.getOutputStream()) {
                input.write((password + "\n").getBytes(StandardCharsets.UTF_8));
            }
            String hash = OmarchyIso.readSmallText(process.getInputStream(), 512).trim();
            requireSuccess(process, "Setting the Linux account password", log);
            if (!hash.matches("\\$6\\$[^:\\r\\n]+"))
                throw new IOException("Invalid Linux password hash");
            return hash;
        } finally {
            process.destroy();
        }
    }

    private static void setupAccount(Path stage, Setup setup, String hash) throws IOException {
        int uid = android.os.Process.myUid();
        long today = System.currentTimeMillis() / 86400000L;
        for (String name : List.of("passwd", "group", "shadow")) {
            Path file = stage.resolve("etc").resolve(name);
            List<String> lines = Files.readAllLines(file);
            boolean collision = lines.stream().anyMatch(line -> line.startsWith(setup.username() + ":"));
            if (collision)
                throw new IOException("The name " + setup.username() + " is reserved by a Linux system account.");
            String entry = switch (name) {
                case "passwd" -> setup.username() + ":x:" + uid + ":" + uid + ":"
                        + setup.name().replace(':', ' ') + ":/home/" + setup.username() + ":/usr/bin/bash";
                case "group" -> setup.username() + ":x:" + uid + ":";
                default -> setup.username() + ":" + hash + ":" + today + ":0:99999:7:::";
            };
            writeText(file, String.join("\n", lines) + "\n" + entry + "\n");
            if (name.equals("shadow")) {
                try {
                    Os.chmod(file.toString(), 0600);
                } catch (ErrnoException e) {
                    throw new IOException("Could not protect the Linux password file", e);
                }
            }
        }
        Path zone = stage.resolve("usr/share/zoneinfo").resolve(setup.zone());
        if (!Files.isRegularFile(zone))
            throw new IOException("The selected timezone is missing from the ISO");
        Path localtime = stage.resolve("etc/localtime");
        Files.deleteIfExists(localtime);
        Files.createSymbolicLink(localtime, Paths.get("../usr/share/zoneinfo").resolve(setup.zone()));
        writeText(stage.resolve(ACCOUNT), setup.username() + "\n");
        Path config = stage.resolve("root/.config/andromarchy/setup.conf");
        Files.createDirectories(config.getParent());
        writeText(config, setup.config());
        Path home = Paths.get("home", setup.username());
        Files.createDirectories(stage.resolve(home.getParent()));
        Files.move(stage.resolve("root"), stage.resolve(home), StandardCopyOption.ATOMIC_MOVE);
        // Legacy Andromarchy integrations still look under /root.
        Files.createSymbolicLink(stage.resolve("root"), home);
    }

    /** The same AArch64 syscall substitutions as native/patch-glibc-syscalls.py. */
    static void ensureGlibc(Path root) throws IOException {
        Path destination = root.resolve("opt/lotfix/arch-glibc");
        Files.createDirectories(destination);
        for (String name : List.of("ld-linux-aarch64.so.1", "libc.so.6")) {
            ByteBuffer elf = ByteBuffer.wrap(Files.readAllBytes(root.resolve("usr/lib").resolve(name)))
                    .order(ByteOrder.LITTLE_ENDIAN);
            if (elf.getInt(0) != 0x464c457f || elf.getShort(18) != 183)
                throw new IOException("The Omarchy image does not contain an ARM64 " + name);
            for (int offset = 0; offset <= elf.limit() - 8; offset += 4) {
                int instruction = elf.getInt(offset);
                if ((instruction & 0xffe0001f) != 0xd2800008 && (instruction & 0xffe0001f) != 0x52800008)
                    continue;
                int syscall = (instruction >>> 5) & 0xffff;
                if (syscall != 99 && syscall != 293 && syscall != 435 && syscall != 439 &&
                        syscall != 151 && syscall != 152 && syscall != 452)
                    continue;
                for (int next = offset + 4; next <= Math.min(offset + 48, elf.limit() - 4); next += 4) {
                    int word = elf.getInt(next);
                    if (word == 0xd4000001) {
                        elf.putInt(next, 0x928004a0);
                        break;
                    }
                    int opcode = word & 0x7f800000;
                    if ((word & 0x1f) == 8 &&
                            (opcode == 0x52800000 || opcode == 0x12800000 || opcode == 0x72800000))
                        break;
                }
            }
            Path file = destination.resolve(name);
            if (Files.isRegularFile(file, LinkOption.NOFOLLOW_LINKS) &&
                    Arrays.equals(elf.array(), Files.readAllBytes(file)))
                continue;
            Path partial = Files.createTempFile(destination, name, ".tmp");
            try {
                Files.write(partial, elf.array());
                Os.chmod(partial.toString(), 0755);
                Files.move(partial, file, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            } catch (ErrnoException e) {
                throw new IOException("Could not make the patched glibc executable", e);
            } finally {
                Files.deleteIfExists(partial);
            }
        }
    }

    private static void copyTools(AssetManager assets, Path target) throws IOException {
        Files.createDirectories(target);
        for (String file : assets.list("iso-tools")) {
            if (!file.endsWith(".so") && !file.contains(".so.") &&
                    !List.of("btrfs", "bsdtar", "unsquashfs").contains(file))
                continue;
            try (InputStream input = assets.open(TOOLS + file)) {
                Files.copy(input, target.resolve(file), StandardCopyOption.REPLACE_EXISTING);
            }
        }
    }

    private static ProcessBuilder command(File log, String... args) {
        ProcessBuilder builder = new ProcessBuilder(args).redirectError(ProcessBuilder.Redirect.appendTo(log));
        builder.environment().remove("LD_PRELOAD");
        builder.environment().remove("LD_LIBRARY_PATH");
        return builder;
    }

    static void deleteTree(Path root) throws IOException {
        if (!Files.exists(root, LinkOption.NOFOLLOW_LINKS))
            return;
        Files.walkFileTree(root, new SimpleFileVisitor<>() {
            @Override
            public FileVisitResult preVisitDirectory(Path dir, BasicFileAttributes attrs) throws IOException {
                ensureOwnerAccess(dir, true);
                return FileVisitResult.CONTINUE;
            }
            @Override
            public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
                Files.delete(file);
                return FileVisitResult.CONTINUE;
            }
            @Override
            public FileVisitResult postVisitDirectory(Path dir, IOException error) throws IOException {
                if (error != null)
                    throw error;
                Files.delete(dir);
                return FileVisitResult.CONTINUE;
            }
        });
    }

    private static void ensureOwnerAccess(Path path, boolean directory) throws IOException {
        try {
            int mode = Os.stat(path.toString()).st_mode;
            int updated = (mode & 01777) | (directory ? 0700 : 0600);
            if ((mode & 07777) != updated)
                Os.chmod(path.toString(), updated);
        } catch (ErrnoException e) {
            throw new IOException("Could not set guest permissions for " + path, e);
        }
    }

    private static void writeText(Path path, String text) throws IOException {
        Files.write(path, text.getBytes(StandardCharsets.UTF_8));
    }

    private static String quote(String text) {
        return "'" + text.trim().replace("'", "'\\''") + "'";
    }
}
