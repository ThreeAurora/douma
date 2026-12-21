package com.douma.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.net.Uri;
import android.widget.EditText;
import android.widget.Toast;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import de.robv.android.xposed.XC_MethodHook;
import de.robv.android.xposed.XposedHelpers;

/** Settings UI in the host process. File access stays in the system document picker. */
final class DoumaProfileUi {
    private static final ExecutorService IO = Executors.newSingleThreadExecutor();
    private final Activity activity;
    private final File[] dirs;
    private final String root;
    private final String active;
    private final DoumaProfileFiles files;

    static void open(Context context) {
        while (!(context instanceof Activity) && context instanceof ContextWrapper)
            context = ((ContextWrapper) context).getBaseContext();
        try {
            new DoumaProfileUi((Activity) context).menu();
        } catch (Throwable failure) {
            Toast.makeText(context, "无法打开词库，请检查模块状态", Toast.LENGTH_LONG).show();
        }
    }

    private DoumaProfileUi(Activity activity) {
        this.activity = activity;
        dirs = DoumaXposedEntry.profileDirs();
        root = dirs[1].getPath();
        String selected = DoumaCore.activeProfile(root);
        active = selected == null ? "" : selected;
        files = new DoumaProfileFiles(dirs[0], dirs[1], active);
    }

    private void menu() {
        if (DoumaCore.activeProfile(root) == null) {
            new AlertDialog.Builder(activity).setMessage("当前方案记录损坏，切回默认目录？原文件将保留。")
                    .setPositiveButton("切换", (d, i) -> select("", false)).setNegativeButton("取消", null).show();
            return;
        }
        new AlertDialog.Builder(activity)
                .setTitle("当前方案 · " + (active.isEmpty() ? "默认目录" : active))
                .setItems(new String[]{"编辑个人词条", "导入方案或码表", "切换方案", "导出当前方案", "归档其他方案"},
                    (dialog, which) -> {
                        if (which == 0) edit();
                        if (which == 1) pick(false);
                        if (which == 2) choose(false);
                        if (which == 3) pick(true);
                        if (which == 4) choose(true);
                    }).show();
    }

    private void ui(Runnable action) {
        activity.runOnUiThread(() -> {
            if (!activity.isFinishing() && !activity.isDestroyed()) action.run();
        });
    }

    private void notice(String message) {
        ui(() -> Toast.makeText(activity, message, Toast.LENGTH_LONG).show());
    }

    private void choose(boolean archive) {
        String[] saved = DoumaCore.profiles(root);
        int offset = archive ? 0 : 1;
        String[] labels = new String[saved.length + offset];
        if (!archive) labels[0] = "默认目录";
        if (labels.length == 0) { notice("没有可归档的方案"); return; }
        System.arraycopy(saved, 0, labels, offset, saved.length);
        new AlertDialog.Builder(activity).setTitle(archive ? "移出列表并保留文件" : "切换方案")
                .setItems(labels, (dialog, index) -> {
                    String name = index < offset ? "" : saved[index - offset];
                    if (archive && active.equals(name)) { notice("请先切换到其他方案"); return; }
                    if (archive) {
                        new AlertDialog.Builder(activity).setMessage("归档「" + name + "」？")
                                .setPositiveButton("归档", (d, i) -> select(name, true))
                                .setNegativeButton("取消", null).show();
                    } else select(name, false);
                }).show();
    }

    private void select(String name, boolean archive) {
        IO.execute(() -> {
            if (!archive && name.isEmpty()) {
                try {
                    byte[][] data = DoumaXposedEntry.profileData(new DoumaProfileFiles(dirs[0], dirs[1]));
                    try (DoumaCore check = new DoumaCore(data[0], data[1], data[2], data[3], 9, false, null)) {
                        // Validate the loose-file fallback before changing the marker.
                    }
                } catch (Exception e) { notice("默认方案无效，已保留原方案"); return; }
            }
            boolean ok = DoumaCore.selectProfile(root, name, archive);
            notice(ok ? (archive ? "已归档" : "已切换，下次输入时加载") : "操作失败，请检查方案文件");
        });
    }

    private void edit() {
        File dir = files.customDir != null ? files.customDir : dirs[1];
        String path = new File(dir, "custom_entries.txt").getPath();
        IO.execute(() -> {
            String text = DoumaCore.readEntries(path);
            if (text == null) { notice("文件过大或无法读取，未改动词条"); return; }
            ui(() -> {
                EditText field = new EditText(activity);
                field.setMinLines(5);
                field.setMaxLines(12);
                field.setText(text);
                AlertDialog dialog = new AlertDialog.Builder(activity).setTitle("个人词条")
                        .setMessage("vgrf=2,中国人 插入第 2 位，1 为置顶\n-vgrf 中国 屏蔽\nvgrf 中国 整组覆盖")
                        .setView(field).setPositiveButton("保存", null)
                        .setNeutralButton("清空编辑框", null).setNegativeButton("取消", null).show();
                dialog.getButton(-3).setOnClickListener(v -> field.setText(""));
                dialog.getButton(-1).setOnClickListener(v -> {
                    String updated = field.getText().toString();
                    v.setEnabled(false);
                    IO.execute(() -> {
                        boolean unchanged = text.equals(DoumaCore.readEntries(path));
                        boolean ok = unchanged && DoumaCore.saveEntries(path, updated);
                        ui(() -> { if (ok) dialog.dismiss(); else v.setEnabled(true); });
                        notice(ok ? "已保存个人词条" : unchanged ? "保存失败，请检查编码和位次" : "词条已被修改，请重新打开");
                    });
                });
            });
        });
    }

