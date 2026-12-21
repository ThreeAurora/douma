package com.douma.android;

import android.animation.ValueAnimator;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import de.robv.android.xposed.XC_MethodHook;
import de.robv.android.xposed.XposedBridge;

/**
 * Injects Android-only Doubao-styled settings cards into Doubao IME's Settings -> About page:
 * 1) Touch candidate overlay keys "2 / 3" (master toggle + Left-2/Right-3 vs Left-3/Right-2)
 * 2) Android compatibility optimizations (MIUI typeface cache + optional SMS-login fallback)
 *
 * The profile card opens the same scheme and personal dictionary format as Windows.
 */
public final class DoumaAboutUi {
    private static final String TAG = "DoumaAndroid";
    private static final String ABOUT_FRAGMENT =
            "com.bytedance.android.input.fragment.settings.AboutFragment";
    private static final int ABOUT_VERSION_ITEM_ID = 2131362542;

    private static final Handler UI = new Handler(Looper.getMainLooper());
    private static volatile Context appCtxStatic;
    private static volatile Runnable onPrefsChanged;

    public interface OnToggle {
        void onToggle(boolean checked);
    }

    private DoumaAboutUi() {
    }

    public static void install(ClassLoader loader, Runnable changedCallback) {
        onPrefsChanged = changedCallback;
        try {
            Class<?> aboutCls = Class.forName(ABOUT_FRAGMENT, false, loader);
            XposedBridge.hookAllMethods(aboutCls, "onCreateView", new XC_MethodHook() {
                @Override
                protected void afterHookedMethod(MethodHookParam param) {
                    try {
                        Object result = param.getResult();
                        if (result instanceof View) {
                            injectCards((View) result);
                        }
                    } catch (Throwable t) {
                        Log.e(TAG, "Failed to inject Douma Android cards in AboutFragment", t);
                    }
                }
            });
            Log.i(TAG, "Installed AboutFragment Android settings UI hook");
        } catch (Throwable t) {
            Log.w(TAG, "AboutFragment not found or hook failed: " + t.getMessage());
        }
    }

    private static void injectCards(View root) {
        Context ctx = root.getContext();
        if (ctx == null) return;
        appCtxStatic = ctx.getApplicationContext();

        View anchor = root.findViewById(ABOUT_VERSION_ITEM_ID);
        if (anchor == null) anchor = findVersionItem(root);
        if (anchor == null || !(anchor.getParent() instanceof ViewGroup)) return;

        ViewGroup parent = (ViewGroup) anchor.getParent();
        if (parent.findViewWithTag("douma_overlay_card") != null) return;

        float d = ctx.getResources().getDisplayMetrics().density;
        boolean dark = isDark(ctx);

        View overlayCard = buildOverlayCard(ctx, d, dark);
        View compatCard = buildCompatCard(ctx, d, dark);

        LinearLayout dictionary = makeCard(ctx, d, dark, "douma_profile_card");
        dictionary.addView(makeTitle(ctx, dark, "豆码 · 方案与个人词库"));
        dictionary.addView(makeSubtitle(ctx, d, dark, "导入、切换或导出方案，编辑个人词条"));
        dictionary.setOnClickListener(v -> DoumaProfileUi.open(ctx));
        insertAfter(parent, anchor, dictionary, d);
        insertAfter(parent, dictionary, overlayCard, d);
        insertAfter(parent, overlayCard, compatCard, d);
    }

