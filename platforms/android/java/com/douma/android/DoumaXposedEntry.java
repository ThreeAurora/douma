package com.douma.android;

import android.util.Log;
import de.robv.android.xposed.IXposedHookLoadPackage;
import de.robv.android.xposed.IXposedHookZygoteInit;
import de.robv.android.xposed.XC_MethodHook;
import de.robv.android.xposed.XposedBridge;
import de.robv.android.xposed.XposedHelpers;
import de.robv.android.xposed.callbacks.XC_LoadPackage;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.InputStream;
import java.lang.reflect.Array;
import java.nio.charset.StandardCharsets;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Xposed / LSPosed / NPatch entry point for Douma on Doubao IME Android (tested layout: 1.5.10).
 *
 * All code-table lookup, 1-3 key cache, 5-key aux filtering, alias mapping, ① placeholder
 * yielding, and candidate merging are delegated to the shared C++17 engine (libdouma_android.so).
 * This Java layer only adapts Doubao's KeyboardJni / InputConnectionWrapper events.
 */
public final class DoumaXposedEntry implements IXposedHookZygoteInit, IXposedHookLoadPackage {
    private static final String TAG = "DoumaAndroid";
    private static final String TARGET_PKG = "com.bytedance.android.doubaoime";
    private static final String KEYBOARD_JNI = TARGET_PKG + ".KeyboardJni";
    private static final String IC_WRAPPER = "com.bytedance.android.input.editor.InputConnectionWrapper";

    // KeyboardJni.notifyCandidateBarSnapshot argument indices (Doubao 1.5.10).
    private static final int ARG_WORDS = 2;
    private static final int ARG_AUX_1 = 3;
    private static final int ARG_AUX_2 = 4;
    private static final int ARG_AUX_3 = 5;
    private static final int ARG_CODE = 6;
    private static final int ARG_RENDER_TYPE = 7;
    private static final int ARG_IDS = 8;
    private static final int ARG_TYPES = 10;
    private static final int ARG_OFFSETS = 18;
    private static final int ARG_MODE = 27;

    private static final int FN_KEY_SPACE = 0x03;
    private static final long COMMIT_TTL_MS = 2000L;

    private static volatile String modulePath;
    private static volatile DoumaCore core;

    // Active displayed page snapshot from DoumaCore.
    private static volatile DoumaCore.CandidatePage lastPage;
    private static volatile String lastCode = "";

    // Pending custom text override for tap/Space commit boundaries.
    private static volatile String pendingCommitText;
    private static volatile long pendingCommitExpiresAt;

    @Override
    public void initZygote(StartupParam startupParam) {
        modulePath = startupParam.modulePath;
    }

    @Override
    public void handleLoadPackage(XC_LoadPackage.LoadPackageParam lpparam) {
        if (!TARGET_PKG.equals(lpparam.packageName)) return;
        // Only hook the main IME process.
        if (lpparam.processName != null && !TARGET_PKG.equals(lpparam.processName)) return;

        try {
            loadNativeLibrary();
            tryLoadUserTable(lpparam.appInfo != null ? lpparam.appInfo.dataDir : null);
            installHooks(lpparam.classLoader);
            Log.i(TAG, "Douma hooks installed for " + TARGET_PKG);
        } catch (Throwable t) {
            Log.e(TAG, "Failed to initialize Douma in Doubao IME", t);
        }
    }

    public static DoumaCore getCore() {
        return core;
    }

    private static void installHooks(ClassLoader cl) {
        Class<?> keyboardJni = XposedHelpers.findClassIfExists(KEYBOARD_JNI, cl);
        if (keyboardJni != null) {
            hookCandidateSnapshot(keyboardJni);
            hookCandidateTap(keyboardJni);
            hookFunctionKey(keyboardJni);
            hookDoCommit(keyboardJni);
        } else {
            Log.w(TAG, "KeyboardJni class not found; skipping candidate hooks.");
        }

        Class<?> icWrapper = XposedHelpers.findClassIfExists(IC_WRAPPER, cl);
        if (icWrapper != null) {
            hookInputConnectionCommit(icWrapper);
        }
    }

