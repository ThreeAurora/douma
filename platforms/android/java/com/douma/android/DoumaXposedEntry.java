package com.douma.android;

import android.os.Environment;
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
import java.io.StringReader;
import java.lang.reflect.Array;
import java.nio.charset.StandardCharsets;
import java.util.Properties;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Xposed / LSPosed / NPatch entry point for Douma on Doubao IME Android (tested layout: 1.5.10).
 *
 * All code-table lookup, 1-3 key cache, 5-key aux filtering, alias mapping, ① placeholder
 * yielding, and candidate merging are delegated to the shared C++17 engine (libdouma_android.so).
 * This Java layer adapts Doubao's KeyboardJni / InputConnectionWrapper events and loads user
 * overrides from private or app-specific external directories with automatic built-in fallback.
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

    // KeyboardInputMode values in Doubao 1.5.10.
    private static final int MODE_ENGLISH26 = 2;
    private static final int MODE_HANDWRITING = 4;
    private static final int MODE_STROKE = 5;

    private static final int FN_KEY_SPACE = 0x03;
    private static final int FN_KEY_SPACE_ALT = 0x21;
    private static final long COMMIT_TTL_MS = 2000L;
    private static final long RELOAD_CHECK_INTERVAL_MS = 5000L;
    private static final int DEFAULT_PAGE_SIZE = 24;

    private static volatile String modulePath;
    private static volatile String hostDataDir;
    private static volatile DoumaCore core;
    private static volatile boolean enabled = true;
    private static volatile boolean singleCharMode = false;
    private static volatile String loadedStamp = "";
    private static volatile long lastReloadCheckAt = 0L;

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
            hostDataDir = lpparam.appInfo != null ? lpparam.appInfo.dataDir : null;
            DoumaCore.loadNativeLibrary(modulePath, hostDataDir);
            tryLoadOrReloadTable(true);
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
        if (args == null || args.length <= ARG_MODE) {
            clearSnapshot();
            return;
        }
        String code = args[ARG_CODE] instanceof CharSequence ? args[ARG_CODE].toString() : "";
        String[] nativeWords = args[ARG_WORDS] instanceof String[] ? (String[]) args[ARG_WORDS] : null;
        if (code.isEmpty() || nativeWords == null || nativeWords.length == 0) {
            clearSnapshot();
            DoumaCore current = core;
            if (current != null) current.reset();
            maybeCheckHotReload();
            return;
        }

        if (!enabled) {
            clearSnapshot();
            return;
        }

        if (args[ARG_MODE] instanceof Integer) {
            int mode = (Integer) args[ARG_MODE];
            if (mode == MODE_ENGLISH26 || mode == MODE_HANDWRITING || mode == MODE_STROKE) {
                clearSnapshot();
                DoumaCore current = core;
                if (current != null) current.reset();
                return;
            }
        }

        DoumaCore engine = core;
        if (engine == null) {
            clearSnapshot();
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

        int normalTypeSeed = pickNormalTypeSeed(args[ARG_TYPES]);

        // Synchronize parallel metadata arrays so Doubao's candidate bar renders and taps cleanly.
        args[ARG_WORDS] = mergedWords;
        args[ARG_AUX_1] = remapStringArray(args[ARG_AUX_1], page.items, null);
        args[ARG_AUX_2] = remapStringArray(args[ARG_AUX_2], page.items, null);
        args[ARG_AUX_3] = remapOriginalTextArray(args[ARG_AUX_3], page.items);
        args[ARG_RENDER_TYPE] = remapIntArray(args[ARG_RENDER_TYPE], page.items, 0);
        args[ARG_IDS] = remapIdsArray(args[ARG_IDS], page.items);
        args[ARG_TYPES] = remapIntArray(args[ARG_TYPES], page.items, normalTypeSeed);
        args[ARG_OFFSETS] = remapOffsetsArray(args[ARG_OFFSETS], count);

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
                    boolean isSpace = (keyCode == FN_KEY_SPACE)
                            || (keyCode == FN_KEY_SPACE_ALT && !isVoiceInputActive(param.thisObject));
                    if (isSpace) {
                        DoumaCore.CandidatePage page = lastPage;
                        if (page != null && page.items != null && page.items.length > 0) {
                            DoumaCore.Choice first = page.items[0];
                            if (first.nativeIndex < 0 && !first.yieldNative
                                    && first.text != null && !first.text.isEmpty()) {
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

    private static boolean isVoiceInputActive(Object keyboardJniInstance) {
        if (keyboardJniInstance == null) return false;
        try {
            return XposedHelpers.getBooleanField(keyboardJniInstance, "isAsrInput");
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static void hookDoCommit(Class<?> keyboardJni) {
        XposedBridge.hookAllMethods(keyboardJni, "DoCommit", new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                String override = peekPendingCommit();
                if (override == null || param.args == null) return;
                // Override committed text (arg 0) and originText (arg 3 in 5-arg DoCommit)
                // so Doubao's self-learning records the actually committed custom word.
                if (param.args.length > 0 && param.args[0] instanceof String
                        && !((String) param.args[0]).isEmpty()) {
                    param.args[0] = override;
                }
                if (param.args.length >= 4 && param.args[3] instanceof String
                        && !((String) param.args[3]).isEmpty()) {
                    param.args[3] = override;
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

    private static int pickNormalTypeSeed(Object typesObj) {
        if (typesObj == null || !typesObj.getClass().isArray()
                || typesObj.getClass().getComponentType() != int.class) {
            return 1;
        }
        int len = Array.getLength(typesObj);
        for (int i = 0; i < len; ++i) {
            if (Array.getInt(typesObj, i) == 1) {
                return 1;
            }
        }
        return len > 0 ? Array.getInt(typesObj, 0) : 1;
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

    private static Object remapIdsArray(Object origObj, DoumaCore.Choice[] items) {
        if (origObj == null || !origObj.getClass().isArray()) return origObj;
        if (origObj.getClass().getComponentType() != int.class) return origObj;
        int srcLen = Array.getLength(origObj);
        int[] dst = new int[items.length];
        for (int i = 0; i < items.length; ++i) {
            int idx = items[i].nativeIndex;
            if (idx >= 0 && idx < srcLen) {
                int origId = Array.getInt(origObj, idx);
                dst[i] = origId < 0 ? origId : i;
            } else {
                dst[i] = i;
            }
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

    private static Object remapOffsetsArray(Object origObj, int count) {
        if (origObj == null || !origObj.getClass().isArray()) return origObj;
        if (origObj.getClass().getComponentType() != int.class) return origObj;
        int srcLen = Array.getLength(origObj);
        int tail = srcLen > 0 ? Array.getInt(origObj, srcLen - 1) : 0;
        int[] dst = new int[count + 1];
        for (int i = 0; i <= count; ++i) {
            dst[i] = tail;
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

    private static File[] candidateConfigDirs() {
        File privateDir = (hostDataDir != null && !hostDataDir.isEmpty())
                ? new File(hostDataDir, "files/douma")
                : null;
        File externalDir = null;
        try {
            File extRoot = Environment.getExternalStorageDirectory();
            if (extRoot != null) {
                externalDir = new File(extRoot, "Android/data/" + TARGET_PKG + "/files/douma");
            }
        } catch (Throwable ignored) {
            // External storage may be unavailable before user unlock.
        }
        return new File[]{privateDir, externalDir};
    }

    private static String computeConfigStamp(File[] dirs) {
        StringBuilder sb = new StringBuilder();
        String[] names = {"config.properties", "code_table.txt", "aux1.tsv", "scheme.ini"};
        for (File dir : dirs) {
            if (dir == null) {
                sb.append("null;");
                continue;
            }
            for (String name : names) {
                File f = new File(dir, name);
                if (f.isFile()) {
                    sb.append(f.getAbsolutePath()).append(':')
                            .append(f.lastModified()).append(':')
                            .append(f.length()).append(';');
                }
            }
        }
        return sb.toString();
    }

    private static void maybeCheckHotReload() {
        long now = System.currentTimeMillis();
        if (now - lastReloadCheckAt < RELOAD_CHECK_INTERVAL_MS) return;
        lastReloadCheckAt = now;
        tryLoadOrReloadTable(false);
    }

    private static synchronized void tryLoadOrReloadTable(boolean initial) {
        try {
            File[] dirs = candidateConfigDirs();
            String stamp = computeConfigStamp(dirs);
            if (!initial && stamp.equals(loadedStamp)) {
                return;
            }

            Properties props = loadProperties(dirs);
            enabled = Boolean.parseBoolean(props.getProperty("enabled", "true").trim());
            boolean newSingleChar = Boolean.parseBoolean(props.getProperty("single_char", "false").trim());
            int pageSize = DEFAULT_PAGE_SIZE;
            try {
                int parsed = Integer.parseInt(props.getProperty("page_size", String.valueOf(DEFAULT_PAGE_SIZE)).trim());
                if (parsed >= 4 && parsed <= 64) pageSize = parsed;
            } catch (NumberFormatException ignored) {
            }

            String tableText = "";
            String auxText = "";
            String schemeText = "";
            String sourceDesc = "builtin";

            for (File dir : dirs) {
                if (dir == null) continue;
                File tableFile = new File(dir, "code_table.txt");
                if (tableFile.isFile() && tableFile.canRead()) {
                    tableText = readUtf8(tableFile);
                    File auxFile = new File(dir, "aux1.tsv");
                    if (auxFile.isFile() && auxFile.canRead()) auxText = readUtf8(auxFile);
                    File schemeFile = new File(dir, "scheme.ini");
                    if (schemeFile.isFile() && schemeFile.canRead()) schemeText = readUtf8(schemeFile);
                    sourceDesc = dir.getAbsolutePath();
                    break;
                }
            }

            if (tableText.isEmpty()) {
                tableText = readBuiltinAsset("assets/douma/code_table.txt");
                auxText = readBuiltinAsset("assets/douma/aux1.tsv");
                for (File dir : dirs) {
                    if (dir == null) continue;
                    File schemeFile = new File(dir, "scheme.ini");
                    if (schemeFile.isFile() && schemeFile.canRead()) {
                        schemeText = readUtf8(schemeFile);
                        break;
                    }
                }
            }

            if (tableText.isEmpty()) {
                loadedStamp = stamp;
                singleCharMode = newSingleChar;
                Log.i(TAG, "No code table available; running passthrough.");
                return;
            }

            long[] report = new long[2];
            DoumaCore existing = core;
            if (existing != null) {
                if (existing.reload(tableText, auxText, schemeText, report)) {
                    existing.setSingleCharMode(newSingleChar);
                    singleCharMode = newSingleChar;
                    loadedStamp = stamp;
                    Log.i(TAG, "Reloaded Douma table from " + sourceDesc
                            + ": accepted=" + report[0] + " skipped=" + report[1]
                            + " singleChar=" + newSingleChar + " enabled=" + enabled);
                }
            } else {
                core = new DoumaCore(tableText, auxText, schemeText, pageSize, newSingleChar, report);
                singleCharMode = newSingleChar;
                loadedStamp = stamp;
                Log.i(TAG, "Loaded Douma table from " + sourceDesc
                        + ": accepted=" + report[0] + " skipped=" + report[1]
                        + " singleChar=" + newSingleChar + " enabled=" + enabled);
            }
        } catch (Throwable t) {
            Log.e(TAG, "Failed to load code table", t);
        }
    }

    private static Properties loadProperties(File[] dirs) {
        Properties props = new Properties();
        // Load external first, then private so private overrides external.
        for (int i = dirs.length - 1; i >= 0; --i) {
            File dir = dirs[i];
            if (dir == null) continue;
            File cfg = new File(dir, "config.properties");
            if (cfg.isFile() && cfg.canRead()) {
                try {
                    String content = readUtf8(cfg);
                    props.load(new StringReader(content));
                } catch (Throwable t) {
                    Log.w(TAG, "Failed to parse " + cfg, t);
                }
            }
        }
        return props;
    }

    private static String readBuiltinAsset(String entryName) {
        if (modulePath != null && !modulePath.isEmpty()) {
            String fromZip = readAssetFromApk(modulePath, entryName);
            if (!fromZip.isEmpty()) return fromZip;
        }
        ClassLoader cl = DoumaXposedEntry.class.getClassLoader();
        if (cl != null) {
            try (InputStream in = cl.getResourceAsStream(entryName)) {
                if (in != null) return readStreamUtf8(in);
            } catch (Throwable ignored) {
            }
        }
        return "";
    }

    private static String readAssetFromApk(String apkPath, String entryName) {
        try (ZipFile zip = new ZipFile(apkPath)) {
            ZipEntry entry = zip.getEntry(entryName);
            if (entry == null) return "";
            try (InputStream in = zip.getInputStream(entry)) {
                return readStreamUtf8(in);
            }
        } catch (Throwable t) {
            return "";
        }
    }

    private static String readStreamUtf8(InputStream in) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[16384];
        int n;
        while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        return out.toString(StandardCharsets.UTF_8.name());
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
