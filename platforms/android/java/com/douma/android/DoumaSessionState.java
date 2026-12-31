package com.douma.android;

import com.douma.android.DoumaCore.CandidatePage;
import com.douma.android.DoumaCore.Choice;

import java.util.function.BooleanSupplier;

/** Hook-independent candidate state. Times are supplied by the event source. */
final class DoumaSessionState {
    private static final long CLICK_TTL_MS = 2500L;
    private static final long SPACE_TTL_MS = 1500L;
    private static final long STALE_GUARD_MS = 100L;

    // KeyboardInputMode values in Doubao 1.5.10.
    private static final int MODE_PY26 = 0;
    private static final int MODE_PY9 = 1;
    private static final int MODE_ENGLISH26 = 2;
    private static final int MODE_DOUBLE_SPELL = 3;
    private static final int MODE_HANDWRITING = 4;
    private static final int MODE_STROKE = 5;
    private static final int MODE_WUBI = 6;

    static boolean isSupportedDictMode(int mode) {
        return mode == MODE_PY26
                || mode == MODE_PY9
                || mode == MODE_DOUBLE_SPELL
                || mode == MODE_WUBI;
    }

    static final class CandidateSnapshot {
        static final CandidateSnapshot EMPTY = new CandidateSnapshot(null, "", "", -1, 0);
        final String code;
        final String engineFirst;
        final int mode;
        final long at;
        final long revision;
        private final Choice[] items;

        CandidateSnapshot(CandidatePage page, String code, String engineFirst, int mode, long at) {
            this.code = code;
            this.engineFirst = engineFirst == null ? "" : engineFirst;
            this.mode = mode;
            this.at = at;
            revision = page == null ? 0 : page.revision;
            items = page == null ? new Choice[0] : page.items.clone();
        }

        int size() { return items.length; }

        Choice item(int slot) {
            return slot >= 0 && slot < items.length ? items[slot] : null;
        }

        Choice injectedFirst() {
            Choice first = item(0);
            return first == null || first.nativeIndex >= 0 || first.yieldNative
                    || first.text == null || first.text.isEmpty() ? null : first;
        }

        Choice tapped(int slot, String tapCode) {
            if (!tapCode.isEmpty() && !code.isEmpty() && !tapCode.equals(code)) return null;
            return item(slot);
        }
    }

    static final class BarSnapshot {
        static final BarSnapshot EMPTY = new BarSnapshot("", new String[0], new String[0]);
        final String code;
        private final String[] words;
        private final String[] original;

        BarSnapshot(String code, String[] words, String[] original) {
            this.code = code;
            this.words = words.clone();
            this.original = words == original ? this.words : original.clone();
        }

        int size() { return words.length; }

        Choice item(int slot) {
            if (slot < 0 || slot >= words.length) return null;
            String word = words[slot];
            return word == null || word.isEmpty() ? null : new Choice(word, slot, false);
        }
    }

    interface OverlaySelector {
        Choice select(long revision, int key);
    }

    static final class Selection {
        final String code;
        final Choice choice;

        Selection(String code, Choice choice) {
            this.code = code;
            this.choice = choice;
        }
    }

    private volatile CandidateSnapshot merged = CandidateSnapshot.EMPTY;
    private volatile BarSnapshot bar = BarSnapshot.EMPTY;

    // Composing text freshness tracking (stale-snapshot guard for fast typing).
    private String lastComposing = "";
    private long composingAt = 0L;

    // Pending click commit override (tap / overlay key replay).
    private String pendingClickText = "";
    private long pendingClickAt = 0L;
    private long lastTapAt = 0L;

    // Space key commit arming.
    private boolean spaceArmed = false;
    private long spaceAt = 0L;

    // Long-sentence segmented selection tracking.
    private int lastSnapshotCodeLen = 0;
    private boolean pendingPartialClick = false;
    private int clickedCodeLen = 0;
    private boolean inPartialSelection = false;

    private volatile boolean selfInvokingCandidate;

    interface Replay {
        void invoke() throws Exception;
    }

    boolean isReplaying() { return selfInvokingCandidate; }

