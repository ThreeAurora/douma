package com.douma.android;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Java JNI wrapper for libdouma_android.so (Douma shared C++20 code table engine).
 * Designed for Xposed / LSPosed / NPatch integration with Doubao IME Android.
 */
public final class DoumaCore implements AutoCloseable {
    private static final String NATIVE_LIB_NAME = "douma_android";
    private static final String NATIVE_LIB_ENTRY = "lib/arm64-v8a/libdouma_android.so";
    private static volatile boolean nativeLoaded;

    public static synchronized void ensureNativeLoaded() {
        if (nativeLoaded) return;
        System.loadLibrary(NATIVE_LIB_NAME);
        nativeLoaded = true;
    }

    /**
     * Load libdouma_android.so safely across LSPosed, NPatch (Local & Integrated), and standalone app.
     * Avoids duplicate System.loadLibrary failures after direct APK/cache loading.
     */
    public static synchronized void loadNativeLibrary(String modulePath, String dataDir) {
        if (nativeLoaded) return;

        Throwable lastError = null;
        try {
            System.loadLibrary(NATIVE_LIB_NAME);
            nativeLoaded = true;
            return;
        } catch (UnsatisfiedLinkError e) {
            lastError = e;
        }

        if (modulePath != null && !modulePath.isEmpty()) {
            try {
                System.load(modulePath + "!/" + NATIVE_LIB_ENTRY);
                nativeLoaded = true;
                return;
            } catch (UnsatisfiedLinkError e) {
                lastError = e;
            }
        }

        if (dataDir != null && !dataDir.isEmpty()) {
            try {
                File extracted = extractNativeLibrary(modulePath, dataDir);
                if (extracted != null) {
                    System.load(extracted.getAbsolutePath());
                    nativeLoaded = true;
                    return;
                }
            } catch (Throwable t) {
                lastError = t;
            }
        }

        UnsatisfiedLinkError err = new UnsatisfiedLinkError("Unable to load " + NATIVE_LIB_NAME);
        if (lastError != null) err.initCause(lastError);
        throw err;
    }

    private static File extractNativeLibrary(String modulePath, String dataDir) throws IOException {
        File cacheDir = new File(new File(dataDir, "code_cache"), "douma-native");
        if (!cacheDir.isDirectory() && !cacheDir.mkdirs()) {
            return null;
        }

        if (modulePath != null && !modulePath.isEmpty()) {
            File apk = new File(modulePath);
            if (apk.isFile()) {
                try (ZipFile zip = new ZipFile(apk)) {
                    ZipEntry entry = zip.getEntry(NATIVE_LIB_ENTRY);
                    if (entry != null) {
                        File target = new File(cacheDir, "libdouma_android_" + entry.getCrc() + ".so");
                        if (target.isFile() && target.length() == entry.getSize()) {
                            return target;
                        }
                        try (InputStream in = zip.getInputStream(entry)) {
                            return writeExecutableAtomic(in, target);
                        }
                    }
                }
            }
        }

        ClassLoader cl = DoumaCore.class.getClassLoader();
        if (cl != null) {
            try (InputStream in = cl.getResourceAsStream(NATIVE_LIB_ENTRY)) {
                if (in != null) {
                    File target = new File(cacheDir, "libdouma_android_res.so");
                    return writeExecutableAtomic(in, target);
                }
            }
        }
        return null;
    }

    private static File writeExecutableAtomic(InputStream in, File target) throws IOException {
        File tmp = new File(target.getParentFile(), target.getName() + ".tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            byte[] buf = new byte[16384];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
            out.getFD().sync();
        }
        tmp.setReadable(true, true);
        tmp.setExecutable(true, true);
        if (!tmp.renameTo(target)) {
            if (target.isFile()) {
                tmp.delete();
                return target;
            }
            tmp.delete();
            throw new IOException("Failed to publish extracted native library: " + target);
        }
        return target;
    }

