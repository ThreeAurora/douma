package com.douma.android;

import android.content.Context;
import android.os.Environment;
import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.StringReader;
import java.io.StringWriter;
import java.nio.charset.StandardCharsets;
import java.util.Properties;

/**
 * Cross-process storage for Android-only UI/compatibility preferences shared between Doubao IME's
 * main process (com.bytedance.android.doubaoime) and Settings process (:Setting).
 *
 * Stored in host private files/douma/android_ui.properties so it remains isolated from future
 * cross-platform scheme/dictionary configuration files.
 */
public final class DoumaAndroidPrefs {
    private static final String TAG = "DoumaAndroid";
    public static final String TARGET_PKG = "com.bytedance.android.doubaoime";
    public static final String FILE_ANDROID_PREFS = "android_ui.properties";
    public static final String FILE_LEGACY_CONFIG = "config.properties";

    public static final String KEY_OVERLAY_ENABLED = "overlay_enabled";
    public static final String KEY_OVERLAY_SWAP23 = "overlay_swap23";
    public static final String KEY_TYPEFACE_CACHE = "typeface_cache";
    public static final String KEY_FORCE_SMS_LOGIN = "force_sms_login";

    public static final class Prefs {
        public boolean overlayEnabled = false;
        public boolean overlaySwap23 = false;
        public boolean typefaceCache = true;
        public boolean forceSmsLogin = false;
    }

    private static volatile long cachedStamp = -1L;
    private static volatile Prefs cachedPrefs = new Prefs();

    private DoumaAndroidPrefs() {
    }

    public static File privateDir(Context ctx) {
        return ctx != null ? new File(ctx.getFilesDir(), "douma") : null;
    }

    public static File privateDirFromDataDir(String hostDataDir) {
        return (hostDataDir != null && !hostDataDir.isEmpty())
                ? new File(hostDataDir, "files/douma")
                : null;
    }

    public static File externalDir() {
        try {
            File extRoot = Environment.getExternalStorageDirectory();
            if (extRoot != null) {
                return new File(extRoot, "Android/data/" + TARGET_PKG + "/files/douma");
            }
        } catch (Throwable ignored) {
            // External storage may be unavailable before user unlock.
        }
        return null;
    }

    public static Prefs load(Context ctx) {
        return loadFromDirs(privateDir(ctx), externalDir());
    }

    public static Prefs load(String hostDataDir) {
        return loadFromDirs(privateDirFromDataDir(hostDataDir), externalDir());
    }

    public static boolean isOverlayEnabledFast(Context ctx, String hostDataDir) {
        return loadCached(ctx, hostDataDir).overlayEnabled;
    }

    public static boolean isOverlaySwap23Fast(Context ctx, String hostDataDir) {
        return loadCached(ctx, hostDataDir).overlaySwap23;
    }

    private static Prefs loadCached(Context ctx, String hostDataDir) {
        File priv = ctx != null ? privateDir(ctx) : privateDirFromDataDir(hostDataDir);
        File f = priv != null ? new File(priv, FILE_ANDROID_PREFS) : null;
        long stamp = (f != null && f.isFile()) ? (f.lastModified() ^ (f.length() << 20)) : 0L;
        if (stamp == cachedStamp) return cachedPrefs;
        Prefs loaded = loadFromDirs(priv, externalDir());
        cachedPrefs = loaded;
        cachedStamp = stamp;
        return loaded;
    }

    public static synchronized void update(Context ctx, String key, boolean value) throws IOException {
        File dir = privateDir(ctx);
        if (dir == null) throw new IOException("Host private directory unavailable");
        Properties props = new Properties();
        File target = new File(dir, FILE_ANDROID_PREFS);
        loadFileInto(target, props);
        props.setProperty(key, String.valueOf(value));

        StringWriter sw = new StringWriter();
        props.store(sw, "Douma Android UI & compatibility preferences");
        writeAtomic(target, sw.toString().getBytes(StandardCharsets.UTF_8));
        cachedStamp = -1L;
    }

    private static Prefs loadFromDirs(File privDir, File extDir) {
        Properties props = new Properties();
        // Lowest precedence: external/private legacy config.properties; highest: private android_ui.properties.
        if (extDir != null) {
            loadFileInto(new File(extDir, FILE_LEGACY_CONFIG), props);
            loadFileInto(new File(extDir, FILE_ANDROID_PREFS), props);
        }
        if (privDir != null) {
            loadFileInto(new File(privDir, FILE_LEGACY_CONFIG), props);
            loadFileInto(new File(privDir, FILE_ANDROID_PREFS), props);
        }
        Prefs p = new Prefs();
        p.overlayEnabled = parseBool(props.getProperty(KEY_OVERLAY_ENABLED), false);
        p.overlaySwap23 = parseBool(props.getProperty(KEY_OVERLAY_SWAP23), false);
        p.typefaceCache = parseBool(props.getProperty(KEY_TYPEFACE_CACHE), true);
        p.forceSmsLogin = parseBool(props.getProperty(KEY_FORCE_SMS_LOGIN), false);
        return p;
    }

    private static void loadFileInto(File file, Properties out) {
        if (file == null || !file.isFile() || !file.canRead()) return;
        try {
            byte[] bytes = readAllBytes(file);
            String text = new String(bytes, StandardCharsets.UTF_8);
            out.load(new StringReader(text));
        } catch (Throwable t) {
            Log.w(TAG, "Failed to read " + file, t);
        }
    }

    private static boolean parseBool(String v, boolean fallback) {
        if (v == null) return fallback;
        String t = v.trim();
        if ("true".equalsIgnoreCase(t) || "1".equals(t) || "on".equalsIgnoreCase(t)) return true;
        if ("false".equalsIgnoreCase(t) || "0".equals(t) || "off".equalsIgnoreCase(t)) return false;
        return fallback;
    }

    private static byte[] readAllBytes(File file) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream((int) Math.min(file.length(), 16384));
        byte[] buf = new byte[4096];
        try (FileInputStream in = new FileInputStream(file)) {
            int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        }
        return out.toByteArray();
    }

    private static void writeAtomic(File target, byte[] data) throws IOException {
        File parent = target.getParentFile();
        if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
            throw new IOException("Cannot create directory: " + parent);
        }
        File tmp = new File(parent, target.getName() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(data);
            out.flush();
            try { out.getFD().sync(); } catch (Throwable ignored) { }
        }
        if (target.exists() && !target.delete()) {
            // Fall through to rename/overwrite fallback.
        }
        if (!tmp.renameTo(target)) {
            try (FileOutputStream out = new FileOutputStream(target)) {
                out.write(data);
                out.flush();
            } finally {
                tmp.delete();
            }
        }
    }
}
