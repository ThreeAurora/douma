package com.douma.android;

import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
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
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.util.Properties;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/**
 * Xposed / LSPosed / NPatch entry point for Douma on Doubao IME Android (tested on 1.5.10).
 *
 * All code-table lookup, 1-3 key cache, 5-key aux filtering, alias mapping, ① placeholder
 * yielding, and candidate merging are delegated to the shared C++20 engine (libdouma_android.so).
 *
 * This Java layer implements Android-specific Doubao IME integration:
 * - Full 1.5.8–1.5.10 commit/space/tap-replay pipeline & segmented long-sentence selection guard
 * - Touch candidate overlay keys ("2" / "3") via DoumaOverlayController
 * - Settings -> About Android-only cards (:Setting & main process) via DoumaAboutUi
 * - MIUI TypefaceHelper cache & optional SMS-login fallback via DoumaCompatHooks
 */
public final class DoumaXposedEntry implements IXposedHookZygoteInit, IXposedHookLoadPackage {
    private static final String TAG = "DoumaAndroid";
    private static final String TARGET_PKG = DoumaAndroidPrefs.TARGET_PKG;
    private static final String KEYBOARD_JNI = TARGET_PKG + ".KeyboardJni";
    private static final String IME_SERVICE = TARGET_PKG + ".ImeService";
    private static final String IC_WRAPPER = "com.bytedance.android.input.editor.InputConnectionWrapper";

    // KeyboardJni.notifyCandidateBarSnapshot argument indices (Doubao 1.5.6–1.5.10).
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
    private static final int MODE_PY26 = 0;
    private static final int MODE_PY9 = 1;
    private static final int MODE_ENGLISH26 = 2;
    private static final int MODE_DOUBLE_SPELL = 3;
    private static final int MODE_HANDWRITING = 4;
    private static final int MODE_STROKE = 5;
    private static final int MODE_WUBI = 6;

    private static final int FN_KEY_SPACE = 0x03;
    private static final int FN_KEY_SPACE_ALT = 0x21;

    private static final long CLICK_TTL_MS = 2500L;
    private static final long SPACE_TTL_MS = 1500L;
    private static final long STALE_GUARD_MS = 100L;
    private static final long RELOAD_CHECK_INTERVAL_MS = 5000L;
    private static final int DEFAULT_PAGE_SIZE = 24;

    private static final Handler UI = new Handler(Looper.getMainLooper());

    private static volatile String modulePath;
    private static volatile String hostDataDir;
    private static volatile DoumaCore core;
    private static volatile boolean enabled = true;
    private static final java.util.concurrent.ExecutorService loader =
            java.util.concurrent.Executors.newSingleThreadExecutor(r -> new Thread(r, "Douma profiles"));
    private static final java.util.concurrent.atomic.AtomicReference<Replacement> pending =
            new java.util.concurrent.atomic.AtomicReference<>();

    private static final class Replacement {
        final DoumaCore engine;
        final boolean enabled;
        Replacement(DoumaCore engine, boolean enabled) {
            this.engine = engine;
            this.enabled = enabled;
        }
    }

    private static void publishProfile() {
        Replacement next = pending.getAndSet(null);
        if (next == null) return;
        DoumaCore old = core;
        core = next.engine;
        enabled = next.enabled;
        if (old != null) old.close();
    }
    private static volatile String loadedStamp = "";
    private static volatile long lastReloadCheckAt = 0L;

    // Active Douma merged page snapshot.
    private static volatile DoumaCore.CandidatePage lastPage;
    private static volatile String lastCode = "";
    private static volatile String lastEngineFirst = "";
    private static volatile int lastMode = -1;
    private static volatile long snapshotAt = 0L;

    // Displayed candidate bar snapshot (including pure-Doubao / English / long-sentence frames).
    private static volatile String barCode = "";
    private static volatile String[] barWords;
    private static volatile String[] origWords;

    // Composing text freshness tracking (stale-snapshot guard for fast typing).
    private static volatile String lastComposing = "";
    private static volatile long composingAt = 0L;

    // Pending click commit override (tap / overlay key replay).
    private static volatile String pendingClickText = "";
    private static volatile long pendingClickAt = 0L;
    private static volatile long lastTapAt = 0L;

    // Space key commit arming.
    private static volatile boolean spaceArmed = false;
    private static volatile long spaceAt = 0L;
    private static volatile long lastArmAt = 0L;

    // Long-sentence segmented selection tracking.
    private static volatile int lastSnapshotCodeLen = 0;
    private static volatile boolean pendingPartialClick = false;
    private static volatile int clickedCodeLen = 0;
    private static volatile boolean inPartialSelection = false;

    // Reflection & replay templates for KeyboardJni.
    private static volatile Class<?> keyboardJniClass;
    private static volatile Method candUpMethodRef;
    private static volatile Method candDownMethodRef;
    private static volatile Method getKeyboardJniMethod;
    private static volatile Method executeCommit9Method;
    private static volatile Field asrInputField;
    private static volatile Object[] candUpTemplate;
    private static volatile Object[] execCommitTemplate;
    private static volatile boolean selfInvokingCandidate = false;

    @Override
    public void initZygote(StartupParam startupParam) {
        modulePath = startupParam.modulePath;
    }