    void replay(Replay action) throws Exception {
        selfInvokingCandidate = true;
        try {
            action.invoke();
        } finally {
            selfInvokingCandidate = false;
        }
    }

    CandidateSnapshot snapshot() { return merged; }
    BarSnapshot bar() { return bar; }
    void publishBar(BarSnapshot next) { bar = next; }

    synchronized void publishMerged(CandidateSnapshot next) {
        if (!next.code.equals(merged.code)) {
            disarmPendingClick();
            spaceArmed = false;
        }
        merged = next;
    }

    synchronized void clearMergedSnapshot() { merged = CandidateSnapshot.EMPTY; }

    int candidateCount() {
        int count = merged.size();
        return count > 0 ? count : bar.size();
    }

    Selection overlay(int slot, OverlaySelector selector) {
        CandidateSnapshot page = merged;
        if (slot >= 0 && slot < page.size()) {
            Choice chosen = null;
            if (selector != null && (slot == 1 || slot == 2)) {
                chosen = selector.select(page.revision, slot + 1);
            }
            // Keep the displayed slot even when the core rejects the revision (v1.2.0).
            return new Selection(page.code, chosen != null ? chosen : page.item(slot));
        }
        BarSnapshot nativeBar = bar;
        return new Selection(nativeBar.code, nativeBar.item(slot));
    }

    int pickBestNativeReplaySlot(String word) {
        String[] orig = bar.original;
        if (word != null) {
            for (int i = 0; i < orig.length; ++i) {
                if (word.equals(orig[i])) return i;
            }
        }
        CandidateSnapshot page = merged;
        int limit = Math.min(8, page.items.length);
        for (int i = 0; i < limit; ++i) {
            int ni = page.items[i].nativeIndex;
            String text = page.items[i].text;
            if (ni >= 0 && text != null && !text.isEmpty() && !"手写找字".equals(text)) {
                return ni;
            }
        }
        return 0;
    }

    synchronized void onComposing(String text, long now) {
        lastComposing = text;
        composingAt = now;
    }

    synchronized void disarmSpace() { spaceArmed = false; }

    synchronized void onCandidateUp(long now) {
        spaceArmed = false;
        lastTapAt = now;
    }

    synchronized void onOverlayTap(String code, long now) {
        lastTapAt = now;
        if (!code.isEmpty()) onTapCode(code);
    }

    synchronized void onTapCode(String tapCode) {
        int baseLen = !tapCode.isEmpty() ? tapCode.length() : lastSnapshotCodeLen;
        if (baseLen > 0) {
            clickedCodeLen = baseLen;
            pendingPartialClick = true;
        }
    }

    synchronized boolean onSnapshotCode(String code) {
        if (code.isEmpty()) {
            resetPartialSelection();
            return false;
        }
        // Detect segmented long-sentence selection: tapped a candidate, did not commit,
        // and the remaining composition shortened -> yield trailing segments to native Doubao.
        if (pendingPartialClick) {
            if (code.length() < clickedCodeLen) {
                inPartialSelection = true;
                pendingPartialClick = false;
            } else if (code.length() > clickedCodeLen) {
                pendingPartialClick = false;
            }
        }
        lastSnapshotCodeLen = code.length();
        return inPartialSelection;
    }

    synchronized void resetPartialSelection() {
        pendingPartialClick = false;
        inPartialSelection = false;
        clickedCodeLen = 0;
    }

    // v1.2.0 keeps composing/tap history and pending commit across a candidate clear.
    synchronized void clearCandidates() {
        clearMergedSnapshot();
        resetPartialSelection();
        bar = BarSnapshot.EMPTY;
        spaceArmed = false;
    }

    synchronized void armPendingClick(String text, long now) {
        pendingClickText = text != null ? text : "";
        pendingClickAt = now;
    }

    synchronized void disarmPendingClick() {
        pendingClickText = "";
        pendingClickAt = 0L;
    }

    synchronized String clickOverride(String committed, long now, boolean consume) {
        String target = pendingClickText;
        if (target.isEmpty()) return null;
        boolean expired = now - pendingClickAt > CLICK_TTL_MS;
        if (expired || consume) disarmPendingClick();
        if (expired || committed.endsWith(target) || committed.length() > 6) return null;
        return target;
    }

