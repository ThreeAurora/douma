package com.douma.android;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.Comparator;

public final class DoumaLibraryTest {
    public static void main(String[] args) throws Exception {
        DoumaCore.ensureNativeLoaded();
        Path dir = Files.createTempDirectory("douma-library");
        String root = dir.toString();
        try {
            byte[] table = "ab 甲\nab 乙\n".getBytes(StandardCharsets.UTF_16);
            byte[] rules = "preset=generic".getBytes(StandardCharsets.UTF_8);
            byte[] edits = "ab=2,𠮷\n".getBytes(StandardCharsets.UTF_16);
            byte[] pack = DoumaCore.exportProfile(table, null, rules, edits);
            long[] report = new long[3];
            assert DoumaCore.importProfile(root, null, pack, false, null, report) && report[0] == 2;
            assert DoumaCore.profiles(root).length == 0;
            assert !DoumaCore.importProfile(root, "../outside", pack, false, null, null);
            assert !DoumaCore.importProfile(root, "坏", Arrays.copyOf(pack, pack.length-1), false, null, null);
            assert DoumaCore.importProfile(root, "新方案", pack, false, null, null);
            assert DoumaCore.selectProfile(root, "新方案", false);
            String name = DoumaCore.activeProfile(root);
            assert name.equals("新方案") && DoumaCore.profiles(root)[0].equals(name);
            DoumaProfileFiles files = new DoumaProfileFiles(null, dir.toFile(), name);
            String file = new File(files.customDir, "custom_entries.txt").getPath();
            assert DoumaCore.readEntries(file).equals("ab=2,𠮷\n");
            assert !DoumaCore.saveEntries(file, "ab=0,坏");
            assert DoumaCore.readEntries(file).equals("ab=2,𠮷\n");
            assert DoumaCore.saveEntries(file, "ab=1,乙\n-ab 甲");
            try (DoumaCore core = new DoumaCore(table, null, rules, edits, 2, false, null)) {
                assert core.applyNative(core.updateComposition("ab"), new String[]{"原生","末"}, null);
                assert core.getPage().items.length == 2;
                DoumaCore.CandidatePage all = core.getBar();
                assert all.items.length == 5 && all.items[4].nativeIndex == 1;
                assert all.items[2].text.equals("𠮷");
            }
            assert !DoumaCore.selectProfile(root, name, true);
            assert DoumaCore.selectProfile(root, "", false);
            assert DoumaCore.selectProfile(root, name, true);
            System.out.println("JNI profile library passed");
        } finally {
            try (java.util.stream.Stream<Path> paths = Files.walk(dir)) {
                paths.sorted(Comparator.reverseOrder()).forEach(path -> path.toFile().delete());
            }
        }
    }
}
