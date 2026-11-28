package andro.marchy;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.os.Bundle;
import android.os.StatFs;
import android.view.WindowManager;
import android.webkit.JavascriptInterface;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.zip.GZIPInputStream;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileWriter;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.Arrays;
import java.util.Locale;
import java.util.TimeZone;
import java.util.concurrent.atomic.AtomicBoolean;

/** Prompts for the guest profile and shows first-launch download and installation progress. */
public class InstallActivity extends Activity {
    private record Status(String phase, int progress, String message, boolean canPause) {}
    private static volatile Status status = new Status("setup", -1, "", false);
    private static final AtomicBoolean paused = new AtomicBoolean();
    /** The rootfs built by build/build-rootfs.sh, published as a GitHub release asset. */
    static final String ROOTFS_URL = BuildConfig.ROOTFS_URL;
    /** A local copy in the app's external files dir (Android/data/andro.marchy/files/, no permission needed) is used
     *  instead when present: offline installs and tests. */
    static final String LOCAL_NAME = "lotfix-rootfs.tar.gz";
    private static final long NEEDED_BYTES = 12L << 30; // archive + extracted rootfs, with room for apps

    // {xkb layout, label}: the common ones; the first selected is the physical keyboard's.
    private static final String[][] LAYOUTS = {
            {"us", "English (US)"}, {"gb", "English (UK)"}, {"fr", "Français (AZERTY)"}, {"ara", "العربية"},
            {"de", "Deutsch"}, {"es", "Español"}, {"it", "Italiano"}, {"pt", "Português"}, {"br", "Português (BR)"},
            {"be", "Belgique"}, {"ch", "Suisse"}, {"ca", "Canada (FR)"}, {"nl", "Nederlands"}, {"tr", "Türkçe"},
            {"ru", "Русский"}, {"ua", "Українська"}, {"pl", "Polski"}, {"gr", "Ελληνικά"}, {"il", "עברית"},
            {"ir", "فارسی"}, {"jp", "日本語"}, {"kr", "한국어"}, {"cn", "中文"}, {"in", "हिन्दी"},
    };

    private WebView page;