    @Override
    public void handleLoadPackage(XC_LoadPackage.LoadPackageParam lpparam) {
        if (lpparam == null || !TARGET_PKG.equals(lpparam.packageName)) return;

        boolean mainProc = lpparam.processName == null || TARGET_PKG.equals(lpparam.processName);
        boolean settingProc = lpparam.processName != null && lpparam.processName.endsWith(":Setting");
        if (!mainProc && !settingProc) return;

        hostDataDir = lpparam.appInfo != null ? lpparam.appInfo.dataDir : null;
        DoumaAndroidPrefs.Prefs androidPrefs = DoumaAndroidPrefs.load(hostDataDir);

        if (settingProc) {
            try {
                DoumaAboutUi.install(lpparam.classLoader, null);
                if (androidPrefs.forceSmsLogin) {
                    DoumaCompatHooks.installForceSmsLogin(lpparam.classLoader);
                }
                Log.i(TAG, "Douma Android UI hooks installed in :Setting process");
            } catch (Throwable t) {
                Log.e(TAG, "Failed to initialize Douma in :Setting process", t);
            }
            return;
        }

        try {
            DoumaCore.loadNativeLibrary(modulePath, hostDataDir);
            tryLoadOrReloadTable(true);
            installHooks(lpparam.classLoader);
            DoumaAboutUi.install(lpparam.classLoader, new Runnable() {
                @Override
                public void run() {
                    DoumaOverlayController.refreshFromSettings();
                }
            });
            if (androidPrefs.typefaceCache) {
                DoumaCompatHooks.installMiuiTypefaceCache(lpparam.classLoader);
            }
            if (androidPrefs.forceSmsLogin) {
                DoumaCompatHooks.installForceSmsLogin(lpparam.classLoader);
            }
            Log.i(TAG, "Douma hooks installed for " + TARGET_PKG);
        } catch (Throwable t) {
            Log.e(TAG, "Failed to initialize Douma in Doubao IME", t);
        }
    }

    public static DoumaCore getCore() {
        return core;
    }

    // =====================================================================
    // Hook Installation
    // =====================================================================

    private static void installHooks(ClassLoader cl) {
        Class<?> keyboardJni = XposedHelpers.findClassIfExists(KEYBOARD_JNI, cl);
        if (keyboardJni != null) {
            keyboardJniClass = keyboardJni;
            resolveKeyboardJniMethods(keyboardJni);
            hookCandidateSnapshot(keyboardJni);
            hookCandidateTouch(keyboardJni);
            hookSpaceKeys(keyboardJni);
            hookDoCommitAndExecuteCommit(keyboardJni);
            hookKeyboardStateCleanup(keyboardJni);
        } else {
            Log.w(TAG, "KeyboardJni class not found; skipping candidate hooks.");
        }

        hookInputConnection(cl);
        hookImeLifecycle(cl);

        DoumaOverlayController.install(cl, keyboardJni, hostDataDir,
                new DoumaOverlayController.HostBridge() {
                    @Override
                    public int currentCandidateCount() {
                        DoumaCore.CandidatePage p = lastPage;
                        if (p != null && p.items != null) return p.items.length;
                        String[] bw = barWords;
                        return bw != null ? bw.length : 0;
                    }

                    @Override
                    public void onOverlayCandidateClicked(int slotIndex0Based) {
                        handleOverlayKeyClick(slotIndex0Based);
                    }
                });
    }

    private static void resolveKeyboardJniMethods(Class<?> keyboardJni) {
        candUpMethodRef = findMethod(keyboardJni, "onCandidateBarItemButtonUp",
                int.class, int.class, int.class,
                String.class, String.class, String.class, String.class,
                int.class, int.class, boolean.class, boolean.class, Runnable.class);
        if (candUpMethodRef == null) {
            candUpMethodRef = findMethod(keyboardJni, "onCandidateBarItemButtonUp",
                    int.class, int.class, int.class,
                    String.class, String.class, String.class, String.class,
                    int.class, int.class, boolean.class, boolean.class);
        }
        candDownMethodRef = findMethod(keyboardJni, "onCandidateBarItemButtonDown",
                int.class, int.class, int.class,
                String.class, String.class, String.class, String.class,
                boolean.class, boolean.class);
        getKeyboardJniMethod = findMethod(keyboardJni, "getKeyboardJni");
        for (Method m : keyboardJni.getDeclaredMethods()) {
            if ("executeCommit".equals(m.getName()) && m.getParameterTypes().length == 9) {
                m.setAccessible(true);
                executeCommit9Method = m;
                break;
            }
        }
        try {
            asrInputField = keyboardJni.getField("isAsrInput");
        } catch (Throwable ignored) {
            asrInputField = null;
        }
    }

    // =====================================================================
    // Candidate Snapshot & Merging
    // =====================================================================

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
        // Never swap dictionaries between a displayed candidate and its commit.
        if (barCode.isEmpty()) publishProfile();
        maybeCheckHotReload();
        snapshotAt = System.currentTimeMillis();
        barCode = "";
        barWords = null;
        origWords = null;

        if (args == null || args.length <= ARG_MODE) {
            clearAllState(true);
            return;
        }
        if (args[ARG_MODE] instanceof Integer) {
            lastMode = (Integer) args[ARG_MODE];
        } else {
            lastMode = -1;
        }

        String code = args[ARG_CODE] instanceof CharSequence ? args[ARG_CODE].toString() : "";
        String[] nativeWords = args[ARG_WORDS] instanceof String[] ? (String[]) args[ARG_WORDS] : null;
        if (code.isEmpty() || nativeWords == null || nativeWords.length == 0) {
            clearAllState(true);
            publishProfile();
            return;
        }

        // Always record displayed bar words so touch 2/3 overlay keys work across all allowed
        // boards (including English 26-key, pure Doubao mode, and long sentences).
        barCode = code;
        barWords = nativeWords.clone();
        origWords = nativeWords.clone();

        if (!isSupportedDictMode(lastMode)) {
            clearMergedSnapshot();
            resetPartialSelection();
            DoumaCore current = core;
            if (current != null) current.reset();
            DoumaOverlayController.onSnapshotAvailable(nativeWords.length);
            return;
        }

