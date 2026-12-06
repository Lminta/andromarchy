package andro.marchy;

import android.content.Context;
import android.content.res.AssetManager;
import android.system.ErrnoException;
import android.system.Os;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Arrays;
import java.util.Map;
import java.util.Set;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/** Installs the APK's guest fixes before the guest session can start. */
final class GuestFixes {
    private static final String ASSET_DIR = "guest-fixes/";
    private static final Set<String> GRAPHICS_FILES = Set.of("usr/bin/Hyprland", "usr/bin/hyprctl",
            "usr/lib/libaquamarine.so.0.16.0", "usr/lib/hyprland-plugins/libhyprgrass.so");

    static void apply(Context context, String launcher, Map<String, String> environment, File run) throws IOException {
        Path root = SessionService.rootfs(context).getCanonicalFile().toPath();
        Path stamp = root.resolve("opt/lotfix/.apk-guest-fixes");
        byte[] manifest = readManifest(context.getAssets());
        boolean changed = !Files.isRegularFile(stamp) || !Arrays.equals(manifest, Files.readAllBytes(stamp));
        boolean iso = !IsoInstaller.installedRelease(context).isEmpty();
        if (changed || iso) {
            boolean graphicsMatch = !BuildConfig.ISO_INSTALLER || IsoInstaller.graphicsMismatch(context.getAssets(), root) == null;
            installAssets(context.getAssets(), root, manifest, !changed, graphicsMatch);
        }
        if (!changed && !iso)
            return;

        File log = new File(run, "guest-fixes.log");
        String repair = "/usr/local/bin/omarchy-android-patches && /opt/lotfix/install-command-shims";
        if (changed)
            repair += " && /usr/local/bin/andromarchy-protect save -q";
        else
            repair = "/usr/local/bin/andromarchy-protect check && " + repair;
        ProcessBuilder builder = new ProcessBuilder(launcher, "-c", repair);
        builder.environment().clear();
        builder.environment().putAll(environment);
        Process setup = builder.redirectErrorStream(true).redirectOutput(log).start();
        try {
            if (setup.waitFor() != 0)
                throw new IOException("Guest compatibility setup failed. See " + log);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            throw new IOException("Guest compatibility setup interrupted", e);
        }

        if (changed) {
            Path partialStamp = Files.createTempFile(stamp.getParent(), ".guest-fixes-", ".tmp");
            try {
                Files.write(partialStamp, manifest);
                Files.move(partialStamp, stamp, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            } finally {
                Files.deleteIfExists(partialStamp);
            }
        }
    }

    private static byte[] readManifest(AssetManager assets) throws IOException {
        try (InputStream in = assets.open(ASSET_DIR + "manifest"); ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[4096];
            int size;
            while ((size = in.read(buffer)) != -1)
                out.write(buffer, 0, size);
            return out.toByteArray();
        }
    }

    static void installAssets(Context context, Path root) throws IOException {
        AssetManager assets = context.getAssets();
        installAssets(assets, root, readManifest(assets), false, true);
    }

    private static void installAssets(AssetManager assets, Path root, byte[] manifest, boolean verify, boolean graphicsMatch)
            throws IOException {
        for (String entry : new String(manifest, StandardCharsets.UTF_8).split("\n")) {
            int split = entry.indexOf(' ');
            String file = entry.substring(split + 1);
            if (!graphicsMatch && GRAPHICS_FILES.contains(file))
                continue;
            Path target = root.resolve(file).normalize();
            if (!target.startsWith(root) || !target.getParent().toFile().getCanonicalFile().toPath().startsWith(root))
                throw new IOException("Invalid guest fix path: " + file);
            Files.createDirectories(target.getParent());
            if (verify && matches(target, entry.substring(0, split)))
                continue;
            Path partial = Files.createTempFile(target.getParent(), ".guest-fix-", ".tmp");
            try (InputStream in = assets.open(ASSET_DIR + "files/" + file)) {
                Files.copy(in, partial, StandardCopyOption.REPLACE_EXISTING);
                Os.chmod(partial.toString(), 0755);
                Files.move(partial, target, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            } catch (ErrnoException e) {
                throw new IOException("Setting guest fix permissions for " + file, e);
            } finally {
                Files.deleteIfExists(partial);
            }
        }
    }

    private static boolean matches(Path path, String expected) throws IOException {
        if (!Files.isRegularFile(path, LinkOption.NOFOLLOW_LINKS) || !Files.isExecutable(path))
            return false;
        MessageDigest digest;
        try {
            digest = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new AssertionError(e);
        }
        try (InputStream input = Files.newInputStream(path)) {
            byte[] buffer = new byte[1 << 16];
            int size;
            while ((size = input.read(buffer)) != -1)
                digest.update(buffer, 0, size);
        }
        byte[] bytes = digest.digest();
        for (int i = 0; i < bytes.length; i++) {
            if (expected.charAt(i * 2) != Character.forDigit((bytes[i] & 0xff) >>> 4, 16)
                    || expected.charAt(i * 2 + 1) != Character.forDigit(bytes[i] & 15, 16))
                return false;
        }
        return true;
    }
}