    private static void hookCandidateSnapshot(Class<?> keyboardJni) {
        XposedBridge.hookAllMethods(keyboardJni, "notifyCandidateBarSnapshot", new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                try {
                    onCandidateSnapshot(param.args);
                } catch (Throwable t) {
                    Log.e(TAG, "onCandidateSnapshot error", t);
                }
            }
        });
    }

    private static void onCandidateSnapshot(Object[] args) {
        DoumaCore engine = core;
        if (engine == null || args == null || args.length <= ARG_MODE) {
            clearSnapshot();
            return;
        }
        String code = args[ARG_CODE] instanceof CharSequence ? args[ARG_CODE].toString() : "";
        String[] nativeWords = args[ARG_WORDS] instanceof String[] ? (String[]) args[ARG_WORDS] : null;
        if (code.isEmpty() || nativeWords == null || nativeWords.length == 0) {
            clearSnapshot();
            engine.reset();
            return;
        }

        long req = engine.updateComposition(code);
        if (req == 0) {
            clearSnapshot();
            return;
        }
        if (!engine.applyNative(req, nativeWords, null)) {
            return;
        }

        DoumaCore.CandidatePage page = engine.getPage();
        if (page == null || page.items == null || page.items.length == 0) {
            clearSnapshot();
            return;
        }

        final int count = page.items.length;
        String[] mergedWords = new String[count];
        for (int i = 0; i < count; ++i) {
            mergedWords[i] = page.items[i].text;
        }

        // Synchronize parallel metadata arrays so Doubao's candidate bar renders cleanly.
        args[ARG_WORDS] = mergedWords;
        args[ARG_AUX_1] = remapStringArray(args[ARG_AUX_1], page.items, "");
        args[ARG_AUX_2] = remapStringArray(args[ARG_AUX_2], page.items, "");
        args[ARG_AUX_3] = remapOriginalTextArray(args[ARG_AUX_3], page.items);
        args[ARG_RENDER_TYPE] = remapIntArray(args[ARG_RENDER_TYPE], page.items, 0);
        args[ARG_IDS] = remapIntArray(args[ARG_IDS], page.items, 0);
        args[ARG_TYPES] = remapIntArray(args[ARG_TYPES], page.items, 0);
        args[ARG_OFFSETS] = remapIntArray(args[ARG_OFFSETS], page.items, 0);

        lastPage = page;
        lastCode = code;
    }

    private static void hookCandidateTap(Class<?> keyboardJni) {
        XposedBridge.hookAllMethods(keyboardJni, "onCandidateBarItemButtonUp", new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                try {
                    DoumaCore.CandidatePage page = lastPage;
                    Object[] args = param.args;
                    if (page == null || page.items == null || args == null || args.length < 3) return;
                    if (!(args[1] instanceof Integer)) return;

                    int slot = (Integer) args[1];
                    if (slot < 0 || slot >= page.items.length) return;

                    DoumaCore.Choice chosen = page.items[slot];
                    if (chosen.nativeIndex >= 0) {
                        // Remap tapped slot to Doubao's true native candidate index.
                        args[1] = chosen.nativeIndex;
                        if (args[2] instanceof Integer) args[2] = chosen.nativeIndex;
                        disarmPendingCommit();
                    } else if (!chosen.yieldNative && chosen.text != null && !chosen.text.isEmpty()) {
                        // Commit via native slot 0 so Doubao clears composition, and replace text on commit.
                        args[1] = 0;
                        if (args[2] instanceof Integer) args[2] = 0;
                        armPendingCommit(chosen.text);
                    }
                } catch (Throwable t) {
                    Log.e(TAG, "onCandidateBarItemButtonUp error", t);
                }
            }
        });
    }

    private static void hookFunctionKey(Class<?> keyboardJni) {
        XposedBridge.hookAllMethods(keyboardJni, "onFunctionKeyUp", new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                try {
                    if (param.args == null || param.args.length == 0) return;
                    if (!(param.args[0] instanceof Integer)) return;
                    int keyCode = (Integer) param.args[0];
                    if (keyCode == FN_KEY_SPACE) {
                        DoumaCore.CandidatePage page = lastPage;
                        if (page != null && page.items != null && page.items.length > 0) {
                            DoumaCore.Choice first = page.items[0];
                            if (first.nativeIndex < 0 && !first.yieldNative &&
                                first.text != null && !first.text.isEmpty()) {
                                armPendingCommit(first.text);
                            }
                        }
                    }
                } catch (Throwable t) {
                    Log.e(TAG, "onFunctionKeyUp error", t);
                }
            }
        });
    }

    private static void hookDoCommit(Class<?> keyboardJni) {
        XposedBridge.hookAllMethods(keyboardJni, "DoCommit", new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                String override = peekPendingCommit();
                if (override == null || param.args == null) return;
                for (int i = 0; i < param.args.length; ++i) {
                    if (param.args[i] instanceof String && !((String) param.args[i]).isEmpty()) {
                        param.args[i] = override;
                        break;
                    }
                }
            }
        });
    }

    private static void hookInputConnectionCommit(Class<?> icWrapper) {
        XposedBridge.hookAllMethods(icWrapper, "commitText", new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                String override = consumePendingCommit();
                if (override != null && param.args != null && param.args.length > 0) {
                    param.args[0] = override;
                }
                clearSnapshot();
                DoumaCore engine = core;
                if (engine != null) engine.reset();
            }
        });
    }

    private static Object remapStringArray(Object origObj, DoumaCore.Choice[] items, String customDefault) {
        if (!(origObj instanceof String[])) return origObj;
        String[] src = (String[]) origObj;
        String[] dst = new String[items.length];
        for (int i = 0; i < items.length; ++i) {
            int idx = items[i].nativeIndex;
            dst[i] = (idx >= 0 && idx < src.length) ? src[idx] : customDefault;
        }
        return dst;
    }

    private static Object remapOriginalTextArray(Object origObj, DoumaCore.Choice[] items) {
        if (!(origObj instanceof String[])) return origObj;
        String[] src = (String[]) origObj;
        String[] dst = new String[items.length];
        for (int i = 0; i < items.length; ++i) {
            int idx = items[i].nativeIndex;
            dst[i] = (idx >= 0 && idx < src.length) ? src[idx] : items[i].text;
        }
        return dst;
    }

    private static Object remapIntArray(Object origObj, DoumaCore.Choice[] items, int customDefault) {
        if (origObj == null || !origObj.getClass().isArray()) return origObj;
        if (origObj.getClass().getComponentType() != int.class) return origObj;
        int srcLen = Array.getLength(origObj);
        int[] dst = new int[items.length];
        for (int i = 0; i < items.length; ++i) {
            int idx = items[i].nativeIndex;
            dst[i] = (idx >= 0 && idx < srcLen) ? Array.getInt(origObj, idx) : customDefault;
        }
        return dst;
    }

    private static void armPendingCommit(String text) {
        pendingCommitText = text;
        pendingCommitExpiresAt = System.currentTimeMillis() + COMMIT_TTL_MS;
    }

    private static void disarmPendingCommit() {
        pendingCommitText = null;
        pendingCommitExpiresAt = 0;
    }

    private static String peekPendingCommit() {
        String text = pendingCommitText;
        if (text == null) return null;
        if (System.currentTimeMillis() > pendingCommitExpiresAt) {
            disarmPendingCommit();
            return null;
        }
        return text;
    }

    private static String consumePendingCommit() {
        String text = peekPendingCommit();
        disarmPendingCommit();
        return text;
    }

    private static void clearSnapshot() {
        lastPage = null;
        lastCode = "";
    }

    private static void loadNativeLibrary() {
        if (modulePath != null && !modulePath.isEmpty()) {
            try {
                System.load(modulePath + "!/lib/arm64-v8a/libdouma_android.so");
                return;
            } catch (UnsatisfiedLinkError ignored) {
                // Fall back to standard library search path.
            }
        }
        System.loadLibrary("douma_android");
    }

    private static void tryLoadUserTable(String dataDir) {
        try {
            String tableText = "";
            String auxText = "";
            String schemeText = "";

            if (dataDir != null && !dataDir.isEmpty()) {
                File dir = new File(dataDir, "files/douma");
                File tableFile = new File(dir, "code_table.txt");
                if (tableFile.isFile()) {
                    tableText = readUtf8(tableFile);
                    File auxFile = new File(dir, "aux1.tsv");
                    if (auxFile.isFile()) auxText = readUtf8(auxFile);
                    File schemeFile = new File(dir, "scheme.ini");
                    if (schemeFile.isFile()) schemeText = readUtf8(schemeFile);
                }
            }

            if (tableText.isEmpty() && modulePath != null && !modulePath.isEmpty()) {
                tableText = readAssetFromApk(modulePath, "assets/douma/code_table.txt");
                auxText = readAssetFromApk(modulePath, "assets/douma/aux1.tsv");
            }

            if (tableText.isEmpty()) {
                Log.i(TAG, "No code table available; running passthrough.");
                return;
            }

            long[] report = new long[2];
            core = new DoumaCore(tableText, auxText, schemeText, 24, false, report);
            Log.i(TAG, "Loaded Douma table: accepted=" + report[0] + " skipped=" + report[1]);
        } catch (Throwable t) {
            Log.e(TAG, "Failed to load code table", t);
        }
    }

    private static String readAssetFromApk(String apkPath, String entryName) {
        try (ZipFile zip = new ZipFile(apkPath)) {
            ZipEntry entry = zip.getEntry(entryName);
            if (entry == null) return "";
            try (InputStream in = zip.getInputStream(entry);
                 ByteArrayOutputStream out = new ByteArrayOutputStream()) {
                byte[] buf = new byte[16384];
                int n;
                while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
                return out.toString(StandardCharsets.UTF_8.name());
            }
        } catch (Throwable t) {
            return "";
        }
    }

    private static String readUtf8(File file) throws Exception {
        byte[] buf = new byte[(int) file.length()];
        try (FileInputStream in = new FileInputStream(file)) {
            int off = 0;
            while (off < buf.length) {
                int r = in.read(buf, off, buf.length - off);
                if (r <= 0) break;
                off += r;
            }
            return new String(buf, 0, off, StandardCharsets.UTF_8);
        }
    }
}
