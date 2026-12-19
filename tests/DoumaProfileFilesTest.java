package com.douma.android;

import java.io.File;
import java.nio.file.Files;
import java.nio.file.Path;

// Run with java -ea after compiling alongside DoumaProfileFiles.java.
public final class DoumaProfileFilesTest {
    public static void main(String[] args) throws Exception {
        Path root = Files.createTempDirectory("douma-profile");
        File external = Files.createDirectory(root.resolve("external")).toFile();
        File internal = Files.createDirectory(root.resolve("private")).toFile();
        Path userTable = external.toPath().resolve("code_table.txt");
        Path privateTable = internal.toPath().resolve("code_table.txt");
        Path userEntries = external.toPath().resolve("custom_entries.txt");
        Path privateEntries = internal.toPath().resolve("custom_entries.txt");
        Path privateRules = internal.toPath().resolve("scheme.ini");
        try {
            Files.createFile(privateRules);
            Files.createFile(userEntries);
            DoumaProfileFiles files = new DoumaProfileFiles(external, internal);
            assert files.tableDir == null && files.customDir == external;
            assert files.rulesDir == internal;

            Files.createFile(privateTable);
            Files.createFile(privateEntries);
            files = new DoumaProfileFiles(external, internal);
            assert files.tableDir == internal && files.customDir == external;
            assert files.rulesDir == internal;

            Files.createFile(userTable);
            files = new DoumaProfileFiles(external, internal);
            assert files.tableDir == external && files.customDir == external;
            assert files.rulesDir == external;

            Files.delete(userEntries);
            files = new DoumaProfileFiles(external, internal);
            assert files.tableDir == external && files.customDir == internal;

            Files.delete(userTable);
            files = new DoumaProfileFiles(external, internal);
            assert files.tableDir == internal && files.customDir == internal;
            assert new DoumaProfileFiles(null, internal).tableDir == internal;
            assert new DoumaProfileFiles(external, null).customDir == null;
        } finally {
            for (Path path : new Path[]{userTable, privateTable, userEntries, privateEntries,
                    privateRules, external.toPath(), internal.toPath(), root}) Files.deleteIfExists(path);
        }
    }
}
