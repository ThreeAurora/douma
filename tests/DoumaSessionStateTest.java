package com.douma.android;

import com.douma.android.DoumaCore.CandidatePage;
import com.douma.android.DoumaCore.Choice;
import com.douma.android.DoumaSessionState.BarSnapshot;
import com.douma.android.DoumaSessionState.CandidateSnapshot;
import com.douma.android.DoumaSessionState.Selection;

// Run with java -ea. No native library or Android runtime is loaded.
public final class DoumaSessionStateTest {
    private static CandidateSnapshot page(String code, long at) {
        Choice[] items = {new Choice("自定义", -1, false), new Choice("候选", 3, false)};
        return new CandidateSnapshot(new CandidatePage(at, 0, 2, items), code, "原生", 0, at);
    }

    private static void snapshots() {
        DoumaSessionState s = new DoumaSessionState();
        Choice[] items = {new Choice("甲", -1, false), new Choice("乙", 1, false)};
        s.publishMerged(new CandidateSnapshot(new CandidatePage(7, 0, 2, items),
                "abc", "丙", 3, 123));
        String[] words = {"甲", "乙", "丁"};
        String[] orig = {"丙", "丁"};
        s.publishBar(new BarSnapshot("abc", words, orig));
        items[0] = null;
        words[2] = orig[1] = "改";
        assert s.candidateCount() == 2;
        assert s.pickBestNativeReplaySlot("丁") == 1;
        assert s.overlay(2, null).choice.text.equals("丁");
        assert s.overlay(-1, null).choice == null;
        CandidateSnapshot old = s.snapshot();
        Choice delayed = old.tapped(0, "abc");
        assert old.tapped(0, "ABC") == null; // native tap check is exact
        assert old.tapped(1, "").nativeIndex == 1;
        Selection fallback = s.overlay(1, (revision, key) -> {
            assert revision == 7 && key == 2;
            s.publishMerged(page("xyz", 500));
            return null;
        });
        assert fallback.code.equals("abc") && fallback.choice.text.equals("乙");
        assert delayed.text.equals("甲") && old.engineFirst.equals("丙");
        assert old.mode == 3 && old.at == 123 && old.revision == 7;
        assert s.snapshot().code.equals("xyz") && s.snapshot().at == 500;
        assert s.bar().code.equals("abc");
        assert s.overlay(1, (r, k) -> delayed).choice == delayed;
        s.clearMergedSnapshot();
        assert s.candidateCount() == 3 && s.overlay(2, null).code.equals("abc");
        s.publishBar(BarSnapshot.EMPTY);
        assert s.candidateCount() == 0;
    }

    private static void partialSelection() {
        DoumaSessionState s = new DoumaSessionState();
        assert !s.onSnapshotCode("abcd");
        s.onTapCode("");
        assert !s.onSnapshotCode("abcd");
        assert s.onSnapshotCode("ab");
        assert s.onSnapshotCode("abc");
        assert !s.onSnapshotCode("");
        assert !s.onSnapshotCode("a");
        s.onTapCode("ab");
        assert !s.onSnapshotCode("abc");
        assert !s.onSnapshotCode("a");
        s.onTapCode("abcd");
        s.onTapCode("a");
        assert !s.onSnapshotCode("ab");
        s.onOverlayTap("abc", 100);
        assert s.onSnapshotCode("b");
        s.resetPartialSelection();
        assert !s.onSnapshotCode("b");
    }

    private static void clicks() throws Exception {
        DoumaSessionState s = new DoumaSessionState();
        s.publishMerged(page("ab", 100));
        s.armPendingClick("甲", 100);
        s.armPendingClick("乙", 200);
        s.publishMerged(page("ab", 300));
        assert "乙".equals(s.clickOverride("原生", 2700, false));
        assert "乙".equals(s.clickOverride("原生", 2700, true));
        assert s.clickOverride("原生", 2700, true) == null;
        s.armPendingClick("甲", 3000);
        assert s.clickOverride("原生", 5501, false) == null;
        s.armPendingClick("甲", 6000);
        assert s.clickOverride("前缀甲", 6001, false) == null;
        assert s.clickOverride("1234567", 6002, false) == null;
        s.armSpace(6003, () -> false);
        s.publishMerged(page("cd", 6004));
        assert s.clickOverride("原生", 6005, true) == null;
        assert s.resolveSpaceOrFirstOverride("原生", 6005, false, false) == null;

        try {
            s.replay(() -> {
                assert s.isReplaying();
                throw new IllegalStateException();
            });
            throw new AssertionError();
        } catch (IllegalStateException expected) {
            assert !s.isReplaying();
        }
    }