    // The page (assets/install.html, design: "first launch.html" at the repo root) calls these, as "A".
    private final Object bridge = new Object() {
        /** [{id, label, on}]: Android's language's layout first and on, then US English (on). */
        @JavascriptInterface
        public String layouts() {
            String lang = Locale.getDefault().getLanguage();
            String suggested = lang.equals("ar") ? "ara" : lang.equals("en") ? "us" : lang.equals("uk") ? "ua"
                    : lang.equals("he") ? "il" : lang.equals("fa") ? "ir" : lang.equals("ja") ? "jp"
                    : lang.equals("ko") ? "kr" : lang.equals("zh") ? "cn" : lang.equals("hi") ? "in"
                    : lang.equals("el") ? "gr" : lang.equals("pt") && Locale.getDefault().getCountry().equals("BR") ? "br"
                    : lang;
            JSONArray out = new JSONArray();
            try {
                for (String[] l : LAYOUTS)
                    if (l[0].equals(suggested))
                        out.put(new JSONObject().put("id", l[0]).put("label", l[1]).put("on", true));
                for (String[] l : LAYOUTS)
                    if (!l[0].equals(suggested))
                        out.put(new JSONObject().put("id", l[0]).put("label", l[1]).put("on", l[0].equals("us")));
            } catch (JSONException e) {
                throw new RuntimeException(e);
            }
            return out.toString();
        }

        @JavascriptInterface
        public String timezones() {
            JSONArray zones = new JSONArray();
            Arrays.stream(TimeZone.getAvailableIDs()).filter(zone -> zone.contains("/")).sorted().forEach(zones::put);
            return zones.put("UTC").toString();
        }

        @JavascriptInterface
        public String defaultTimezone() {
            String zone = TimeZone.getDefault().getID();
            return zone.contains("/") ? zone : "UTC";
        }

        @JavascriptInterface
        public boolean officialIso() {
            return BuildConfig.ISO_INSTALLER && SessionService.softwareRendering(InstallActivity.this);
        }

        @JavascriptInterface
        public String status() {
            Status current = status;
            return new JSONArray().put(current.phase).put(current.progress).put(current.message)
                    .put(current.canPause).toString();
        }

        @JavascriptInterface
        public void pause() {
            if (status.canPause)
                paused.set(true);
        }

        @JavascriptInterface
        public void openSettings() {
            runOnUiThread(() -> startActivity(new Intent(InstallActivity.this, SettingsActivity.class)));
        }

        @JavascriptInterface
        public void finishInstall() {
            runOnUiThread(() -> {
                if (isFinishing() || !SessionService.rootfsReady(InstallActivity.this))
                    return;
                startActivity(new Intent(InstallActivity.this, MainActivity.class));
                finish();
            });
        }

        @JavascriptInterface
        public void install(String username, String password, String name, String email, String zone, String layouts) {
            start(officialIso(), username, password, name, email, zone, layouts);
        }
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON | WindowManager.LayoutParams.FLAG_SECURE);
        page = new WebView(this);
        page.setBackgroundColor(Color.rgb(0x12, 0x13, 0x1d));
        page.getSettings().setJavaScriptEnabled(true);
        page.getSettings().setAllowContentAccess(false);
        page.getSettings().setBlockNetworkLoads(true);
        page.setWebViewClient(new WebViewClient() {
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                return true;
            }
        });
        page.addJavascriptInterface(bridge, "A");
        page.loadUrl("file:///android_asset/install.html");
        setContentView(page);
    }

    private void start(boolean official, String username, String password, String name, String email,
                       String zone, String layouts) {
        final IsoInstaller.Setup profile;
        synchronized (InstallActivity.class) {
            if (status.phase.equals("running") || status.phase.equals("done"))
                return;
            try {
                profile = official ? new IsoInstaller.Setup(username.trim(), password, name.trim(), email.trim(), zone, layouts)
                        : null;
            } catch (IllegalArgumentException e) {
                status = new Status("failed", -1, e.getMessage(), false);
                return;
            }
            paused.set(false);
            report(-1, "Preparing the installer", false);
        }
        Context app = getApplicationContext();
        new Thread(() -> {
            try {
                if (official) {
                    report(-1, "Checking the official Omarchy release", false);
                    IsoInstaller.clearStaging(app);
                    OmarchyIso.Release release = OmarchyIso.forInstall(app);
                    File iso = OmarchyIso.acquire(app, release, paused::get, InstallActivity::report);
                    IsoInstaller.install(app, release, iso, profile, InstallActivity::report);
                } else {
                    if (new StatFs(app.getFilesDir().getPath()).getAvailableBytes() < NEEDED_BYTES)
                        throw new IOException("Free up about " + (NEEDED_BYTES >> 30) + " GiB to install the guest.");
                    String conf = "KB_LAYOUTS=" + layouts.replaceAll("[^a-z,]", "") + "\nFULL_NAME=" + quote(name)
                            + "\nEMAIL=" + quote(email) + "\n";
                    installRootfs(app, conf);
                }
                status = new Status("done", 1000, "Installation complete", false);
            } catch (OmarchyIso.Paused e) {
                status = new Status("paused", status.progress, "Paused. Downloaded data is saved.", false);
            } catch (Exception e) {
                android.util.Log.e("AndromarchyInstall", "Guest setup failed", e);
                status = new Status("failed", -1, String.valueOf(e.getMessage()), false);
            }
        }, "andromarchy-install").start();
    }

    static boolean isInstalling() {
        return status.phase.equals("running");
    }

    private static void report(int progress, String message, boolean canPause) {
        status = new Status("running", progress, message, canPause && !paused.get());
    }

    private static String quote(String s) { // setup.conf is sourced by bash
        return "'" + s.trim().replace("'", "'\\''") + "'";
    }

    private static void installRootfs(Context context, String conf) throws IOException {
        File rootfs = SessionService.rootfs(context);
        File partial = new File(rootfs.getPath() + ".partial");
        deleteTree(partial); // a previous attempt that stopped halfway
        File external = new File(context.getExternalFilesDir(null), LOCAL_NAME);
        // or in files/ (adb run-as, or a rootfs build on the device)
        final File local = external.canRead() ? external : new File(context.getFilesDir(), LOCAL_NAME);
        InputStream raw;
        long total;
        if (local.canRead()) {
            raw = new FileInputStream(local);
            total = local.length();
        } else {
            HttpURLConnection c = (HttpURLConnection) new URL(ROOTFS_URL).openConnection();
            c.setInstanceFollowRedirects(true); // GitHub release assets redirect to their storage host
            c.connect();
            if (c.getResponseCode() != 200)
                throw new IOException("download: HTTP " + c.getResponseCode());
            raw = c.getInputStream();
            total = c.getContentLengthLong();
        }
        final long size = total;
        long[] read = {0};
        long[] shown = {0};
        InputStream counting = new FilterInputStream(new BufferedInputStream(raw, 1 << 20)) {
            @Override
            public int read(byte[] b, int off, int len) throws IOException {
                int n = super.read(b, off, len);
                if (n > 0)
                    read[0] += n;
                return n;
            }
        };
        try (InputStream in = new GZIPInputStream(counting, 1 << 16)) {
            TarExtractor.extract(in, partial, entry -> {
                long now = System.currentTimeMillis();
                if (now - shown[0] < 200)
                    return;
                shown[0] = now;
                String what = (local.canRead() ? "Installing" : "Downloading and installing") + " ("
                        + (read[0] >> 20) + (size > 0 ? " / " + (size >> 20) : "") + " MB)\n" + entry;
                report(OmarchyIso.permille(read[0], size), what, false);
            });
        }
        File setup = new File(partial, "root/.config/andromarchy/setup.conf");
        setup.getParentFile().mkdirs();
        try (FileWriter w = new FileWriter(setup)) {
            w.write(conf);
        }
        if (!partial.renameTo(rootfs))
            throw new IOException("could not move the rootfs into place");
    }

    private static void deleteTree(File f) {
        File[] children = f.isDirectory() && !isSymlink(f) ? f.listFiles() : null;
        if (children != null)
            for (File c : children)
                deleteTree(c);
        f.delete();
    }

    private static boolean isSymlink(File f) {
        try {
            return java.nio.file.Files.isSymbolicLink(f.toPath());
        } catch (Exception e) {
            return false;
        }
    }
}