    synchronized void armSpace(long now, BooleanSupplier voiceActive) {
        CandidateSnapshot page = merged;
        if (!isSupportedDictMode(page.mode) || page.injectedFirst() == null) return;
        // isAsrInput can stay true briefly after voice input; only yield to voice when the
        // actual composing string does not match our snapshot code.
        if (voiceActive.getAsBoolean()) {
            String cur = normalizeCode(lastComposing);
            String snap = normalizeCode(page.code);
            if (cur.isEmpty() || !cur.equals(snap)) return;
        }

        if (isSnapshotStale(page.code, now)) return;

        spaceArmed = true;
        spaceAt = now;
    }

    synchronized String resolveSpaceOrFirstOverride(String origin, long now, boolean allowFirstFix,
                                                  boolean recentEnter) {
        CandidateSnapshot page = merged;
        Choice first = page.injectedFirst();
        if (first == null || first.text.equals(origin)) {
            spaceArmed = false;
            return null;
        }

        boolean armed = spaceArmed;
        boolean armFresh = armed && (now - spaceAt <= SPACE_TTL_MS);
        if (armed) spaceArmed = false;

        if (isSnapshotStale(page.code, now)) return null;

        boolean allowed = armFresh;
        if (!allowed && allowFirstFix) {
            allowed = shouldFirstCommitFix(page, origin, now, recentEnter);
        }
        if (!allowed) return null;
        if (!shouldSpaceReplace(origin, page.engineFirst, page.code)) return null;
        return first.text;
    }

    private boolean shouldFirstCommitFix(CandidateSnapshot page, String origin, long now,
                                         boolean recentEnter) {
        String engFirst = page.engineFirst;
        if (engFirst == null || engFirst.isEmpty()) return false;
        String trimmed = origin.trim();
        if (!origin.equals(engFirst) && !trimmed.equals(engFirst)) return false;
        if (now - page.at > 1500L) return false;
        if (lastTapAt > 0 && now - lastTapAt <= 800L) return false;
        if (!pendingClickText.isEmpty() && now - pendingClickAt <= CLICK_TTL_MS) return false;

        String comp = normalizeCode(lastComposing);
        String snap = normalizeCode(page.code);
        if (!comp.isEmpty() && !comp.equals(snap)) return false;

        // Do not replace raw Latin letters committed by tapping bottom-right Enter key.
        return !recentEnter;
    }

    private boolean isSnapshotStale(String code, long now) {
        if (code == null || code.isEmpty()) return false;
        String comp = lastComposing;
        if (comp == null || comp.isEmpty()) return false;
        long at = composingAt;
        if (at <= 0 || now - at > STALE_GUARD_MS) return false;
        String cur = normalizeCode(comp);
        if (cur.isEmpty() || !isAsciiLetters(cur)) return false;
        String snap = normalizeCode(code);
        return !cur.equals(snap);
    }

    private static boolean shouldSpaceReplace(String origin, String engineFirst, String code) {
        String trimmed = origin.trim();
        if (trimmed.isEmpty()) return false;
        if (engineFirst != null && !engineFirst.isEmpty()
                && (origin.equals(engineFirst) || trimmed.equals(engineFirst))) {
            return true;
        }
        if (code != null && !code.isEmpty() && trimmed.equalsIgnoreCase(code)) {
            return true;
        }
        return containsHan(origin);
    }

    static String normalizeCode(String s) {
        if (s == null) return "";
        StringBuilder sb = new StringBuilder(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '\'' || c == '\u2019' || c == ' ' || c == '\u00a0' || c == '\t') continue;
            sb.append(Character.toLowerCase(c));
        }
        return sb.toString();
    }

    private static boolean isAsciiLetters(String s) {
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < 'a' || c > 'z') return false;
        }
        return !s.isEmpty();
    }

    private static boolean containsHan(String text) {
        for (int i = 0; i < text.length(); i++) {
            char c = text.charAt(i);
            if ((c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF)) return true;
        }
        return false;
    }
}
