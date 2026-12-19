package com.douma.android;

import android.content.ComponentName;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.os.Build;
import android.util.Log;

import java.lang.ref.WeakReference;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

import de.robv.android.xposed.XC_MethodHook;
import de.robv.android.xposed.XposedBridge;

/**
 * Optional Android device & repackaging compatibility hooks:
 * 1) MIUI / HyperOS TypefaceHelper fallback font cache (eliminates frame jank during keyboard gestures).
 * 2) Optional SMS-login fallback (hides AccountGroupAuthActivity for repacked/NPatch builds where
 *    one-tap Doubao App signature auth cannot complete).
 */
public final class DoumaCompatHooks {
    private static final String TAG = "DoumaAndroid";

    private static final class TfEntry {
        final WeakReference<Object> in;
        final Object out;

        TfEntry(Object in, Object out) {
            this.in = new WeakReference<>(in);
            this.out = out;
        }

        boolean matches(Object candidate) {
            return candidate != null && in.get() == candidate;
        }
    }

    private static final Map<String, TfEntry> TF_CACHE = new HashMap<>();

    private DoumaCompatHooks() {
    }

    /**
     * Caches miui.util.TypefaceHelper.checkFallbackFont and createTypeface by input identity
     * and weight/style so MIUI's broken synchronized cache does not rebuild FontCollection per frame.
     */
    public static void installMiuiTypefaceCache(ClassLoader loader) {
        Class<?> helper;
        try {
            helper = Class.forName("miui.util.TypefaceHelper", false, loader);
        } catch (Throwable ignored) {
            return;
        }

        try {
            XposedBridge.hookAllMethods(helper, "checkFallbackFont", new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    Object in = argAt(param, 0);
                    if (in == null) return;
                    TfEntry entry = tfGet("c", in, tfWeight(in));
                    if (entry != null && entry.matches(in)) {
                        param.setResult(entry.out);
                    }
                }

                @Override
                protected void afterHookedMethod(MethodHookParam param) {
                    if (param.hasThrowable()) return;
                    Object in = argAt(param, 0);
                    if (in != null) tfPut("c", in, tfWeight(in), param.getResult());
                }
            });
            XposedBridge.hookAllMethods(helper, "createTypeface", new XC_MethodHook() {
                @Override
                protected void beforeHookedMethod(MethodHookParam param) {
                    Object in = argAt(param, 0);
                    if (in == null) return;
                    TfEntry entry = tfGet("t", in, intArg(param, 1));
                    if (entry != null && entry.matches(in)) {
                        param.setResult(entry.out);
                    }
                }

                @Override
                protected void afterHookedMethod(MethodHookParam param) {
                    if (param.hasThrowable()) return;
                    Object in = argAt(param, 0);
                    Object out = param.getResult();
                    if (in != null && out != null) tfPut("t", in, intArg(param, 1), out);
                }
            });
            Log.i(TAG, "Installed MIUI TypefaceHelper cache");
        } catch (Throwable t) {
            Log.w(TAG, "MIUI TypefaceHelper cache hook failed: " + t.getMessage());
        }
    }

    /**
     * Hides Doubao App's AccountGroupAuthActivity from PackageManager inside Doubao IME so login
     * uses SMS verification instead of signature-checked one-tap auth.
     */
    public static void installForceSmsLogin(ClassLoader loader) {
        try {
            Class<?> apm = Class.forName("android.app.ApplicationPackageManager", false, loader);
            List<Method> targets = new ArrayList<>();
            for (Method m : apm.getDeclaredMethods()) {
                if ("getActivityInfo".equals(m.getName())
                        && m.getParameterTypes().length >= 1
                        && m.getParameterTypes()[0] == ComponentName.class) {
                    targets.add(m);
                }
            }
            if (!targets.isEmpty()) {
                XC_MethodHook hook = new XC_MethodHook() {
                    @Override
                    protected void beforeHookedMethod(MethodHookParam param) {
                        Object a0 = argAt(param, 0);
                        if (a0 instanceof ComponentName) {
                            String cls = ((ComponentName) a0).getClassName();
                            if (cls != null && cls.endsWith(".auth.AccountGroupAuthActivity")) {
                                param.setThrowable(new PackageManager.NameNotFoundException(cls));
                            }
                        }
                    }
                };
                for (Method m : targets) {
                    try {
                        m.setAccessible(true);
                        XposedBridge.hookMethod(m, hook);
                    } catch (Throwable ignored) {
                    }
                }
                Log.i(TAG, "Installed SMS login fallback hook");
            }
        } catch (Throwable t) {
            Log.w(TAG, "SMS login fallback (PM) failed: " + t.getMessage());
        }

        // Secondary guard on Doubao 1.5.10 group-auth availability flag.
        try {
            Class<?> fcls = Class.forName("xi0.f", false, loader);
            for (Method m : fcls.getDeclaredMethods()) {
                if ("a".equals(m.getName()) && m.getParameterTypes().length == 5) {
                    XposedBridge.hookMethod(m, new XC_MethodHook() {
                        @Override
                        protected void beforeHookedMethod(MethodHookParam param) {
                            if (param.args != null && param.args.length > 2
                                    && param.args[2] instanceof Boolean) {
                                param.args[2] = Boolean.FALSE;
                            }
                        }
                    });
                }
            }
        } catch (Throwable ignored) {
        }
    }

    private static Object argAt(XC_MethodHook.MethodHookParam param, int idx) {
        return (param.args != null && param.args.length > idx) ? param.args[idx] : null;
    }

    private static int intArg(XC_MethodHook.MethodHookParam param, int idx) {
        Object v = argAt(param, idx);
        return v instanceof Integer ? (Integer) v : 0;
    }

    private static int tfWeight(Object tf) {
        if (!(tf instanceof Typeface) || Build.VERSION.SDK_INT < 28) return 0;
        try {
            return ((Typeface) tf).getWeight();
        } catch (Throwable ignored) {
            return 0;
        }
    }

    private static String tfKey(String tag, Object in, int variant) {
        return tag + "|" + System.identityHashCode(in) + "|" + variant;
    }

    private static TfEntry tfGet(String tag, Object in, int variant) {
        synchronized (TF_CACHE) {
            return TF_CACHE.get(tfKey(tag, in, variant));
        }
    }

    private static void tfPut(String tag, Object in, int variant, Object out) {
        synchronized (TF_CACHE) {
            if (TF_CACHE.size() > 96) TF_CACHE.clear();
            TF_CACHE.put(tfKey(tag, in, variant), new TfEntry(in, out));
        }
    }
}
