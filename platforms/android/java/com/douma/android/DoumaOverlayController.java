package com.douma.android;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.widget.TextView;

import java.lang.ref.WeakReference;
import java.lang.reflect.Method;

import de.robv.android.xposed.XC_MethodHook;
import de.robv.android.xposed.XposedBridge;

/**
 * Manages the touch overlay candidate keys ("2" / "3") drawn over Doubao IME's bottom row
 * while composing candidates are visible.
 *
 * - Supports Pinyin 26-key, Shuangpin, Pinyin 9-key, English 26-key, and Wubi boards.
 * - Matches Doubao's 3 bottom-row 26-key layout styles, 9-key geometry, dynamic keyboard height,
 *   light/dark skin colors, Qihei typeface, press state, and key click/haptic feedback.
 * - Automatically hides when committing, expanding more candidates, opening ToolboxKeyboardView,
 *   switching keyboards, clearing composition, or hiding the IME window.
 */
public final class DoumaOverlayController {
    private static final String TAG = "DoumaAndroid";
    private static final String KEYBOARD_VIEW = "com.bytedance.android.input.keyboard.KeyboardView";
    private static final String SETTINGS_CONFIG_NEXT =
            "com.bytedance.android.input.common.SettingsConfigNext";
    // R.string.xxx_number_symbol_key_style in Doubao 1.5.10.
    private static final int RES_NUMBER_SYMBOL_STYLE_KEY = 2131821261;

    public interface HostBridge {
        int currentCandidateCount();
        void onOverlayCandidateClicked(int slotIndex0Based);
    }

    private static final Handler UI = new Handler(Looper.getMainLooper());

    private static volatile Class<?> keyboardJniClass;
    private static volatile String hostDataDir;
    private static volatile HostBridge hostBridge;
    private static volatile WeakReference<View> kbViewRef;

    private static View overlayBtnLeft;
    private static View overlayBtnRight;
    private static volatile boolean appliedSwap23 = false;
    private static volatile boolean suppressed = true;
    private static volatile boolean toolboxPanelVisible = false;
    private static volatile int shownCount = 0;

    // Last touch coordinates inside KeyboardView (used to detect bottom-right Enter key taps).
    private static volatile long lastKbTouchAt = 0L;
    private static volatile float lastKbTouchX = 0f;
    private static volatile float lastKbTouchY = 0f;
    private static volatile int lastKbTouchW = 0;
    private static volatile int lastKbTouchH = 0;

    // Cached reflection handles.
    private static volatile Method getKeyboardJniMethod;
    private static volatile Method getCurrentKbdTypeMethod;
    private static volatile Method playKeyClickMethod;

    // Cached layout style & styling.
    private static volatile int cachedLayoutStyle = -1;
    private static volatile long cachedLayoutStyleAt = 0L;
    private static volatile int bgColor = 0xFFFFFFFF;
    private static volatile int pressedColor = 0xFFBDC2C8;
    private static volatile int textColor = 0xFF000000;
    private static volatile Typeface overlayTypeface;

    private static final Runnable WATCHDOG = new Runnable() {
        @Override
        public void run() {
            try {
                int expected = desiredCount();
                if (expected != shownCount) {
                    requestUpdate(expected);
                    return;
                }
                if (shownCount >= 2) {
                    applyNow();
                }
            } catch (Throwable ignored) {
            }
        }
    };

    private DoumaOverlayController() {
    }

    public static void install(ClassLoader loader, Class<?> kbJniCls, String dataDir, HostBridge bridge) {
        keyboardJniClass = kbJniCls;
        hostDataDir = dataDir;
        hostBridge = bridge;
        hookKeyboardView(loader);
        hookToolboxPanel();
    }

    public static boolean isRecentEnterKeyTap(long now) {
        return lastKbTouchAt > 0
                && (now - lastKbTouchAt <= 600L)
                && lastKbTouchW > 0
                && lastKbTouchH > 0
                && lastKbTouchX > lastKbTouchW * 0.85f
                && lastKbTouchY > lastKbTouchH * 0.72f;
    }

    public static void onSnapshotAvailable(int candidateCount) {
        suppressed = false;
        requestUpdate(candidateCount);
    }

    public static void refreshFromSettings() {
        if (suppressed) return;
        requestUpdate(desiredCount());
    }

    public static void hide() {
        suppressed = true;
        shownCount = 0;
        UI.removeCallbacks(WATCHDOG);
        UI.post(new Runnable() {
            @Override
            public void run() {
                applyNow();
            }
        });
    }