    public static final class Choice {
        public final String text;
        /** Original index in Doubao's unfiltered candidate list, or -1 for custom table text. */
        public final int nativeIndex;
        /** True when placeholder ① yields slot 0 to Doubao's native #1 candidate. */
        public final boolean yieldNative;

        public Choice(String text, int nativeIndex, boolean yieldNative) {
            this.text = text;
            this.nativeIndex = nativeIndex;
            this.yieldNative = yieldNative;
        }
    }

    /** One input edit and the corresponding native candidate request. */
    static final class CompositionSnapshot {
        private static final CompositionSnapshot EMPTY = new CompositionSnapshot(0, "", "");

        /** Pass this ID back with the query results. Zero means there is no active input. */
        public final long requestId;
        /** Keys for display and dictionary lookup, normalized to lowercase without separators. */
        public final String rawCode;
        /** Spelling for the native query, including any configured pinyin expansion. */
        public final String hostCode;

        private CompositionSnapshot(long requestId, String rawCode, String hostCode) {
            this.requestId = requestId;
            this.rawCode = rawCode;
            this.hostCode = hostCode;
        }
    }

    public static final class CandidatePage {
        public final long revision;
        public final int pageNumber;
        public final int total;
        public final Choice[] items;

        public CandidatePage(long revision, int pageNumber, int total, Choice[] items) {
            this.revision = revision;
            this.pageNumber = pageNumber;
            this.total = total;
            this.items = items;
        }
    }

    private long handle;
    // Opt in on a test instance only. The flag is independent of imported scheme settings.
    private boolean experimentalSnapshotsEnabled = false;
    private final int pageSize;
    private final String cachePath;

    public DoumaCore(String tableUtf8, String auxUtf8, String schemeIniUtf8,
                     int pageSize, boolean singleChar, long[] outReport) {
        this(bytes(tableUtf8), bytes(auxUtf8), bytes(schemeIniUtf8), null, pageSize, singleChar, outReport);
    }

    private static byte[] bytes(String text) {
        return text == null ? null : text.getBytes(StandardCharsets.UTF_8);
    }

    DoumaCore(byte[] table, byte[] aux, byte[] rules, byte[] custom,
              int pageSize, boolean singleChar, long[] outReport) {
        this(table, aux, rules, custom, pageSize, singleChar, outReport, null);
    }

    DoumaCore(byte[] table, byte[] aux, byte[] rules, byte[] custom,
              int pageSize, boolean singleChar, long[] outReport, String cachePath) {
        ensureNativeLoaded();
        this.cachePath = cachePath;
        this.pageSize = pageSize > 0 && pageSize <= 64 ? pageSize : 9;
        this.handle = nativeCreate(table, aux, rules, custom,
                this.pageSize, singleChar, outReport, cachePath);
        if (this.handle == 0) {
            throw new IllegalArgumentException("Failed to load Douma code table");
        }
    }

    public synchronized boolean reload(String tableUtf8, String auxUtf8,
                                       String schemeIniUtf8, long[] outReport) {
        return reload(bytes(tableUtf8), bytes(auxUtf8), bytes(schemeIniUtf8), null, outReport);
    }

    synchronized boolean reload(byte[] table, byte[] aux, byte[] rules, byte[] custom, long[] outReport) {
        return handle != 0 && nativeReload(handle, table, aux, rules, custom, outReport, cachePath);
    }

    public synchronized void setSingleCharMode(boolean singleChar) {
        if (handle != 0) nativeSetSingleChar(handle, singleChar);
    }

    public synchronized long updateComposition(String rawOrComp) {
        return handle != 0 ? nativeUpdateComposition(handle, rawOrComp) : 0;
    }

    synchronized void setExperimentalSnapshotsEnabled(boolean enabled) {
        experimentalSnapshotsEnabled = enabled;
    }