    private static void space() {
        DoumaSessionState s = new DoumaSessionState();
        s.publishMerged(page("ab", 100));
        s.armSpace(200, () -> false);
        s.publishMerged(page("ab", 300));
        assert "自定义".equals(s.resolveSpaceOrFirstOverride(" AB ", 1700, false, false));
        assert s.resolveSpaceOrFirstOverride("原生", 1700, false, false) == null;
        s.armSpace(1800, () -> false);
        s.publishMerged(page("ab", 3200));
        assert s.resolveSpaceOrFirstOverride("原生", 3301, false, false) == null;
        s.armSpace(3400, () -> false);
        s.onCandidateUp(3401);
        assert s.resolveSpaceOrFirstOverride("原生", 3402, false, false) == null;
        s.armSpace(3500, () -> false);
        s.onComposing("ac", 3501);
        assert s.resolveSpaceOrFirstOverride("原生", 3601, false, false) == null;
        s.armSpace(3602, () -> false);
        assert "自定义".equals(s.resolveSpaceOrFirstOverride("其他", 3602, false, false));
        s.armSpace(3603, () -> true);
        assert s.resolveSpaceOrFirstOverride("原生", 3603, false, false) == null;
        s.onComposing("A’B", 3604);
        s.armSpace(3605, () -> true);
        assert "自定义".equals(s.resolveSpaceOrFirstOverride("原生", 3606, false, false));
    }

    private static void nativeFirst() {
        DoumaSessionState s = new DoumaSessionState();
        for (Choice first : new Choice[]{new Choice("甲", 0, false), new Choice("乙", -1, true)}) {
            CandidatePage nativePage = new CandidatePage(1, 0, 1, new Choice[]{first});
            s.publishMerged(new CandidateSnapshot(nativePage, "ab", "原生", 0, 100));
            s.armSpace(101, () -> { throw new AssertionError(); });
            assert s.resolveSpaceOrFirstOverride("原生", 102, true, false) == null;
        }
        for (int mode = 0; mode <= 6; mode++) {
            assert DoumaSessionState.isSupportedDictMode(mode)
                    == (mode == 0 || mode == 1 || mode == 3 || mode == 6);
        }
    }

    private static void firstCommit() {
        assert DoumaSessionState.normalizeCode(null).isEmpty();
        assert "abc".equals(DoumaSessionState.normalizeCode(" A'B’\tC\u00a0"));
        DoumaSessionState s = new DoumaSessionState();
        s.publishMerged(page("ab", 100));
        s.onCandidateUp(100);
        assert s.resolveSpaceOrFirstOverride("原生", 900, true, false) == null;
        assert "自定义".equals(s.resolveSpaceOrFirstOverride(" 原生 ", 901, true, false));
        assert s.resolveSpaceOrFirstOverride("原生", 902, true, true) == null;
        assert s.resolveSpaceOrFirstOverride("其他", 903, true, false) == null;
        assert "自定义".equals(s.resolveSpaceOrFirstOverride("原生", 1600, true, false));
        assert s.resolveSpaceOrFirstOverride("原生", 1601, true, false) == null;
        s.armPendingClick("甲", 1700);
        s.publishMerged(page("ab", 4000));
        assert s.resolveSpaceOrFirstOverride("原生", 4200, true, false) == null;
        assert "自定义".equals(s.resolveSpaceOrFirstOverride("原生", 4201, true, false));
        s.onComposing("ac", 4202);
        assert s.resolveSpaceOrFirstOverride("原生", 4400, true, false) == null;
        s.onComposing("A B", 4401);
        assert "自定义".equals(s.resolveSpaceOrFirstOverride("原生", 4402, true, false));
    }

    private static void clearCandidates() {
        DoumaSessionState s = new DoumaSessionState();
        s.publishMerged(page("ab", 100));
        String[] words = {"原生"};
        s.publishBar(new BarSnapshot("ab", words, words));
        s.onOverlayTap("ab", 101);
        assert s.onSnapshotCode("a");
        s.armSpace(102, () -> false);
        s.armPendingClick("甲", 103);
        s.clearCandidates();
        assert s.candidateCount() == 0 && s.bar().code.isEmpty();
        assert !s.onSnapshotCode("a");
        assert s.resolveSpaceOrFirstOverride("原生", 104, false, false) == null;
        // v1.2.0 allows the following commit hook to consume the pending click.
        assert "甲".equals(s.clickOverride("原生", 105, true));
        s.publishMerged(page("ab", 106));
        assert s.resolveSpaceOrFirstOverride("原生", 107, true, false) == null;
    }

    public static void main(String[] args) throws Exception {
        snapshots();
        partialSelection();
        clicks();
        space();
        nativeFirst();
        firstCommit();
        clearCandidates();
    }
}
