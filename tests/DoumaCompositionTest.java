package com.douma.android;

import java.util.concurrent.FutureTask;

// Run with DoumaCore.java and a host build of the same douma_android JNI library.
public final class DoumaCompositionTest {
    private static final String TABLE = "ovui\t原码词\nuiui\t试试\nouui\t欧式\n";
    private static final String BRIDGE = "full_pinyin_bridge=true\n";

    private static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static DoumaCore.CompositionSnapshot update(DoumaCore core, String keys,
                                                        String raw, String host) {
        DoumaCore.CompositionSnapshot snapshot = core.updateCompositionSnapshot(keys);
        check(raw.equals(snapshot.rawCode), keys + " raw: " + snapshot.rawCode);
        check(host.equals(snapshot.hostCode), keys + " host: " + snapshot.hostCode);
        check((snapshot.requestId == 0) == raw.isEmpty(), "unexpected request for " + keys);
        return snapshot;
    }

    private static void checkConcurrentUpdates(DoumaCore core) throws Exception {
        FutureTask<Void> other = new FutureTask<>(() -> {
            for (int i = 0; i < 500; i++) update(core, "ovui", "ovui", "zhshch");
            return null;
        });
        new Thread(other).start();
        for (int i = 0; i < 500; i++) update(core, "uiui", "uiui", "shishi");
        other.get();
    }

    private static void checkDisabled(DoumaCore core) {
        long pending = core.updateComposition("uiui");
        check(pending != 0, "legacy API failed");
        update(core, "ovui", "", "");
        check(core.applyNative(pending, new String[]{"原候选"}, null), "disabled call invalidated request");
        check(core.getPage().items[0].text.equals("原候选"), "disabled call changed candidate order");
        core.reset();
    }

    public static void main(String[] args) throws Exception {
        DoumaCore core = new DoumaCore(TABLE, null, BRIDGE, 9, false, null);
        try {
            checkDisabled(core);
            core.setExperimentalSnapshotsEnabled(true);
            try (DoumaCore other = new DoumaCore(TABLE, null, BRIDGE, 9, false, null)) {
                checkDisabled(other);
            }
            update(core, "bczi", "bczi", "baozi");
            update(core, "obz", "obz", "bz");
            update(core, "o", "o", "o");
            update(core, "ov", "ov", "zh");
            update(core, "ovu", "ovu", "zhsh");
            DoumaCore.CompositionSnapshot full = update(core, "O'V U I", "ovui", "zhshch");
            check(core.getPage().items[0].text.equals("原码词"), "dictionary must use raw code");
            update(core, "ovu", "ovu", "zhsh");
            check(!core.nativeUnavailable(full.requestId), "accepted a stale request after backspace");
            check(full.rawCode.equals("ovui") && full.hostCode.equals("zhshch"), "snapshot changed");
            update(core, "ov", "ov", "zh");
            update(core, "o", "o", "o");
            update(core, "", "", "");

            long older = update(core, "ou", "ou", "sh").requestId;
            long newer = update(core, "osh", "osh", "sh").requestId;
            check(!core.applyNative(older, new String[]{"旧"}, null), "reused query accepted old result");
            check(core.applyNative(newer, new String[]{"新"}, null), "current result rejected");
            long pending = update(core, "uiui", "uiui", "shishi").requestId;
            core.reset();
            check(!core.nativeUnavailable(pending) && core.getPage().total == 0, "reset failed");
            checkConcurrentUpdates(core);
            core.setExperimentalSnapshotsEnabled(false);
            checkDisabled(core);
            check(core.reload(TABLE, null, BRIDGE + "single_letter_initials=true", null), "reload");
            checkDisabled(core);
            core.setExperimentalSnapshotsEnabled(true);
            update(core, "owjtilygbz", "owjtilygbz", "wjtclygbz");

            check(core.reload(TABLE, null, BRIDGE + "initials_prefix=op", null), "op reload");
            update(core, "ouui", "ouui", "oushi");
            update(core, "opvui", "opvui", "zhshch");
            update(core, "opv", "opv", "zh");
            update(core, "op", "op", "op");
            check(core.reload(TABLE, null, BRIDGE + "initials_prefix=off", null), "prefix off");
            update(core, "ouui", "ouui", "oushi");
            update(core, "uiui", "uiui", "shishi");
            check(core.reload(TABLE, null, "full_pinyin_bridge=false", null), "bridge off");
            update(core, "ovui", "ovui", "ovui");
            update(core, "bad1", "", "");
            update(core, null, "", "");
            check(core.nativeUnavailable(core.updateComposition("uiui")), "legacy API failed");
        } finally {
            core.close();
        }
        update(core, "ovui", "", "");
        System.out.println("Douma composition JNI tests passed");
    }
}