    private void pick(boolean save) {
        Intent intent = new Intent(save ? Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType(save ? "application/octet-stream" : "*/*");
        if (save) intent.putExtra(Intent.EXTRA_TITLE, (active.isEmpty() ? "豆码" : active) + ".douma");
        try {
            Result result = new Result(activity, save);
            result.install();
            try { activity.startActivityForResult(intent, result.request); }
            catch (RuntimeException error) { result.close(); throw error; }
        } catch (Throwable error) { notice("无法启动系统文件选择器"); }
    }

    // The host owns the Activity. Observe only this picker request and detach on return or destruction.
    private final class Result extends XC_MethodHook {
        final int request;
        final boolean save;
        private Unhook response, destroy;
        Result(Activity owner, boolean save) {
            this.save = save;
            request = 0x4000 | (System.identityHashCode(owner) & 0x3fff);
        }
        void install() {
            destroy = XposedHelpers.findAndHookMethod(Activity.class, "onDestroy", this);
            try {
                response = XposedHelpers.findAndHookMethod(Activity.class, "onActivityResult",
                        int.class, int.class, Intent.class, this);
            } catch (Throwable error) { close(); throw error; }
        }
        void close() {
            if (response != null) response.unhook();
            if (destroy != null) destroy.unhook();
        }
        @Override protected void afterHookedMethod(MethodHookParam param) {
            if (param.thisObject != activity) return;
            if (param.method.getName().equals("onDestroy")) { close(); return; }
            if ((int) param.args[0] != request) return;
            close();
            Intent data = (Intent) param.args[2];
            if ((int) param.args[1] != Activity.RESULT_OK || data == null || data.getData() == null) return;
            IO.execute(() -> transfer(data.getData(), save));
        }
    }

    private void transfer(Uri uri, boolean save) {
        try {
            if (save) {
                byte[][] data = DoumaXposedEntry.profileData(files);
                byte[] bytes = DoumaCore.exportProfile(data[0], data[1], data[2], data[3]);
                if (bytes == null) { notice("方案无效或超过 128 MiB"); return; }
                try (OutputStream out = activity.getContentResolver().openOutputStream(uri, "wt")) {
                    out.write(bytes);
                }
                notice("已导出方案和个人词条");
                return;
            }
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            try (InputStream in = activity.getContentResolver().openInputStream(uri)) {
                byte[] buf = new byte[16384];
                for (int n; (n = in.read(buf)) > 0;) {
                    if (out.size() + n > 128 * 1024 * 1024) { notice("文件超过 128 MiB"); return; }
                    out.write(buf, 0, n);
                }
            }
            byte[] bytes = out.toByteArray();
            long[] report = new long[3];
            if (!DoumaCore.importProfile(root, null, bytes, false, null, report)) {
                notice("无法识别码表或方案，原方案未改动"); return;
            }
            ui(() -> preview(bytes, report));
        } catch (Exception error) { notice("文件读写失败，请检查文件或存储空间"); }
    }

    private void preview(byte[] bytes, long[] report) {
        EditText name = new EditText(activity);
        name.setSingleLine();
        name.setHint("新方案名称");
        boolean packed = bytes.length >= 6 && new String(bytes, 0, 6,
                java.nio.charset.StandardCharsets.UTF_8).equals("DOUMA/");
        AlertDialog.Builder builder = new AlertDialog.Builder(activity).setTitle("导入预览")
                .setMessage("基础词条 " + report[0] + " 条，跳过 " + report[1] + " 行")
                .setView(name).setPositiveButton(packed ? "导入方案" : "通用码表", null)
                .setNegativeButton("取消", null);
        if (!packed) builder.setNeutralButton("简单鹤", null);
        AlertDialog dialog = builder.show();
        for (int button : new int[]{-1, -3}) {
            if (packed && button == -3) continue;
            dialog.getButton(button).setOnClickListener(v -> {
                String key = name.getText().toString().trim();
                if (key.isEmpty()) { name.setError("请填写方案名"); return; }
                dialog.getButton(-1).setEnabled(false);
                if (!packed) dialog.getButton(-3).setEnabled(false);
                IO.execute(() -> {
                    byte[] aux = button == -3 ? DoumaXposedEntry.readBuiltinAsset("assets/douma/aux1.tsv") : null;
                    if (DoumaCore.importProfile(root, key, bytes, button == -3, aux, null)) {
                        ui(dialog::dismiss);
                        select(key, false);
                    } else ui(() -> {
                        name.setError("名称重复、格式有误或无法保存");
                        dialog.getButton(-1).setEnabled(true);
                        if (!packed) dialog.getButton(-3).setEnabled(true);
                    });
                });
            });
        }
    }
}