    /**
     * Experimental: capture one edit and both spellings under the same session lock.
     * Disabled calls leave the active composition and its pending request untouched.
     * Disabled, invalid and closed sessions return ID zero and two empty strings.
     */
    synchronized CompositionSnapshot updateCompositionSnapshot(String rawOrComp) {
        if (!experimentalSnapshotsEnabled) return CompositionSnapshot.EMPTY;
        long requestId = updateComposition(rawOrComp);
        if (requestId == 0) return CompositionSnapshot.EMPTY;
        return new CompositionSnapshot(requestId, nativeRawCode(handle), nativeHostCode(handle));
    }

    public synchronized void reset() {
        if (handle != 0) nativeReset(handle);
    }

    public synchronized boolean applyNative(long requestId, String[] words, boolean[] fromModule) {
        return handle != 0 && nativeApplyNative(handle, requestId, words, fromModule);
    }

    public synchronized boolean nativeUnavailable(long requestId) {
        return handle != 0 && nativeUnavailable(handle, requestId);
    }

    public synchronized CandidatePage getPage() {
        return readWindow(pageSize);
    }

    // The scrollable host bar takes one snapshot, including overflow past the first page.
    synchronized CandidatePage getBar() {
        return readWindow(256);
    }

    private CandidatePage readWindow(int capacity) {
        if (handle == 0) return new CandidatePage(0, 0, 0, new Choice[0]);
        long[] meta = new long[3];
        int[] nativeIdx = new int[capacity];
        boolean[] yieldFlags = new boolean[capacity];
        String[] texts = nativeGetPageTexts(handle, meta, nativeIdx, yieldFlags);
        Choice[] items = new Choice[texts.length];
        for (int i = 0; i < texts.length; ++i) {
            items[i] = new Choice(texts[i], nativeIdx[i], yieldFlags[i]);
        }
        return new CandidatePage(meta[0], (int) meta[1], (int) meta[2], items);
    }

    public synchronized Choice selectOverlayKey(long revision, int key1Based) {
        if (handle == 0) return null;
        int[] out = new int[2];
        String text = nativeSelectOverlay(handle, revision, key1Based, out);
        if (text == null) return null;
        return new Choice(text, out[0], out[1] != 0);
    }

    @Override
    public synchronized void close() {
        if (handle != 0) {
            nativeDestroy(handle);
            handle = 0;
        }
    }

    static native String activeProfile(String root);
    static native String[] profiles(String root);
    static native boolean selectProfile(String root, String name, boolean archive);
    static native boolean importProfile(String root, String name, byte[] bytes, boolean jde,
                                        byte[] defaultAux, long[] report);
    static native byte[] exportProfile(byte[] table, byte[] aux, byte[] rules, byte[] custom);
    static native String readEntries(String path);
    static native boolean saveEntries(String path, String text);

    private static native long nativeCreate(byte[] table, byte[] aux,
            byte[] rules, byte[] custom, int pageSize, boolean singleChar, long[] outReport, String cachePath);
    private static native void nativeDestroy(long handle);
    private static native boolean nativeReload(long handle, byte[] table, byte[] aux,
            byte[] rules, byte[] custom, long[] outReport, String cachePath);
    private static native void nativeSetSingleChar(long handle, boolean singleChar);
    private static native long nativeUpdateComposition(long handle, String rawOrComp);
    private static native String nativeRawCode(long handle);
    private static native String nativeHostCode(long handle);
    private static native void nativeReset(long handle);
    private static native boolean nativeApplyNative(long handle, long requestId,
            String[] words, boolean[] fromModule);
    private static native boolean nativeUnavailable(long handle, long requestId);
    private static native String[] nativeGetPageTexts(long handle, long[] outMeta,
            int[] outNativeIndices, boolean[] outYieldFlags);
    private static native String nativeSelectOverlay(long handle, long revision,
            int key1Based, int[] outNativeIndexAndYield);
}