        // Detect segmented long-sentence selection: tapped a candidate, did not commit,
        // and the remaining composition shortened -> yield trailing segments to native Doubao.
        if (pendingPartialClick) {
            if (code.length() < clickedCodeLen) {
                inPartialSelection = true;
                pendingPartialClick = false;
            } else if (code.length() > clickedCodeLen) {
                pendingPartialClick = false;
            }
        }
        lastSnapshotCodeLen = code.length();

        if (inPartialSelection || !enabled) {
            clearMergedSnapshot();
            DoumaOverlayController.onSnapshotAvailable(nativeWords.length);
            return;
        }

        DoumaCore engine = core;
        if (engine == null) {
            clearMergedSnapshot();
            DoumaOverlayController.onSnapshotAvailable(nativeWords.length);
            return;
        }

        long req = engine.updateComposition(code);
        if (req == 0) {
            clearMergedSnapshot();
            DoumaOverlayController.onSnapshotAvailable(nativeWords.length);
            return;
        }
        if (!engine.applyNative(req, nativeWords, null)) {
            clearMergedSnapshot();
            DoumaOverlayController.onSnapshotAvailable(nativeWords.length);
            return;
        }

        DoumaCore.CandidatePage page = engine.getBar();
        if (page == null || page.items == null || page.items.length == 0) {
            clearMergedSnapshot();
            DoumaOverlayController.onSnapshotAvailable(nativeWords.length);
            return;
        }

        final int count = page.items.length;
        String[] mergedWords = new String[count];
        for (int i = 0; i < count; ++i) {
            mergedWords[i] = page.items[i].text;
        }

        int normalTypeSeed = pickNormalTypeSeed(args[ARG_TYPES]);

        args[ARG_WORDS] = mergedWords;
        args[ARG_AUX_1] = remapStringArray(args[ARG_AUX_1], page.items, null);
        args[ARG_AUX_2] = remapStringArray(args[ARG_AUX_2], page.items, null);
        args[ARG_AUX_3] = remapOriginalTextArray(args[ARG_AUX_3], page.items);
        args[ARG_RENDER_TYPE] = remapIntArray(args[ARG_RENDER_TYPE], page.items, 0);
        args[ARG_IDS] = remapIdsArray(args[ARG_IDS], page.items);
        args[ARG_TYPES] = remapIntArray(args[ARG_TYPES], page.items, normalTypeSeed);
        args[ARG_OFFSETS] = remapOffsetsArray(args[ARG_OFFSETS], count);

        if (!code.equals(lastCode)) {
            disarmPendingClick();
            spaceArmed = false;
        }

