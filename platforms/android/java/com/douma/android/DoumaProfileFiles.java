package com.douma.android;

import java.io.File;

/** A null tableDir selects APK assets. Personal entries never select the scheme. */
final class DoumaProfileFiles {
    final File tableDir;
    final File rulesDir;
    final File customDir;

    DoumaProfileFiles(File externalDir, File privateDir) {
        this(externalDir, privateDir, "");
    }

    DoumaProfileFiles(File externalDir, File privateDir, String active) {
        if (active == null) throw new IllegalArgumentException("Invalid profile marker");
        if (!active.isEmpty()) {
            // The native library validates the marker before returning its name.
            File selected = new File(privateDir, "profiles/p-" + active);
            tableDir = rulesDir = customDir = selected;
            return;
        }
        tableDir = firstContaining(externalDir, privateDir, "code_table.txt");
        rulesDir = tableDir != null ? tableDir
                : firstContaining(externalDir, privateDir, "scheme.ini");
        customDir = firstContaining(externalDir, privateDir, "custom_entries.txt");
    }

    private static File firstContaining(File externalDir, File privateDir, String name) {
        if (externalDir != null && new File(externalDir, name).isFile()) return externalDir;
        if (privateDir != null && new File(privateDir, name).isFile()) return privateDir;
        return null;
    }
}
