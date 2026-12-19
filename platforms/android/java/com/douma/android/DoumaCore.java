package com.douma.android;

/**
 * Java JNI wrapper for libdouma_android.so (Douma shared C++17 code table engine).
 * Designed for Xposed / LSPosed / NPatch integration with Doubao IME Android.
 */
public final class DoumaCore implements AutoCloseable {
    static {
        System.loadLibrary("douma_android");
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
    private final int pageSize;

    public DoumaCore(String tableUtf8, String auxUtf8, String schemeIniUtf8,
                     int pageSize, boolean singleChar, long[] outReport) {
        this.pageSize = pageSize > 0 ? pageSize : 9;
        this.handle = nativeCreate(tableUtf8, auxUtf8, schemeIniUtf8,
                this.pageSize, singleChar, outReport);
        if (this.handle == 0) {
            throw new IllegalArgumentException("Failed to load Douma code table");
        }
    }

    public synchronized boolean reload(String tableUtf8, String auxUtf8,
                                       String schemeIniUtf8, long[] outReport) {
        return handle != 0 && nativeReload(handle, tableUtf8, auxUtf8, schemeIniUtf8, outReport);
    }

    public synchronized void setSingleCharMode(boolean singleChar) {
        if (handle != 0) nativeSetSingleChar(handle, singleChar);
    }

    public synchronized long updateComposition(String rawOrComp) {
        return handle != 0 ? nativeUpdateComposition(handle, rawOrComp) : 0;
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
        if (handle == 0) return new CandidatePage(0, 0, 0, new Choice[0]);
        long[] meta = new long[3];
        int[] nativeIdx = new int[pageSize];
        boolean[] yieldFlags = new boolean[pageSize];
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

    private static native long nativeCreate(String tableUtf8, String auxUtf8,
            String schemeIniUtf8, int pageSize, boolean singleChar, long[] outReport);
    private static native void nativeDestroy(long handle);
    private static native boolean nativeReload(long handle, String tableUtf8, String auxUtf8,
            String schemeIniUtf8, long[] outReport);
    private static native void nativeSetSingleChar(long handle, boolean singleChar);
    private static native long nativeUpdateComposition(long handle, String rawOrComp);
    private static native void nativeReset(long handle);
    private static native boolean nativeApplyNative(long handle, long requestId,
            String[] words, boolean[] fromModule);
    private static native boolean nativeUnavailable(long handle, long requestId);
    private static native String[] nativeGetPageTexts(long handle, long[] outMeta,
            int[] outNativeIndices, boolean[] outYieldFlags);
    private static native String nativeSelectOverlay(long handle, long revision,
            int key1Based, int[] outNativeIndexAndYield);
}