    private static View buildOverlayCard(final Context ctx, final float d, final boolean dark) {
        DoumaAndroidPrefs.Prefs p = DoumaAndroidPrefs.load(ctx);
        LinearLayout card = makeCard(ctx, d, dark, "douma_overlay_card");

        LinearLayout row1 = new LinearLayout(ctx);
        row1.setOrientation(LinearLayout.HORIZONTAL);
        row1.setGravity(Gravity.CENTER_VERTICAL);

        LinearLayout col = new LinearLayout(ctx);
        col.setOrientation(LinearLayout.VERTICAL);
        col.addView(makeTitle(ctx, dark, "快捷候选键 2 / 3"));
        col.addView(makeSubtitle(ctx, d, dark,
                "输入时在底排覆盖「2」「3」直接选第 2 / 第 3 候选（支持 26 键、双拼、九键、英文、五笔）。"));
        row1.addView(col, new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        final LinearLayout optRow = new LinearLayout(ctx);
        optRow.setOrientation(LinearLayout.HORIZONTAL);
        optRow.setGravity(Gravity.CENTER_VERTICAL);
        optRow.setPadding(0, Math.round(10f * d), 0, 0);

        TextView optLabel = new TextView(ctx);
        optLabel.setText("左右布局");
        optLabel.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        optLabel.setTextColor(dark ? 0xFF8E8E93 : 0xFF8A8A8A);
        optRow.addView(optLabel);

        final TextView pillL23 = makePill(ctx, "左2右3", d);
        final TextView pillL32 = makePill(ctx, "左3右2", d);
        LinearLayout.LayoutParams plp1 = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        plp1.leftMargin = Math.round(12f * d);
        optRow.addView(pillL23, plp1);
        LinearLayout.LayoutParams plp2 = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        plp2.leftMargin = Math.round(8f * d);
        optRow.addView(pillL32, plp2);

        final boolean[] swap = new boolean[]{p.overlaySwap23};
        final Runnable refreshPills = new Runnable() {
            @Override
            public void run() {
                applyPillState(pillL23, !swap[0], dark);
                applyPillState(pillL32, swap[0], dark);
            }
        };
        pillL23.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                swap[0] = false;
                refreshPills.run();
                saveFlagAsync(ctx, DoumaAndroidPrefs.KEY_OVERLAY_SWAP23, false, null);
            }
        });
        pillL32.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                swap[0] = true;
                refreshPills.run();
                saveFlagAsync(ctx, DoumaAndroidPrefs.KEY_OVERLAY_SWAP23, true, null);
            }
        });
        refreshPills.run();
        optRow.setVisibility(p.overlayEnabled ? View.VISIBLE : View.GONE);

        View masterSwitch = makeToggleSwitch(ctx, p.overlayEnabled, dark, new OnToggle() {
            @Override
            public void onToggle(boolean checked) {
                optRow.setVisibility(checked ? View.VISIBLE : View.GONE);
                saveFlagAsync(ctx, DoumaAndroidPrefs.KEY_OVERLAY_ENABLED, checked, null);
            }
        });
        LinearLayout.LayoutParams swLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        swLp.leftMargin = Math.round(8f * d);
        row1.addView(masterSwitch, swLp);

        card.addView(row1);
        card.addView(optRow);
        return card;
    }

    private static View buildCompatCard(final Context ctx, final float d, final boolean dark) {
        DoumaAndroidPrefs.Prefs p = DoumaAndroidPrefs.load(ctx);
        LinearLayout card = makeCard(ctx, d, dark, "douma_compat_card");

        card.addView(makeTitle(ctx, dark, "豆码 Android 兼容优化"));
        card.addView(makeSubtitle(ctx, d, dark, "仅作用于本机豆包输入法，修改后重启输入法生效。"));

        LinearLayout swRow1 = makeLabeledSwitchRow(ctx, d, dark,
                "MIUI / HyperOS 字体回退缓存",
                "缓存 miui.util.TypefaceHelper 回退字体，减少滑动与打字掉帧。",
                p.typefaceCache, new OnToggle() {
                    @Override
                    public void onToggle(boolean checked) {
                        saveFlagAsync(ctx, DoumaAndroidPrefs.KEY_TYPEFACE_CACHE, checked,
                                "MIUI 字体缓存已" + (checked ? "开启" : "关闭") + "（重启输入法生效）");
                    }
                });
        card.addView(swRow1);

        LinearLayout swRow2 = makeLabeledSwitchRow(ctx, d, dark,
                "短信验证码登录兜底",
                "隐藏豆包 App 一键登录入口，便于 NPatch 重签名整合版使用手机号登录。",
                p.forceSmsLogin, new OnToggle() {
                    @Override
                    public void onToggle(boolean checked) {
                        saveFlagAsync(ctx, DoumaAndroidPrefs.KEY_FORCE_SMS_LOGIN, checked,
                                "短信登录兜底已" + (checked ? "开启" : "关闭") + "（重启输入法生效）");
                    }
                });
        card.addView(swRow2);

        return card;
    }

    private static LinearLayout makeLabeledSwitchRow(Context ctx, float d, boolean dark,
                                                     String title, String sub,
                                                     boolean checked, OnToggle listener) {
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(0, Math.round(12f * d), 0, 0);

        LinearLayout col = new LinearLayout(ctx);
        col.setOrientation(LinearLayout.VERTICAL);
        TextView tvTitle = new TextView(ctx);
        tvTitle.setText(title);
        tvTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        tvTitle.setTextColor(dark ? 0xFFEDEDED : 0xFF1A1A1A);
        col.addView(tvTitle);
        col.addView(makeSubtitle(ctx, d, dark, sub));
        row.addView(col, new LinearLayout.LayoutParams(
                0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));

        View sw = makeToggleSwitch(ctx, checked, dark, listener);
        LinearLayout.LayoutParams swLp = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        swLp.leftMargin = Math.round(8f * d);
        row.addView(sw, swLp);
        return row;
    }

    private static void saveFlagAsync(final Context ctx, final String key, final boolean value,
                                      final String toastMsg) {
        new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    Context cx = appCtxStatic != null ? appCtxStatic : ctx.getApplicationContext();
                    DoumaAndroidPrefs.update(cx, key, value);
                    Runnable cb = onPrefsChanged;
                    if (cb != null) {
                        try { cb.run(); } catch (Throwable ignored) { }
                    }
                    if (toastMsg != null) toastStatic(toastMsg);
                } catch (Throwable t) {
                    Log.e(TAG, "Failed to update Android pref " + key, t);
                    toastStatic("保存设置失败：" + t.getMessage());
                }
            }
        }, "douma-android-prefs").start();
    }

    private static void toastStatic(final String msg) {
        UI.post(new Runnable() {
            @Override
            public void run() {
                try {
                    Context c = appCtxStatic;
                    if (c != null) Toast.makeText(c, msg, Toast.LENGTH_SHORT).show();
                } catch (Throwable ignored) {
                }
            }
        });
    }

    private static void insertAfter(ViewGroup parent, View prev, View card, float d) {
        int idx = (prev != null && prev.getParent() == parent) ? parent.indexOfChild(prev) : -1;
        ViewGroup.LayoutParams prevLp = prev != null ? prev.getLayoutParams() : null;
        if (parent instanceof LinearLayout && prevLp instanceof LinearLayout.LayoutParams) {
            LinearLayout.LayoutParams src = (LinearLayout.LayoutParams) prevLp;
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT,
                    LinearLayout.LayoutParams.WRAP_CONTENT);
            lp.leftMargin = src.leftMargin;
            lp.rightMargin = src.rightMargin;
            lp.topMargin = Math.round(8f * d);
            lp.bottomMargin = src.bottomMargin;
            if (idx >= 0) parent.addView(card, idx + 1, lp);
            else parent.addView(card, lp);
        } else {
            if (idx >= 0) parent.addView(card, idx + 1);
            else parent.addView(card);
        }
    }

    private static LinearLayout makeCard(Context ctx, float d, boolean dark, String tag) {
        LinearLayout card = new LinearLayout(ctx);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setTag(tag);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(dark ? 0xFF1F1F1F : 0xFFFFFFFF);
        bg.setCornerRadius(16f * d);
        card.setBackground(bg);
        int padH = Math.round(20f * d);
        int padV = Math.round(14f * d);
        card.setPadding(padH, padV, padH, padV);
        return card;
    }

    private static TextView makeTitle(Context ctx, boolean dark, String text) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        tv.setTextColor(dark ? 0xFFEDEDED : 0xFF1A1A1A);
        return tv;
    }

    private static TextView makeSubtitle(Context ctx, float d, boolean dark, String text) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        tv.setTextColor(dark ? 0xFF8E8E93 : 0xFF8A8A8A);
        tv.setPadding(0, Math.round(3f * d), 0, 0);
        return tv;
    }

    private static TextView makePill(Context ctx, String text, float d) {
        TextView tv = new TextView(ctx);
        tv.setText(text);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        tv.setGravity(Gravity.CENTER);
        tv.setPadding(Math.round(12f * d), Math.round(5f * d),
                Math.round(12f * d), Math.round(5f * d));
        tv.setClickable(true);
        return tv;
    }

    private static void applyPillState(TextView tv, boolean selected, boolean dark) {
        if (tv == null) return;
        float d = tv.getResources().getDisplayMetrics().density;
        GradientDrawable bg = new GradientDrawable();
        bg.setCornerRadius(8f * d);
        if (selected) {
            bg.setColor(dark ? 0xFF6F89F8 : 0xFF4D6DF6);
            tv.setTextColor(0xFFFFFFFF);
            tv.setTypeface(Typeface.DEFAULT_BOLD);
        } else {
            bg.setColor(dark ? 0xFF2C2C2E : 0xFFF0F0F2);
            tv.setTextColor(dark ? 0xFFAEAEB2 : 0xFF666666);
            tv.setTypeface(Typeface.DEFAULT);
        }
        tv.setBackground(bg);
    }

    private static View makeToggleSwitch(Context ctx, boolean checked, boolean dark,
                                         final OnToggle listener) {
        final DoumaSwitch sw = new DoumaSwitch(ctx, checked, dark);
        sw.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                boolean next = !sw.checked;
                sw.setCheckedAnimated(next);
                if (listener != null) listener.onToggle(next);
            }
        });
        return sw;
    }

    private static final class DoumaSwitch extends View {
        final float d;
        final boolean dark;
        boolean checked;
        float anim;
        final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);

        DoumaSwitch(Context c, boolean checked, boolean dark) {
            super(c);
            this.checked = checked;
            this.dark = dark;
            this.anim = checked ? 1f : 0f;
            this.d = c.getResources().getDisplayMetrics().density;
            setClickable(true);
            setFocusable(true);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            setMeasuredDimension(Math.round(46f * d), Math.round(26f * d));
        }

        void setCheckedAnimated(boolean next) {
            checked = next;
            float target = next ? 1f : 0f;
            if (anim == target) return;
            try {
                ValueAnimator va = ValueAnimator.ofFloat(anim, target);
                va.setDuration(160);
                va.addUpdateListener(new ValueAnimator.AnimatorUpdateListener() {
                    @Override
                    public void onAnimationUpdate(ValueAnimator animation) {
                        anim = (Float) animation.getAnimatedValue();
                        invalidate();
                    }
                });
                va.start();
            } catch (Throwable ignored) {
                anim = target;
                invalidate();
            }
        }

        @Override
        protected void onDraw(Canvas canvas) {
            float w = getWidth();
            float h = getHeight();
            float r = h / 2f;
            paint.setColor(checked
                    ? (dark ? 0xFF5B79F8 : 0xFF4D6DF6)
                    : (dark ? 0xFF3A3A3C : 0xFFD9D9DE));
            canvas.drawRoundRect(0f, 0f, w, h, r, r, paint);
            float thumbR = r - 2.5f * d;
            float cx = r + (w - 2f * r) * anim;
            paint.setColor(0xFFFFFFFF);
            canvas.drawCircle(cx, r, thumbR, paint);
        }
    }

    private static boolean isDark(Context ctx) {
        try {
            return (ctx.getResources().getConfiguration().uiMode
                    & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
        } catch (Throwable ignored) {
            return false;
        }
    }

    private static View findVersionItem(View v) {
        if (v == null) return null;
        if (v.getClass().getName().contains("OListItem")) return v;
        if (v instanceof ViewGroup) {
            ViewGroup g = (ViewGroup) v;
            for (int i = 0; i < g.getChildCount(); i++) {
                View r = findVersionItem(g.getChildAt(i));
                if (r != null) return r;
            }
        }
        return null;
    }
}