        lastPage = page;
        lastCode = code;
        lastEngineFirst = nativeWords[0] != null ? nativeWords[0] : "";
        barWords = mergedWords;
        DoumaOverlayController.onSnapshotAvailable(count);
    }

    private static boolean isSupportedDictMode(int mode) {
        return mode == MODE_PY26
                || mode == MODE_PY9
                || mode == MODE_DOUBLE_SPELL
                || mode == MODE_WUBI;
    }

    // =====================================================================
    // Candidate Tap & Touch 2/3 Overlay Selection
    // =====================================================================

    private static void hookCandidateTouch(Class<?> keyboardJni) {
        XposedBridge.hookAllMethods(keyboardJni, "onCandidateBarItemButtonUp", new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                try {
                    onCandidateUp(param);
                } catch (Throwable t) {
                    Log.e(TAG, "onCandidateBarItemButtonUp error", t);
                }
            }
        });
        if (candDownMethodRef != null) {
            XposedBridge.hookMethod(candDownMethodRef, new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    spaceArmed = false;
                }
            });
        }
    }

    private static void onCandidateUp(XC_MethodHook.MethodHookParam param) {
        spaceArmed = false;
        lastTapAt = System.currentTimeMillis();

        Object[] args = param.args;
        if (args == null || args.length < 3) return;
        candUpTemplate = args.clone();

        if (selfInvokingCandidate) return;

        int kind = args[0] instanceof Integer ? (Integer) args[0] : -1;
        if (kind != 0) return;
        int slot = args[1] instanceof Integer ? (Integer) args[1] : -1;
        String tapCode = (args.length > 5 && args[5] instanceof String) ? (String) args[5] : "";

        int baseLen = !tapCode.isEmpty() ? tapCode.length() : lastSnapshotCodeLen;
        if (baseLen > 0) {
            clickedCodeLen = baseLen;
            pendingPartialClick = true;
        }

        DoumaCore.CandidatePage page = lastPage;
        if (page == null || page.items == null || slot < 0 || slot >= page.items.length) {
            return;
        }
        String pageCode = lastCode;
        if (!tapCode.isEmpty() && !pageCode.isEmpty() && !tapCode.equals(pageCode)) {
            return;
        }

        final DoumaCore.Choice chosen = page.items[slot];
        if (chosen == null || chosen.text == null || chosen.text.isEmpty()) return;

        // On Doubao 1.5.10, hijacking ordinary candidate taps (kind == 0) and replaying clean
        // page-0 Down+Up avoids pagination/preedit glitches on injected or shifted slots.
        if (candUpMethodRef != null) {
            final String codeToUse = !pageCode.isEmpty() ? pageCode : tapCode;
            param.setResult(null);
            UI.post(new Runnable() {
                @Override
                public void run() {
                    DoumaOverlayController.hide();
                    replayCandidateSelection(codeToUse, chosen);
                }
            });
            return;
        }

        // Fallback path if 12-arg onCandidateBarItemButtonUp signature differs on another version.
        if (chosen.nativeIndex >= 0) {
            args[1] = chosen.nativeIndex;
            if (args[2] instanceof Integer) args[2] = chosen.nativeIndex;
            disarmPendingClick();
        } else if (!chosen.yieldNative) {
            int replayIdx = pickBestNativeReplaySlot(chosen.text);
            args[1] = replayIdx;
            if (args[2] instanceof Integer) args[2] = replayIdx;
            armPendingClick(chosen.text);
        }
    }

    private static void handleOverlayKeyClick(int slotIndex0Based) {
        DoumaCore.CandidatePage page = lastPage;
        DoumaCore engine = core;
        DoumaCore.Choice chosen = null;
        String code = lastCode;

        if (page != null && page.items != null && slotIndex0Based >= 0
                && slotIndex0Based < page.items.length) {
            if (engine != null && (slotIndex0Based == 1 || slotIndex0Based == 2)) {
                chosen = engine.selectOverlayKey(page.revision, slotIndex0Based + 1);
            }
            if (chosen == null) {
                chosen = page.items[slotIndex0Based];
            }
        } else {
            String[] bw = barWords;
            if (bw != null && slotIndex0Based >= 0 && slotIndex0Based < bw.length
                    && bw[slotIndex0Based] != null && !bw[slotIndex0Based].isEmpty()) {
                chosen = new DoumaCore.Choice(bw[slotIndex0Based], slotIndex0Based, false);
                code = barCode;
            }
        }

        DoumaOverlayController.hide();
        if (chosen == null || chosen.text == null || chosen.text.isEmpty()) return;

        lastTapAt = System.currentTimeMillis();
        if (code != null && !code.isEmpty()) {
            clickedCodeLen = code.length();
            pendingPartialClick = true;
        }
        replayCandidateSelection(code != null ? code : "", chosen);
    }

    private static void replayCandidateSelection(String code, DoumaCore.Choice chosen) {
        boolean injected = (chosen.nativeIndex < 0 && !chosen.yieldNative);
        int replayIdx;
        if (injected) {
            replayIdx = pickBestNativeReplaySlot(chosen.text);
            armPendingClick(chosen.text);
        } else {
            replayIdx = chosen.nativeIndex >= 0 ? chosen.nativeIndex : 0;
            disarmPendingClick();
        }

        boolean invoked = false;
        try {
            Method upMethod = candUpMethodRef;
            Method getInst = getKeyboardJniMethod;
            if (upMethod != null && getInst != null) {
                Object inst = getInst.invoke(null);
                if (candDownMethodRef != null) {
                    Object[] downArgs = new Object[]{
                            0, replayIdx, replayIdx,
                            chosen.text, "", code, chosen.text,
                            Boolean.FALSE, Boolean.FALSE
                    };
                    try {
                        candDownMethodRef.invoke(inst, downArgs);
                    } catch (Throwable ignored) {
                    }
                }
                Object[] upArgs = buildCandidateUpArgs(
                        upMethod.getParameterTypes().length, code, replayIdx, chosen.text);
                selfInvokingCandidate = true;
                try {
                    upMethod.invoke(inst, upArgs);
                    invoked = true;
                } finally {
                    selfInvokingCandidate = false;
                }
            }
        } catch (Throwable t) {
            Log.e(TAG, "replayCandidateSelection failed for " + chosen.text, t);
        }

        if (invoked || !injected) return;

        // Fallback: commit directly via captured 9-arg executeCommit template.
        try {
            Object[] tpl = execCommitTemplate;
            Method em = executeCommit9Method;
            if (em != null && tpl != null && tpl.length >= 9) {
                Object[] a = tpl.clone();
                a[0] = chosen.text;
                if (a[3] instanceof CharSequence) a[3] = "";
                if (a[4] instanceof CharSequence) a[4] = chosen.text;
                selfInvokingCandidate = true;
                try {
                    em.invoke(null, a);
                } finally {
                    selfInvokingCandidate = false;
                }
            }
        } catch (Throwable t) {
            Log.e(TAG, "executeCommit fallback failed", t);
        }
    }

    private static int pickBestNativeReplaySlot(String word) {
        String[] orig = origWords;
        if (orig != null && word != null) {
            for (int i = 0; i < orig.length; ++i) {
                if (word.equals(orig[i])) return i;
            }
        }
        DoumaCore.CandidatePage page = lastPage;
        if (page != null && page.items != null) {
            int limit = Math.min(8, page.items.length);
            for (int i = 0; i < limit; ++i) {
                int ni = page.items[i].nativeIndex;
                String text = page.items[i].text;
                if (ni >= 0 && text != null && !text.isEmpty() && !"手写找字".equals(text)) {
                    return ni;
                }
            }
        }
        return 0;
    }

    private static Object[] buildCandidateUpArgs(int paramCount, String code, int index, String word) {
        Object[] tpl = candUpTemplate;
        Object[] a = (tpl != null && tpl.length == paramCount) ? tpl.clone() : new Object[paramCount];
        a[0] = 0;
        a[1] = index;
        a[2] = index;
        a[3] = word;
        a[4] = "";
        a[5] = code;
        a[6] = word;
        if (paramCount > 7) a[7] = 0;
        if (paramCount > 8) a[8] = 0;
        if (paramCount > 9) a[9] = Boolean.FALSE;
        if (paramCount > 10) a[10] = Boolean.FALSE;
        if (paramCount > 11) a[11] = null;
        return a;
    }

    // =====================================================================
    // Space Key & Commit Boundaries (1.5.6–1.5.10)
    // =====================================================================

    private static void hookSpaceKeys(Class<?> keyboardJni) {
        XC_MethodHook fnHook = new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                try {
                    if (param.args == null || param.args.length == 0) return;
                    if (!(param.args[0] instanceof Integer)) return;
                    int key = (Integer) param.args[0];
                    if (key == FN_KEY_SPACE || key == FN_KEY_SPACE_ALT) {
                        armSpace(param.thisObject);
                    }
                } catch (Throwable ignored) {
                }
            }
        };
        XposedBridge.hookAllMethods(keyboardJni, "DoFunctionKey", fnHook);
        XposedBridge.hookAllMethods(keyboardJni, "onFunctionKeyUp", fnHook);

        // Doubao 1.5.8+ spacebar commits via commitForSpace / commitForSpaceDoubleClick.
        Method commitSpace = findMethod(keyboardJni, "commitForSpace");
        if (commitSpace != null) {
            XposedBridge.hookMethod(commitSpace, new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    armSpace(param.thisObject);
                }
            });
        }
        Method commitSpaceDouble = findMethod(keyboardJni, "commitForSpaceDoubleClick",
                boolean.class, boolean.class);
        if (commitSpaceDouble != null) {
            XposedBridge.hookMethod(commitSpaceDouble, new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    armSpace(param.thisObject);
                }
            });
        }
    }

    private static void armSpace(Object kbJniInstance) {
        lastArmAt = System.currentTimeMillis();
        if (!enabled || !isSupportedDictMode(lastMode)) return;
        DoumaCore.CandidatePage page = lastPage;
        if (page == null || page.items == null || page.items.length == 0) return;

        DoumaCore.Choice first = page.items[0];
        if (first.nativeIndex >= 0 || first.yieldNative
                || first.text == null || first.text.isEmpty()) {
            return;
        }

        // isAsrInput can stay true briefly after voice input; only yield to voice when the
        // actual composing string does not match our snapshot code.
        if (isVoiceInputActive(kbJniInstance)) {
            String cur = normalizeCode(lastComposing);
            String snap = normalizeCode(lastCode);
            if (cur.isEmpty() || !cur.equals(snap)) return;
        }

        if (isSnapshotStale(lastCode, lastArmAt)) return;

        spaceArmed = true;
        spaceAt = lastArmAt;
    }

    private static void hookDoCommitAndExecuteCommit(Class<?> keyboardJni) {
        XC_MethodHook doCommitHook = new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                try {
                    onDoCommit(param.args);
                } catch (Throwable t) {
                    Log.e(TAG, "DoCommit error", t);
                }
            }
        };
        Method fullDoCommit = findMethod(keyboardJni, "DoCommit",
                String.class, int.class, String.class, String.class, String.class);
        if (fullDoCommit != null) {
            XposedBridge.hookMethod(fullDoCommit, doCommitHook);
        } else {
            XposedBridge.hookAllMethods(keyboardJni, "DoCommit", doCommitHook);
        }

        // Doubao 1.5.8+ primary commit path.
        XposedBridge.hookAllMethods(keyboardJni, "executeCommit", new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                try {
                    onExecuteCommit(param.args);
                } catch (Throwable t) {
                    Log.e(TAG, "executeCommit error", t);
                }
            }
        });
    }

    private static void onExecuteCommit(Object[] args) {
        if (args == null || args.length < 1 || !(args[0] instanceof CharSequence)) return;
        execCommitTemplate = args.clone();

        try {
            resetPartialSelection();
            long now = System.currentTimeMillis();

            // 1) Pending click/overlay override.
            String clickTarget = consumeClickIfApplicable(args[0].toString(), now);
            if (clickTarget != null) {
                args[0] = clickTarget;
                if (args.length > 3 && args[3] instanceof CharSequence) {
                    args[3] = clickTarget;
                }
                return;
            }

            // 2) Space / punctuation first-candidate alignment.
            String spaceReplacement = resolveSpaceOrFirstOverride(args[0].toString(), now, true);
            if (spaceReplacement != null) {
                args[0] = spaceReplacement;
                if (args.length > 3 && args[3] instanceof CharSequence
                        && ((CharSequence) args[3]).length() > 0) {
                    args[3] = spaceReplacement;
                }
            }
        } finally {
            clearAllState(true);
        }
    }

    private static void onDoCommit(Object[] args) {
        if (args == null || args.length < 1 || !(args[0] instanceof CharSequence)) return;
        try {
            resetPartialSelection();
            long now = System.currentTimeMillis();

            String clickTarget = peekClickIfApplicable(args[0].toString(), now);
            if (clickTarget != null) {
                args[0] = clickTarget;
                if (args.length >= 4 && args[3] instanceof CharSequence) {
                    args[3] = clickTarget;
                }
                return;
            }

            String spaceReplacement = resolveSpaceOrFirstOverride(args[0].toString(), now, false);
            if (spaceReplacement != null) {
                args[0] = spaceReplacement;
                if (args.length >= 4 && args[3] instanceof CharSequence
                        && ((CharSequence) args[3]).length() > 0) {
                    args[3] = spaceReplacement;
                }
            }
        } finally {
            DoumaOverlayController.hide();
        }
    }

    private static void hookInputConnection(ClassLoader cl) {
        Class<?> icWrapper = XposedHelpers.findClassIfExists(IC_WRAPPER, cl);
        if (icWrapper != null) {
            XposedBridge.hookAllMethods(icWrapper, "commitText", new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    try {
                        onCommitText(param.args);
                    } catch (Throwable t) {
                        Log.e(TAG, "commitText error", t);
                    }
                }
            });
            XposedBridge.hookAllMethods(icWrapper, "deleteSurroundingText", new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    DoumaOverlayController.hide();
                }
            });
        }

        Class<?> target = icWrapper;
        if (target == null) {
            target = XposedHelpers.findClassIfExists("android.view.inputmethod.InputConnectionWrapper", cl);
        }
        if (target != null) {
            Method setComp = findMethod(target, "setComposingText", CharSequence.class, int.class);
            if (setComp == null) {
                Class<?> base = XposedHelpers.findClassIfExists(
                        "android.view.inputmethod.InputConnectionWrapper", cl);
                if (base != null) {
                    setComp = findMethod(base, "setComposingText", CharSequence.class, int.class);
                }
            }
            if (setComp != null) {
                XposedBridge.hookMethod(setComp, new XC_MethodHook() {
                    @Override
                    protected void beforeHookedMethod(MethodHookParam param) {
                        Object a0 = (param.args != null && param.args.length > 0) ? param.args[0] : null;
                        lastComposing = a0 instanceof CharSequence ? a0.toString() : "";
                        composingAt = System.currentTimeMillis();
                        if (lastComposing.trim().isEmpty()) {
                            DoumaOverlayController.hide();
                        }
                    }
                });
            }
            Method finishComp = findMethod(target, "finishComposingText");
            if (finishComp != null) {
                XposedBridge.hookMethod(finishComp, new XC_MethodHook() {
                    @Override
                    protected void beforeHookedMethod(MethodHookParam param) {
                        DoumaOverlayController.hide();
                    }
                });
            }
        }
    }

    private static void onCommitText(Object[] args) {
        if (args == null || args.length < 1 || !(args[0] instanceof CharSequence)) return;
        try {
            resetPartialSelection();
            long now = System.currentTimeMillis();
            String cur = args[0].toString();

            String clickTarget = consumeClickIfApplicable(cur, now);
            if (clickTarget != null) {
                args[0] = clickTarget;
                return;
            }

            String spaceReplacement = resolveSpaceOrFirstOverride(cur, now, false);
            if (spaceReplacement != null) {
                args[0] = spaceReplacement;
            }
        } finally {
            clearAllState(true);
        }
    }

    // =====================================================================
    // Lifecycle & Panel State Cleanup Hooks
    // =====================================================================

    private static void hookKeyboardStateCleanup(Class<?> keyboardJni) {
        XC_MethodHook hideHook = new XC_MethodHook() {
            @Override
            protected void beforeHookedMethod(MethodHookParam param) {
                DoumaOverlayController.hide();
            }
        };
        for (String name : new String[]{
                "switchKeyboard", "setInputMode", "onKeyboardBoardTypeChanged",
                "doUpClearAction", "clearSwipeText", "notifyMoreCandidateSnapshot"}) {
            try {
                XposedBridge.hookAllMethods(keyboardJni, name, hideHook);
            } catch (Throwable ignored) {
            }
        }

        // Empty updateComposition("", "") clears residual candidates and hides overlay keys.
        for (Method m : keyboardJni.getDeclaredMethods()) {
            if (!"updateComposition".equals(m.getName())) continue;
            Class<?>[] pt = m.getParameterTypes();
            if (pt.length < 2 || pt[0] != String.class || pt[1] != String.class) continue;
            try {
                XposedBridge.hookMethod(m, new XC_MethodHook() {
                    @Override
                    protected void beforeHookedMethod(MethodHookParam param) {
                        Object[] a = param.args;
                        if (a != null && a.length >= 2
                                && a[0] instanceof String && a[1] instanceof String
                                && ((String) a[0]).isEmpty() && ((String) a[1]).isEmpty()) {
                            clearAllState(true);
                        }
                    }
                });
            } catch (Throwable ignored) {
            }
        }
    }

    private static void hookImeLifecycle(ClassLoader cl) {
        Class<?> ime = XposedHelpers.findClassIfExists(IME_SERVICE, cl);
        if (ime == null) return;
        for (String name : new String[]{
                "onStartInput", "onFinishInput", "onStartInputView", "onFinishInputView"}) {
            try {
                XposedBridge.hookAllMethods(ime, name, new XC_MethodHook() {
                    @Override
                    protected void beforeHookedMethod(MethodHookParam param) {
                        clearAllState(true);
                    }
                });
            } catch (Throwable ignored) {
            }
        }
    }

    // =====================================================================
    // Override Decision Helpers
    // =====================================================================

    private static String peekClickIfApplicable(String committed, long now) {
        String target = pendingClickText;
        if (target == null || target.isEmpty()) return null;
        if (now - pendingClickAt > CLICK_TTL_MS) {
            disarmPendingClick();
            return null;
        }
        if (committed.equals(target) || committed.endsWith(target)) return null;
        if (committed.length() > 6) return null;
        return target;
    }

    private static String consumeClickIfApplicable(String committed, long now) {
        String target = pendingClickText;
        if (target == null || target.isEmpty()) return null;
        if (now - pendingClickAt > CLICK_TTL_MS) {
            disarmPendingClick();
            return null;
        }
        disarmPendingClick();
        if (committed.equals(target) || committed.endsWith(target)) return null;
        if (committed.length() > 6) return null;
        return target;
    }

    private static String resolveSpaceOrFirstOverride(String origin, long now, boolean allowFirstFix) {
        DoumaCore.CandidatePage page = lastPage;
        if (page == null || page.items == null || page.items.length == 0) {
            spaceArmed = false;
            return null;
        }
        DoumaCore.Choice first = page.items[0];
        if (first == null || first.nativeIndex >= 0 || first.yieldNative
                || first.text == null || first.text.isEmpty() || first.text.equals(origin)) {
            spaceArmed = false;
            return null;
        }

        boolean armed = spaceArmed;
        boolean armFresh = armed && (now - spaceAt <= SPACE_TTL_MS);
        if (armed) spaceArmed = false;

        if (isSnapshotStale(lastCode, now)) return null;

        boolean allowed = armFresh;
        if (!allowed && allowFirstFix) {
            allowed = shouldFirstCommitFix(origin, now);
        }
        if (!allowed) return null;
        if (!shouldSpaceReplace(origin, lastEngineFirst, lastCode)) return null;
        return first.text;
    }

    private static boolean shouldFirstCommitFix(String origin, long now) {
        String engFirst = lastEngineFirst;
        if (engFirst == null || engFirst.isEmpty()) return false;
        String trimmed = origin.trim();
        if (!origin.equals(engFirst) && !trimmed.equals(engFirst)) return false;
        if (now - snapshotAt > 1500L) return false;
        if (lastTapAt > 0 && now - lastTapAt <= 800L) return false;
        if (!pendingClickText.isEmpty() && now - pendingClickAt <= CLICK_TTL_MS) return false;

        String comp = normalizeCode(lastComposing);
        String snap = normalizeCode(lastCode);
        if (!comp.isEmpty() && !comp.equals(snap)) return false;

        // Do not replace raw Latin letters committed by tapping bottom-right Enter key.
        if (DoumaOverlayController.isRecentEnterKeyTap(now)) return false;
        return true;
    }

    private static boolean isSnapshotStale(String code, long now) {
        if (code == null || code.isEmpty()) return false;
        String comp = lastComposing;
        if (comp == null || comp.isEmpty()) return false;
        long at = composingAt;
        if (at <= 0 || now - at > STALE_GUARD_MS) return false;
        String cur = normalizeCode(comp);
        if (cur.isEmpty() || !isAsciiLetters(cur)) return false;
        String snap = normalizeCode(code);
        return !cur.equals(snap);
    }

    private static boolean shouldSpaceReplace(String origin, String engineFirst, String code) {
        String trimmed = origin.trim();
        if (trimmed.isEmpty()) return false;
        if (engineFirst != null && !engineFirst.isEmpty()
                && (origin.equals(engineFirst) || trimmed.equals(engineFirst))) {
            return true;
        }
        if (code != null && !code.isEmpty() && trimmed.equalsIgnoreCase(code)) {
            return true;
        }
        return containsHan(origin);
    }

    private static boolean isVoiceInputActive(Object keyboardJniInstance) {
        try {
            Field f = asrInputField;
            if (f != null) return f.getBoolean(null);
            if (keyboardJniInstance != null) {
                return XposedHelpers.getBooleanField(keyboardJniInstance, "isAsrInput");
            }
        } catch (Throwable ignored) {
        }
        return false;
    }

    // =====================================================================
    // Metadata Array Synchronization
    // =====================================================================

    private static int pickNormalTypeSeed(Object typesObj) {
        if (typesObj == null || !typesObj.getClass().isArray()
                || typesObj.getClass().getComponentType() != int.class) {
            return 1;
        }
        int len = Array.getLength(typesObj);
        for (int i = 0; i < len; ++i) {
            if (Array.getInt(typesObj, i) == 1) return 1;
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
        if (origObj == null || !origObj.getClass().isArray()
                || origObj.getClass().getComponentType() != int.class) {
            return origObj;
        }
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
        if (origObj == null || !origObj.getClass().isArray()
                || origObj.getClass().getComponentType() != int.class) {
            return origObj;
        }
        int srcLen = Array.getLength(origObj);
        int[] dst = new int[items.length];
        for (int i = 0; i < items.length; ++i) {
            int idx = items[i].nativeIndex;
            dst[i] = (idx >= 0 && idx < srcLen) ? Array.getInt(origObj, idx) : customDefault;
        }
        return dst;
    }

    private static Object remapOffsetsArray(Object origObj, int count) {
        if (origObj == null || !origObj.getClass().isArray()
                || origObj.getClass().getComponentType() != int.class) {
            return origObj;
        }
        int srcLen = Array.getLength(origObj);
        int tail = srcLen > 0 ? Array.getInt(origObj, srcLen - 1) : 0;
        int[] dst = new int[count + 1];
        for (int i = 0; i <= count; ++i) {
            dst[i] = tail;
        }
        return dst;
    }

    // =====================================================================
    // State Management
    // =====================================================================

    private static void armPendingClick(String text) {
        pendingClickText = text != null ? text : "";
        pendingClickAt = System.currentTimeMillis();
    }

    private static void disarmPendingClick() {
        pendingClickText = "";
        pendingClickAt = 0L;
    }

    private static void clearMergedSnapshot() {
        lastPage = null;
        lastCode = "";
        lastEngineFirst = "";
    }

    private static void resetPartialSelection() {
        pendingPartialClick = false;
        inPartialSelection = false;
        clickedCodeLen = 0;
    }

    private static void clearAllState(boolean resetCore) {
        clearMergedSnapshot();
        resetPartialSelection();
        barCode = "";
        barWords = null;
        origWords = null;
        spaceArmed = false;
        DoumaOverlayController.hide();
        if (resetCore) {
            DoumaCore engine = core;
            if (engine != null) engine.reset();
        }
    }

    // =====================================================================
    // Shared profile loading and Android-only preferences
    // =====================================================================

    static File[] profileDirs() {
        DoumaCore.loadNativeLibrary(modulePath, hostDataDir);
        return candidateConfigDirs();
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
        return new File[]{externalDir, privateDir};
    }

    private static String computeConfigStamp(File[] dirs) {
        StringBuilder sb = new StringBuilder();
        String[] names = {"config.properties", "code_table.txt", "custom_entries.txt", "aux1.tsv", "scheme.ini"};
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
        if (dirs[1] != null) {
            String name = DoumaCore.activeProfile(dirs[1].getPath());
            sb.append("active=").append(name);
            if (name != null && !name.isEmpty()) {
                File selected = new File(dirs[1], "profiles/p-" + name);
                for (String file : names) {
                    File f = new File(selected, file);
                    sb.append(':').append(f.lastModified()).append(':').append(f.length());
                }
            }
        }
        return sb.toString();
    }

    static byte[][] profileData(DoumaProfileFiles files) throws Exception {
        byte[] table = readOptional(files.tableDir, "code_table.txt");
        byte[] aux = readOptional(files.rulesDir, "aux1.tsv");
        byte[] rules = readOptional(files.rulesDir, "scheme.ini");
        byte[] custom = readOptional(files.customDir, "custom_entries.txt");
        if (files.tableDir == null) {
            table = readBuiltinAsset("assets/douma/code_table.txt");
            if (aux == null) aux = readBuiltinAsset("assets/douma/aux1.tsv");
        }
        return new byte[][]{table, aux, rules, custom};
    }

    private static void maybeCheckHotReload() {
        long now = System.currentTimeMillis();
        if (now >= lastReloadCheckAt && now - lastReloadCheckAt < RELOAD_CHECK_INTERVAL_MS) return;
        lastReloadCheckAt = now;
        loader.execute(() -> tryLoadOrReloadTable(false));
    }

    private static synchronized void tryLoadOrReloadTable(boolean initial) {
        try {
            File[] dirs = candidateConfigDirs();
            String stamp = computeConfigStamp(dirs);
            if (!initial && stamp.equals(loadedStamp)) {
                return;
            }

            Properties props = loadProperties(dirs);
            boolean newEnabled = Boolean.parseBoolean(props.getProperty("enabled", "true").trim());
            boolean newSingleChar = Boolean.parseBoolean(props.getProperty("single_char", "false").trim());
            int pageSize = DEFAULT_PAGE_SIZE;
            try {
                int parsed = Integer.parseInt(props.getProperty("page_size", String.valueOf(DEFAULT_PAGE_SIZE)).trim());
                if (parsed >= 4 && parsed <= 64) pageSize = parsed;
            } catch (NumberFormatException ignored) {
            }

            String name = dirs[1] == null ? "" : DoumaCore.activeProfile(dirs[1].getPath());
            DoumaProfileFiles files = new DoumaProfileFiles(dirs[0], dirs[1], name);
            byte[][] data = profileData(files);
            long[] report = new long[3];
            String cachePath = hostDataDir == null || hostDataDir.isEmpty() ? null
                    : new File(hostDataDir, "cache/douma/dictionary.bin").getAbsolutePath();
            DoumaCore next = new DoumaCore(data[0], data[1], data[2], data[3], pageSize,
                    newSingleChar, report, cachePath);
            if (!stamp.equals(computeConfigStamp(dirs))) {
                next.close();
                return;
            }
            Replacement unused = pending.getAndSet(new Replacement(next, newEnabled));
            if (unused != null) unused.engine.close();
            if (initial) publishProfile();
            loadedStamp = stamp;
            Log.i(TAG, "Loaded profile " + (files.tableDir == null ? "builtin" : files.tableDir)
                    + " custom=" + files.customDir
                    + ": accepted=" + report[0] + " skipped=" + report[1] + " cacheHit=" + report[2]);
        } catch (Throwable t) {
            Log.e(TAG, "Failed to load code table", t);
        }
    }

    private static Properties loadProperties(File[] dirs) {
        Properties props = new Properties();
        // Device settings retain private precedence, independent of dictionary priority.
        for (File dir : dirs) {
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

    private static byte[] readOptional(File dir, String name) throws Exception {
        if (dir == null) return null;
        File file = new File(dir, name);
        if (!file.exists()) return null;
        try (FileInputStream in = new FileInputStream(file)) {
            return readBytes(in);
        }
    }

    static byte[] readBuiltinAsset(String entryName) {
        if (modulePath != null && !modulePath.isEmpty()) {
            byte[] fromZip = readAssetFromApk(modulePath, entryName);
            if (fromZip != null) return fromZip;
        }
        ClassLoader cl = DoumaXposedEntry.class.getClassLoader();
        if (cl != null) {
            try (InputStream in = cl.getResourceAsStream(entryName)) {
                if (in != null) return readBytes(in);
            } catch (Throwable ignored) {
            }
        }
        return null;
    }

    private static byte[] readAssetFromApk(String apkPath, String entryName) {
        try (ZipFile zip = new ZipFile(apkPath)) {
            ZipEntry entry = zip.getEntry(entryName);
            if (entry == null) return null;
            try (InputStream in = zip.getInputStream(entry)) {
                return readBytes(in);
            }
        } catch (Throwable ignored) {
            return null;
        }
    }

    private static byte[] readBytes(InputStream in) throws Exception {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[16384];
        int n;
        while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        return out.toByteArray();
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

    // =====================================================================
    // String & Reflection Utilities
    // =====================================================================

    private static String normalizeCode(String s) {
        if (s == null) return "";
        StringBuilder sb = new StringBuilder(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '\'' || c == '\u2019' || c == ' ' || c == '\u00a0' || c == '\t') continue;
            sb.append(Character.toLowerCase(c));
        }
        return sb.toString();
    }

    private static boolean isAsciiLetters(String s) {
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < 'a' || c > 'z') return false;
        }
        return !s.isEmpty();
    }

    private static boolean containsHan(String text) {
        for (int i = 0; i < text.length(); i++) {
            char c = text.charAt(i);
            if ((c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF)) return true;
        }
        return false;
    }

    private static Method findMethod(Class<?> owner, String name, Class<?>... params) {
        try {
            Method m = owner.getDeclaredMethod(name, params);
            m.setAccessible(true);
            return m;
        } catch (Throwable ignored) {
            return null;
        }
    }
}
