package andro.marchy;

import android.content.Context;
import android.os.StatFs;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.RandomAccessFile;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Locale;
import java.util.function.BooleanSupplier;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** Release discovery and a durable, checksum-addressed ISO cache. */
final class OmarchyIso {
    private static final String RELEASE = "https://api.github.com/repos/omacom/omarchy/releases/latest";
    private static final String ORIGIN = "https://iso.omarchy.org/";
    private static final long INSTALL_SPACE = 19L << 30;
    private static final int BUFFER_SIZE = 1 << 20;

    interface Progress {
        void report(int permille, String text, boolean canPause);
    }

    record Release(String version, String sha256) {
        Release {
            if (!version.matches("[0-9]+\\.[0-9]+\\.[0-9]+(?:-[0-9]+)?") || !sha256.matches("[0-9a-f]{64}"))
                throw new IllegalArgumentException("Invalid Omarchy release metadata");
        }
        String filename() {
            return "omarchy-" + version + "-aarch64.iso";
        }
        String url() {
            return ORIGIN + filename();
        }
        String key() {
            return version + "-" + sha256;
        }
    }

    static final class Paused extends IOException {}

    static File directory(Context context) {
        return new File(context.getFilesDir(), "iso-cache");
    }

    static long cachedBytes(Context context) {
        File[] files = directory(context).listFiles();
        long bytes = 0;
        if (files != null)
            for (File file : files)
                if (file.getName().endsWith(".iso") || file.getName().endsWith(".part"))
                    bytes += file.length();
        return bytes;
    }

    static void clearCache(Context context) throws IOException {
        synchronized (InstallActivity.class) {
            if (InstallActivity.isInstalling())
                throw new IOException("Pause setup before deleting the ISO cache.");
            IsoInstaller.deleteTree(directory(context).toPath());
        }
    }

    static Release latest() throws IOException {
        try {
            JSONObject response = new JSONObject(fetch(RELEASE, 1 << 20));
            String tag = response.getString("tag_name");
            if (!tag.matches("v[0-9]+\\.[0-9]+\\.[0-9]+(?:-[0-9]+)?"))
                throw new IOException("Unsupported stable release tag " + tag);
            String version = tag.substring(1);
            String url = ORIGIN + "omarchy-" + version + "-aarch64.iso";
            Matcher checksum = Pattern.compile("^([0-9a-fA-F]{64})(?:\\s|$)").matcher(fetch(url + ".sha256", 1024));
            if (!checksum.find())
                throw new IOException("Omarchy did not publish a valid ARM64 checksum for " + tag);
            return new Release(version, checksum.group(1).toLowerCase(Locale.ROOT));
        } catch (JSONException | IllegalArgumentException e) {
            throw new IOException("Could not read Omarchy release metadata", e);
        }
    }

    static Release forInstall(Context context) throws IOException {
        File cache = directory(context);
        Files.createDirectories(cache.toPath());
        File metadata = new File(cache, "release");
        Release release;
        try {
            release = latest();
        } catch (IOException e) {
            if (!metadata.isFile())
                throw e;
            String[] values = new String(Files.readAllBytes(metadata.toPath()), StandardCharsets.UTF_8).trim().split(" ", 2);
            if (values.length != 2)
                throw e;
            return new Release(values[0], values[1]);
        }
        File temporary = new File(cache, "release.tmp");
        Files.write(temporary.toPath(), (release.version + " " + release.sha256 + "\n").getBytes(StandardCharsets.UTF_8));
        Files.move(temporary.toPath(), metadata.toPath(), StandardCopyOption.ATOMIC_MOVE,
                StandardCopyOption.REPLACE_EXISTING);
        return release;
    }

    static File acquire(Context context, Release release, BooleanSupplier paused, Progress progress)
            throws IOException {
        File directory = directory(context);
        File iso = new File(directory, release.key() + ".iso");
        File partial = new File(directory, release.key() + ".part");
        if (iso.isFile()) {
            requireSpace(context, 0);
            if (verified(iso, release, paused, progress)) {
                checkPause(paused);
                return iso;
            }
            Files.delete(iso.toPath());
        }

        download(context, release, partial, paused, progress);
        if (!verified(partial, release, paused, progress)) {
            Files.delete(partial.toPath());
            throw new IOException("The ISO checksum did not match Omarchy's published checksum. Retry to download a clean copy.");
        }
        checkPause(paused);
        Files.move(partial.toPath(), iso.toPath(), StandardCopyOption.ATOMIC_MOVE);
        return iso;
    }

