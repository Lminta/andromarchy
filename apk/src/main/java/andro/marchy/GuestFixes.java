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
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Arrays;
import java.util.Map;

/** Installs the APK's guest fixes before the guest session can start. */
final class GuestFixes {
    private static final String ASSET_DIR = "guest-fixes/";

    static void apply(Context context, String launcher, Map<String, String> environment, File run) throws IOException {
        AssetManager assets = context.getAssets();
        byte[] manifest;
        try (InputStream in = assets.open(ASSET_DIR + "manifest"); ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[4096];
            int size;
            while ((size = in.read(buffer)) != -1)
                out.write(buffer, 0, size);
            manifest = out.toByteArray();
        }
        Path root = SessionService.rootfs(context).getCanonicalFile().toPath();
        Path stamp = root.resolve("opt/lotfix/.apk-guest-fixes");
        if (Files.isRegularFile(stamp) && Arrays.equals(manifest, Files.readAllBytes(stamp)))
            return;

        for (String entry : new String(manifest, StandardCharsets.UTF_8).split("\n")) {
            String file = entry.substring(entry.indexOf(' ') + 1);
            Path target = root.resolve(file).normalize();
            if (!target.startsWith(root) || !target.getParent().toRealPath().startsWith(root))
                throw new IOException("Invalid guest fix path: " + file);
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

        File log = new File(run, "guest-fixes.log");
        ProcessBuilder builder = new ProcessBuilder(launcher, "-c",
                "/usr/local/bin/omarchy-android-patches && /opt/lotfix/install-command-shims"
                        + " && /usr/local/bin/andromarchy-protect save -q");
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

        Path partialStamp = Files.createTempFile(stamp.getParent(), ".guest-fixes-", ".tmp");
        try {
            Files.write(partialStamp, manifest);
            Files.move(partialStamp, stamp, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        } finally {
            Files.deleteIfExists(partialStamp);
        }
    }
}