    private static void hookKeyboardView(ClassLoader loader) {
        try {
            Class<?> kv = Class.forName(KEYBOARD_VIEW, false, loader);
            XposedBridge.hookAllConstructors(kv, new XC_MethodHook() {
                @Override
                protected void afterHookedMethod(MethodHookParam param) {
                    if (param.thisObject instanceof View) {
                        kbViewRef = new WeakReference<>((View) param.thisObject);
                    }
                }
            });
            XposedBridge.hookAllMethods(kv, "onTouchEvent", new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    try {
                        if (param.thisObject instanceof View) {
                            View v = (View) param.thisObject;
                            kbViewRef = new WeakReference<>(v);
                            if (param.args != null && param.args.length > 0
                                    && param.args[0] instanceof MotionEvent) {
                                MotionEvent ev = (MotionEvent) param.args[0];
                                int action = ev.getActionMasked();
                                if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_UP) {
                                    lastKbTouchAt = System.currentTimeMillis();
                                    lastKbTouchX = ev.getX();
                                    lastKbTouchY = ev.getY();
                                    lastKbTouchW = v.getWidth();
                                    lastKbTouchH = v.getHeight();
                                }
                            }
                        }
                    } catch (Throwable ignored) {
                    }
                }
            });
            XposedBridge.hookAllMethods(kv, "onVisibilityChanged", new XC_MethodHook() {
                @Override
                protected void afterHookedMethod(MethodHookParam param) {
                    if (param.thisObject instanceof View) {
                        View v = (View) param.thisObject;
                        if (v.getVisibility() != View.VISIBLE || !v.isShown()) {
                            hide();
                        }
                    }
                }
            });
            XposedBridge.hookAllMethods(kv, "onWindowVisibilityChanged", new XC_MethodHook() {
                @Override
                protected void afterHookedMethod(MethodHookParam param) {
                    if (param.args != null && param.args.length > 0
                            && param.args[0] instanceof Integer
                            && ((Integer) param.args[0]) != View.VISIBLE) {
                        hide();
                    }
                }
            });
            XposedBridge.hookAllMethods(kv, "onDetachedFromWindow", new XC_MethodHook() {
                @Override
                protected void afterHookedMethod(MethodHookParam param) {
                    hide();
                }
            });
            XposedBridge.hookAllMethods(kv, "onSizeChanged", new XC_MethodHook() {
                @Override
                protected void afterHookedMethod(MethodHookParam param) {
                    if (!suppressed && shownCount >= 2) {
                        requestUpdate(shownCount);
                    }
                }
            });
            Log.i(TAG, "Installed KeyboardView overlay hooks");
        } catch (Throwable t) {
            Log.w(TAG, "KeyboardView hook failed: " + t.getMessage());
        }
    }

    private static void hookToolboxPanel() {
        try {
            XposedBridge.hookAllMethods(View.class, "setVisibility", new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    try {
                        Object self = param.thisObject;
                        if (self == null || param.args == null || param.args.length < 1
                                || !(param.args[0] instanceof Integer)) {
                            return;
                        }
                        String name = self.getClass().getName();
                        if (!name.contains("ToolboxKeyboardView")) return;
                        int vis = (Integer) param.args[0];
                        if (vis == View.VISIBLE) {
                            toolboxPanelVisible = true;
                            hide();
                        } else if (vis == View.GONE || vis == View.INVISIBLE) {
                            toolboxPanelVisible = false;
                        }
                    } catch (Throwable ignored) {
                    }
                }
            });
        } catch (Throwable t) {
            Log.w(TAG, "Toolbox panel hook failed: " + t.getMessage());
        }
    }

    private static Context currentContext() {
        View kb = kbViewRef != null ? kbViewRef.get() : null;
        return kb != null ? kb.getContext() : null;
    }

    private static boolean isOverlayEnabled() {
        return DoumaAndroidPrefs.isOverlayEnabledFast(currentContext(), hostDataDir);
    }

    private static boolean isSwap23Enabled() {
        return DoumaAndroidPrefs.isOverlaySwap23Fast(currentContext(), hostDataDir);
    }

    private static int desiredCount() {
        if (suppressed || toolboxPanelVisible || !isOverlayEnabled() || !isAllowedBoard()) {
            return 0;
        }
        HostBridge b = hostBridge;
        return b != null ? b.currentCandidateCount() : 0;
    }

    private static void requestUpdate(int count) {
        if (count >= 2 && (suppressed || toolboxPanelVisible || !isOverlayEnabled() || !isAllowedBoard())) {
            count = 0;
        }
        shownCount = count;
        UI.removeCallbacks(WATCHDOG);
        UI.post(new Runnable() {
            @Override
            public void run() {
                applyNow();
            }
        });
    }

    private static int currentBoardType() {
        try {
            Class<?> kc = keyboardJniClass;
            if (kc == null) return -1;
            Method gi = getKeyboardJniMethod;
            if (gi == null) {
                gi = kc.getDeclaredMethod("getKeyboardJni");
                gi.setAccessible(true);
                getKeyboardJniMethod = gi;
            }
            Object inst = gi.invoke(null);
            Method m = getCurrentKbdTypeMethod;
            if (m == null) {
                m = kc.getDeclaredMethod("getCurrentKbdType");
                m.setAccessible(true);
                getCurrentKbdTypeMethod = m;
            }
            Object r = m.invoke(inst);
            return r instanceof Integer ? (Integer) r : -1;
        } catch (Throwable ignored) {
            return -1;
        }
    }

    /** Allowed InputBoardType ordinals: kPinyin26=0, kPinyin9=1, kEnglish26=2, kWubi=7. */
    private static boolean isAllowedBoard() {
        int bt = currentBoardType();
        if (bt < 0) return true;
        return bt == 0 || bt == 1 || bt == 2 || bt == 7;
    }

    private static int keyboardLayoutStyle(Context ctx) {
        long now = System.currentTimeMillis();
        if (cachedLayoutStyle >= 0 && now - cachedLayoutStyleAt < 1000L) {
            return cachedLayoutStyle;
        }
        int style = 0;
        try {
            if (ctx != null) {
                String key = ctx.getString(RES_NUMBER_SYMBOL_STYLE_KEY);
                Class<?> sc = Class.forName(SETTINGS_CONFIG_NEXT, false, ctx.getClassLoader());
                Method d = sc.getDeclaredMethod("d", String.class);
                d.setAccessible(true);
                Object val = d.invoke(null, key);
                if (val instanceof Integer) style = (Integer) val;
            }
        } catch (Throwable ignored) {
        }
        if (style < 0 || style > 2) style = 0;
        cachedLayoutStyle = style;
        cachedLayoutStyleAt = now;
        return style;
    }

    private static void applyNow() {
        try {
            int count = shownCount;
            View kb = kbViewRef != null ? kbViewRef.get() : null;
            if (kb == null) return;
            if (suppressed || toolboxPanelVisible || !isOverlayEnabled() || !isAllowedBoard()) {
                count = 0;
            }
            if (!kb.isShown() || kb.getWindowVisibility() != View.VISIBLE) {
                count = 0;
            }
            ViewParent vp = kb.getParent();
            if (!(vp instanceof ViewGroup)) return;
            ViewGroup parent = (ViewGroup) vp;

            if (count < 2) {
                if (overlayBtnLeft != null) overlayBtnLeft.setVisibility(View.GONE);
                if (overlayBtnRight != null) overlayBtnRight.setVisibility(View.GONE);
                UI.removeCallbacks(WATCHDOG);
                return;
            }

            boolean swap = isSwap23Enabled();
            if (overlayBtnLeft == null || overlayBtnRight == null || appliedSwap23 != swap) {
                detachQuietly(overlayBtnLeft);
                detachQuietly(overlayBtnRight);
                overlayBtnLeft = createButton(parent.getContext(), swap ? "3" : "2", swap ? 2 : 1);
                overlayBtnRight = createButton(parent.getContext(), swap ? "2" : "3", swap ? 1 : 2);
                appliedSwap23 = swap;
            }

            ensureAttached(parent, overlayBtnLeft);
            ensureAttached(parent, overlayBtnRight);
            try {
                overlayBtnLeft.bringToFront();
                overlayBtnRight.bringToFront();
            } catch (Throwable ignored) {
            }

            int kw = kb.getWidth();
            int kh = kb.getHeight();
            if (kw <= 0 || kh <= 0) {
                UI.removeCallbacks(WATCHDOG);
                UI.postDelayed(WATCHDOG, 200L);
                return;
            }

            // Bottom-row geometry calibrated across Doubao's keyboard height range (700..1305 px).
            int rowTop = (int) Math.round(kh * 0.745) + 56 - 3;
            int rowBottom = kh - 20 + 3;
            int fullH = Math.max(48, rowBottom - rowTop);
            float vScale = fullH / 154f;

            float baseBh;
            if (fullH <= 108f) {
                baseBh = 110f;
            } else if (fullH <= 154f) {
                baseBh = 110f + (fullH - 108f) * (149f - 110f) / (154f - 108f);
            } else if (fullH <= 263f) {
                baseBh = 149f + (fullH - 154f) * (257f - 149f) / (263f - 154f);
            } else {
                baseBh = 257f + (fullH - 263f) * (257f - 149f) / (263f - 154f);
            }

            int board = currentBoardType();
            int style = keyboardLayoutStyle(kb.getContext());
            int bh;
            float cyUse;
            if (board == 1) {
                bh = Math.max(44, Math.round(baseBh * (158f / 149f)));
                cyUse = (rowBottom - 2.25f * vScale) - bh / 2f;
            } else {
                bh = Math.max(44, Math.round(baseBh));
                cyUse = (rowBottom - 1.5f * vScale) - bh / 2f;
            }

            float cxLeft;
            float cxRight;
            int bwLeft;
            int bwRight;
            if (board == 1) {
                // Pinyin 9-key bottom row ("123" and "中/英").
                cxLeft = kw * 0.2504167f;
                bwLeft = Math.max(44, Math.round(kw * 0.113333f));
                cxRight = kw * 0.748750f;
                bwRight = Math.max(44, Math.round(kw * 0.113333f));
            } else if (style == 2) {
                // Split comma / period keys.
                cxLeft = Math.round(kw * 0.3021f);
                bwLeft = Math.max(44, Math.round(kw * 0.0850f));
                cxRight = Math.round(kw * 0.6963f);
                bwRight = Math.max(44, Math.round(kw * 0.0850f));
            } else if (style == 1) {
                // Split number / symbol keys.
                cxLeft = Math.round(kw * 0.3029f);
                bwLeft = Math.max(44, Math.round(kw * 0.0850f));
                cxRight = Math.round(kw * 0.7100f);
                bwRight = Math.max(44, Math.round(kw * 0.1108f));
            } else {
                // Default merged number/symbol layout.
                cxLeft = Math.round(kw * 0.2546f);
                bwLeft = Math.max(44, Math.round(kw * 0.0917f));
                cxRight = Math.round(kw * 0.7317f);
                bwRight = Math.max(44, Math.round(kw * 0.0942f));
            }

            float radius = 20f * vScale;
            layoutButton(overlayBtnLeft, kb, cxLeft, cyUse, bwLeft, bh, radius);
            layoutButton(overlayBtnRight, kb, cxRight, cyUse, bwRight, bh, radius);
            updateVisualStyle(kb);

            // When swapped (Left=3, Right=2), show key "2" when count >= 2 and key "3" when count >= 3.
            if (swap) {
                overlayBtnLeft.setVisibility(count >= 3 ? View.VISIBLE : View.GONE);
                overlayBtnRight.setVisibility(count >= 2 ? View.VISIBLE : View.GONE);
            } else {
                overlayBtnLeft.setVisibility(count >= 2 ? View.VISIBLE : View.GONE);
                overlayBtnRight.setVisibility(count >= 3 ? View.VISIBLE : View.GONE);
            }

            UI.removeCallbacks(WATCHDOG);
            UI.postDelayed(WATCHDOG, 300L);
        } catch (Throwable t) {
            Log.e(TAG, "applyOverlayNow error", t);
        }
    }

    private static View createButton(Context ctx, String label, final int candidateSlot0Based) {
        TextView tv = new TextView(ctx);
        tv.setText(label);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        tv.setTextColor(textColor);
        tv.setGravity(Gravity.CENTER);
        GradientDrawable bg = new GradientDrawable();
        bg.setShape(GradientDrawable.RECTANGLE);
        bg.setCornerRadius(14f);
        bg.setColor(bgColor);
        tv.setBackground(bg);
        tv.setClickable(true);
        tv.setFocusable(false);

        tv.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                HostBridge bridge = hostBridge;
                if (bridge != null) {
                    bridge.onOverlayCandidateClicked(candidateSlot0Based);
                }
            }
        });
        tv.setOnTouchListener(new View.OnTouchListener() {
            @Override
            public boolean onTouch(final View v, MotionEvent ev) {
                try {
                    if (ev != null) {
                        int action = ev.getActionMasked();
                        if (action == MotionEvent.ACTION_DOWN) {
                            setPressedColor(v, true);
                            playKeyFeedback();
                        } else if (action == MotionEvent.ACTION_UP
                                || action == MotionEvent.ACTION_CANCEL) {
                            setPressedColor(v, false);
                            v.post(new Runnable() {
                                @Override
                                public void run() {
                                    setPressedColor(v, false);
                                }
                            });
                        }
                    }
                } catch (Throwable ignored) {
                }
                return false;
            }
        });
        return tv;
    }

    private static void detachQuietly(View v) {
        if (v == null) return;
        try {
            ViewParent p = v.getParent();
            if (p instanceof ViewGroup) ((ViewGroup) p).removeView(v);
        } catch (Throwable ignored) {
        }
    }

    private static void ensureAttached(ViewGroup parent, View btn) {
        if (parent == null || btn == null) return;
        ViewParent cur = btn.getParent();
        if (cur == parent) return;
        detachQuietly(btn);
        try {
            parent.addView(btn, new ViewGroup.LayoutParams(1, 1));
        } catch (Throwable ignored) {
        }
    }

    private static void layoutButton(View btn, View kb, float cxLocal, float cyLocal,
                                     int bw, int bh, float radius) {
        ViewGroup.LayoutParams lp = btn.getLayoutParams();
        if (lp != null) {
            lp.width = bw;
            lp.height = bh;
            btn.setLayoutParams(lp);
        }
        float cx = kb.getLeft() + cxLocal;
        float cy = kb.getTop() + cyLocal;
        btn.setX(cx - bw / 2f);
        btn.setY(cy - bh / 2f);
        Drawable bg = btn.getBackground();
        if (bg instanceof GradientDrawable) {
            ((GradientDrawable) bg).setCornerRadius(radius);
        }
    }

    private static void updateVisualStyle(View kb) {
        boolean dark = false;
        try {
            int mode = kb.getContext().getResources().getConfiguration().uiMode
                    & Configuration.UI_MODE_NIGHT_MASK;
            dark = (mode == Configuration.UI_MODE_NIGHT_YES);
        } catch (Throwable ignored) {
        }
        bgColor = dark ? 0xFF737373 : 0xFFFFFFFF;
        pressedColor = dark ? 0xFF4D4D4D : 0xFFBDC2C8;
        textColor = dark ? 0xFFF8F8F8 : 0xFF000000;

        if (overlayTypeface == null) {
            try {
                Class<?> kv = Class.forName(KEYBOARD_VIEW, false, kb.getClass().getClassLoader());
                Method m = kv.getDeclaredMethod("getQiheiTypeface");
                m.setAccessible(true);
                Object tf = m.invoke(null);
                if (tf instanceof Typeface) {
                    Typeface base = (Typeface) tf;
                    if (Build.VERSION.SDK_INT >= 28) {
                        try {
                            overlayTypeface = Typeface.create(base, 380, false);
                        } catch (Throwable ignored) {
                            overlayTypeface = base;
                        }
                    } else {
                        overlayTypeface = base;
                    }
                }
            } catch (Throwable ignored) {
            }
        }

        float textPx = kb.getHeight() > 0 ? kb.getHeight() * 0.070f : 0f;
        for (View v : new View[]{overlayBtnLeft, overlayBtnRight}) {
            if (v == null) continue;
            if (v instanceof TextView) {
                TextView tv = (TextView) v;
                tv.setTextColor(textColor);
                if (overlayTypeface != null) tv.setTypeface(overlayTypeface);
                if (textPx > 0f) tv.setTextSize(TypedValue.COMPLEX_UNIT_PX, textPx);
            }
            Drawable bg = v.getBackground();
            if (bg instanceof GradientDrawable) {
                ((GradientDrawable) bg).setColor(bgColor);
            }
        }
    }

    private static void setPressedColor(View v, boolean pressed) {
        if (v == null) return;
        Drawable bg = v.getBackground();
        if (bg instanceof GradientDrawable) {
            ((GradientDrawable) bg).setColor(pressed ? pressedColor : bgColor);
        }
    }

    private static void playKeyFeedback() {
        try {
            Class<?> kc = keyboardJniClass;
            if (kc == null) return;
            Method m = playKeyClickMethod;
            if (m == null) {
                m = kc.getDeclaredMethod("PlayKeyClick", int.class, int.class);
                m.setAccessible(true);
                playKeyClickMethod = m;
            }
            m.invoke(null, 2, 1);
        } catch (Throwable ignored) {
        }
    }
}