    private static void download(Context context, Release release, File partial, BooleanSupplier paused,
                                 Progress progress) throws IOException {
        checkPause(paused);
        long offset = partial.length();
        HttpURLConnection connection = connection(release.url());
        if (offset > 0)
            connection.setRequestProperty("Range", "bytes=" + offset + "-");
        try {
            int response = connection.getResponseCode();
            long total;
            if (response == 416 && offset > 0 &&
                    ("bytes */" + offset).equals(connection.getHeaderField("Content-Range"))) {
                requireSpace(context, 0);
                return; // The transfer finished before the checksum check ran.
            }
            if (response == 206 && offset > 0) {
                String range = connection.getHeaderField("Content-Range");
                Matcher match = Pattern.compile("bytes ([0-9]+)-([0-9]+)/([0-9]+)")
                        .matcher(range == null ? "" : range);
                if (!match.matches() || Long.parseLong(match.group(1)) != offset)
                    throw new IOException("The ISO server returned an unexpected download range");
                total = Long.parseLong(match.group(3));
                if (total <= offset || Long.parseLong(match.group(2)) != total - 1)
                    throw new IOException("The ISO server returned an incomplete download range");
            } else if (response == 200) {
                offset = 0;
                total = connection.getContentLengthLong();
            } else {
                throw new IOException("ISO download failed with HTTP " + response);
            }
            if (total <= 0)
                throw new IOException("The ISO server did not report the download size");
            requireSpace(context, total - offset);

            try (InputStream input = connection.getInputStream(); RandomAccessFile output = new RandomAccessFile(partial, "rw")) {
                output.setLength(offset);
                output.seek(offset);
                byte[] bytes = new byte[BUFFER_SIZE];
                long written = offset;
                long last = 0;
                while (written < total) {
                    checkPause(paused);
                    int n = input.read(bytes, 0, (int) Math.min(bytes.length, total - written));
                    if (n < 0)
                        throw new IOException("The ISO connection ended early. Retry to resume the download.");
                    output.write(bytes, 0, n);
                    written += n;
                    long now = android.os.SystemClock.elapsedRealtime();
                    if (now - last >= 200 || written == total) {
                        progress.report(permille(written, total), "Downloading Omarchy " + release.version
                                + " · " + size(written) + " / " + size(total), true);
                        last = now;
                    }
                }
                output.getFD().sync();
            }
        } finally {
            connection.disconnect();
        }
    }

    private static boolean verified(File file, Release release, BooleanSupplier paused, Progress progress)
            throws IOException {
        MessageDigest digest;
        try {
            digest = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new AssertionError(e);
        }
        long total = file.length();
        long read = 0, last = 0;
        try (InputStream input = new FileInputStream(file)) {
            byte[] bytes = new byte[BUFFER_SIZE];
            int n;
            while ((n = input.read(bytes)) != -1) {
                checkPause(paused);
                digest.update(bytes, 0, n);
                read += n;
                long now = android.os.SystemClock.elapsedRealtime();
                if (now - last >= 200) {
                    progress.report(permille(read, total), "Verifying Omarchy " + release.version, true);
                    last = now;
                }
            }
        }
        byte[] hash = digest.digest();
        StringBuilder hex = new StringBuilder(64);
        for (byte value : hash)
            hex.append(Character.forDigit((value & 0xff) >>> 4, 16)).append(Character.forDigit(value & 15, 16));
        return release.sha256.contentEquals(hex);
    }

    private static void checkPause(BooleanSupplier paused) throws Paused {
        if (paused.getAsBoolean())
            throw new Paused();
    }

    private static void requireSpace(Context context, long remaining) throws IOException {
        long available = new StatFs(context.getFilesDir().getPath()).getAvailableBytes();
        if (available < INSTALL_SPACE + remaining)
            throw new IOException("Free up storage. Setup needs " + size(INSTALL_SPACE + remaining)
                    + " available and Android reports " + size(available) + ".");
    }

    static int permille(long done, long total) {
        return total > 0 ? (int) Math.min(1000, done * 1000.0 / total) : -1;
    }

    static String size(long bytes) {
        return String.format(Locale.ROOT, "%.1f GiB", bytes / (double) (1L << 30));
    }

    private static String fetch(String url, int limit) throws IOException {
        HttpURLConnection connection = connection(url);
        try {
            if (connection.getResponseCode() != 200)
                throw new IOException("Omarchy release check failed with HTTP " + connection.getResponseCode());
            try (InputStream input = connection.getInputStream()) {
                return readSmallText(input, limit);
            }
        } finally {
            connection.disconnect();
        }
    }

    static String readSmallText(InputStream input, int limit) throws IOException {
        byte[] data = new byte[limit + 1];
        int size = 0;
        while (size < data.length) {
            int count = input.read(data, size, data.length - size);
            if (count == -1)
                return new String(data, 0, size, StandardCharsets.UTF_8);
            size += count;
        }
        throw new IOException("Installer metadata exceeded its expected size");
    }

    private static HttpURLConnection connection(String url) throws IOException {
        HttpURLConnection connection = (HttpURLConnection) new URL(url).openConnection();
        connection.setConnectTimeout(12000);
        connection.setReadTimeout(12000);
        connection.setRequestProperty("Accept-Encoding", "identity");
        connection.setRequestProperty("User-Agent", "Andromarchy/" + BuildConfig.VERSION_NAME);
        connection.setInstanceFollowRedirects(false);
        return connection;
    }
}
