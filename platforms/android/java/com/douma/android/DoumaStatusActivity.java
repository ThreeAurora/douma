package com.douma.android;

import android.app.Activity;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.IOException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.nio.charset.StandardCharsets;

/**
 * Lightweight zero-dependency status & self-check UI for the standalone Douma Android module APK.
 * Accessible from launcher or LSPosed / NPatch module settings.
 */
public final class DoumaStatusActivity extends Activity {
    private static final String TARGET_PKG = "com.bytedance.android.doubaoime";
    private static final String TESTED_DOUBAO_VERSION = "1.5.10";
    private static final int TESTED_DOUBAO_CODE = 100510012;

    private TextView statusView;
    private Button refreshBtn;
    private final ExecutorService worker = Executors.newSingleThreadExecutor();

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        ScrollView scroll = new ScrollView(this);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        int pad = dp(20);
        root.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("豆码 Douma");
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 20);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        root.addView(title);

        TextView intro = new TextView(this);
        intro.setText("给常用字词设个短码，直接在豆包的候选栏里选。手机和电脑可以共用一份码表。");
        intro.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        intro.setPadding(0, dp(8), 0, 0);
        root.addView(intro);

        statusView = new TextView(this);
        statusView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        statusView.setPadding(0, dp(14), 0, dp(16));
        statusView.setTextIsSelectable(true);
        root.addView(statusView);

        refreshBtn = new Button(this);
        refreshBtn.setText("重新检测");
        refreshBtn.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                refreshStatus();
            }
        });
        root.addView(refreshBtn);

        scroll.addView(root);
        setContentView(scroll);
        refreshStatus();
    }

    @Override
    protected void onDestroy() {
        worker.shutdownNow();
        super.onDestroy();
    }

    private void refreshStatus() {
        if (worker.isShutdown() || !refreshBtn.isEnabled()) return;
        refreshBtn.setEnabled(false);
        statusView.setText("正在检测引擎、码表和豆包版本…");
        worker.execute(() -> {
            String result = buildStatus();
            if (worker.isShutdown()) return;
            runOnUiThread(() -> {
                if (worker.isShutdown() || isFinishing()) return;
                statusView.setText(result);
                refreshBtn.setEnabled(true);
            });
        });
    }

    private String buildStatus() {
        StringBuilder sb = new StringBuilder();
        sb.append("【模块版本】\n");
        sb.append(readSelfVersion()).append("\n\n");

        sb.append("【内置码表】\n");
        sb.append(runEngineSelfCheck()).append("\n\n");

        sb.append("【豆包输入法】\n");
        sb.append(checkDoubaoHost()).append("\n\n");

        sb.append("【试一试】\n");
        sb.append("启用豆码后，在输入框里键入 aniw，看看候选中有没有“案”。\n");
        sb.append("在“方案与个人词库”里添加一行 msd 马上到，保存后试试输入 msd。\n\n");
        sb.append("【使用说明】\n");
        sb.append("1. 本 APK 是独立 Xposed/LSPosed/NPatch 模块，不能单独作为系统输入法启用。\n");
        sb.append("2. Root 用户：在 LSPosed 中启用「豆码 Douma」并勾选「豆包输入法」，重启输入法即可。\n");
        sb.append("3. 免 Root 用户：使用 NPatch 将本模块内嵌到豆包输入法 ")
                .append(TESTED_DOUBAO_VERSION)
                .append("，或安装同签名的整合版 APK。\n");
        sb.append("4. Android 专属设置入口：打开豆包输入法「设置 → 关于」即可配置：\n");
        sb.append("   • 快捷候选覆盖键 2 / 3（默认关闭，支持左2右3 / 左3右2、26键/双拼/九键/英文/五笔）\n");
        sb.append("   • Android 兼容优化（MIUI 字体回退缓存、重签名版短信验证码登录兜底）\n");
        sb.append("5. 自定义码表与配置（升级保留）：\n");
        sb.append("   scheme.ini 首行可写 preset=jde、generic 或 empty（只用自定义词条）。\n");
        sb.append("   在「设置 → 关于 → 豆码 · 方案与个人词库」导入、切换或导出方案。\n");
        sb.append("   个人词条示例：vgrf=2,中国人 插入第二位，-vgrf 中国 屏蔽，vgrf 中国 整组替换。\n");
        sb.append("   默认目录可放置 code_table.txt / custom_entries.txt / aux1.tsv / scheme.ini / config.properties 至：\n");
        sb.append("   • 外部目录：Android/data/").append(TARGET_PKG).append("/files/douma/\n");
        sb.append("   • 私有目录：/data/data/").append(TARGET_PKG).append("/files/douma/\n");
        sb.append("   基础码表依次使用外部、私有、内置版本。自定义词条单独查找，外部优先，可只放词条文件。\n");
        sb.append("   （config.properties 支持 enabled=true/false、single_char=true/false，修改后约 5 秒自动热重载）\n");

        return sb.toString();
    }

    private String readSelfVersion() {
        try {
            PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
            return "包名：" + getPackageName() + "\n版本：" + info.versionName + " (versionCode=" + info.versionCode + ")";
        } catch (Throwable t) {
            return "版本读取失败：" + t.getMessage();
        }
    }

    private String runEngineSelfCheck() {
        try {
            DoumaCore.ensureNativeLoaded();
            String table = readAssetUtf8("douma/code_table.txt");
            String aux = readAssetUtf8("douma/aux1.tsv");
            if (table.isEmpty()) {
                return "自检失败，内置码表为空。";
            }
            long[] report = new long[2];
            try (DoumaCore engine = new DoumaCore(table, aux, "", 9, false, report)) {
                if (report[0] <= 0) return "自检失败，未加载任何有效码表条目。";
                long req = engine.updateComposition("aniw");
                if (req == 0 || !engine.applyNative(req, new String[]{"按我", "安慰"}, null)) {
                    return "自检失败，aniw 查询或模拟原生候选提交失败。";
                }
                DoumaCore.CandidatePage page = engine.getPage();
                StringBuilder preview = new StringBuilder();
                int limit = Math.min(page.items.length, 3);
                for (int i = 0; i < limit; ++i) {
                    if (i > 0) preview.append(" / ");
                    preview.append(page.items[i].text);
                }
                if (!matchesSelfCheck(page.items)) {
                    return "自检失败，aniw 应为原生首选“按我”、码表次选“案”。实际首屏为 "
                            + (limit == 0 ? "空" : preview.toString()) + "（含候选来源检查）。";
                }
                return "正常：已加载 libdouma_android.so\n内置码表：" + report[0]
                        + " 条有效（跳过 " + report[1] + " 条）\naniw 自检首屏：" + preview;
            }
        } catch (Throwable t) {
            return "自检失败：" + t.getClass().getSimpleName() + ": " + t.getMessage();
        }
    }

    static boolean matchesSelfCheck(DoumaCore.Choice[] items) {
        if (items == null || items.length < 2
                || !"按我".equals(items[0].text) || items[0].nativeIndex != 0
                || !"案".equals(items[1].text) || items[1].nativeIndex != -1) return false;
        for (DoumaCore.Choice item : items) {
            if ("①".equals(item.text)) return false;
        }
        return true;
    }

    private String checkDoubaoHost() {
        try {
            PackageInfo info = getPackageManager().getPackageInfo(TARGET_PKG, 0);
            boolean matched = TESTED_DOUBAO_VERSION.equals(info.versionName)
                    || info.versionCode == TESTED_DOUBAO_CODE;
            return "已安装：" + TARGET_PKG + "\n当前版本：" + info.versionName
                    + " (versionCode=" + info.versionCode + ")\n"
                    + (matched
                    ? "兼容性：与已验证版本 " + TESTED_DOUBAO_VERSION + " 一致。"
                    : "注意：当前已验证版本为 " + TESTED_DOUBAO_VERSION + " (" + TESTED_DOUBAO_CODE
                    + ")，其他版本可能无法挂接或候选栏布局不一致。");
        } catch (PackageManager.NameNotFoundException e) {
            return "未检测到豆包输入法 (" + TARGET_PKG + ")。请先安装豆包输入法 " + TESTED_DOUBAO_VERSION + "。";
        } catch (Throwable t) {
            return "检测失败：" + t.getMessage();
        }
    }

    private String readAssetUtf8(String assetPath) throws IOException {
        try (InputStream in = getAssets().open(assetPath);
             ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            byte[] buf = new byte[16384];
            int n;
            while ((n = in.read(buf)) > 0) {
                out.write(buf, 0, n);
            }
            return out.toString(StandardCharsets.UTF_8.name());
        } catch (IOException e) {
            throw new IOException("无法读取内置文件 " + assetPath, e);
        }
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
