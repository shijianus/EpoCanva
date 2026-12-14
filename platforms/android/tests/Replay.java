package org.epocanva.ime;

import java.nio.file.Files;
import java.nio.file.Path;
import static android.text.InputType.*;
import static android.view.inputmethod.EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING;
import static org.epocanva.ime.NativeBridge.*;

/** Real JNI and product data. Host models editor acceptance only, never Android IPC. */
public final class Replay {
    private static int checks;
    private static void check(boolean condition) {
        if (!condition) throw new AssertionError("check " + (checks + 1));
        checks++;
    }
    private static final class Field implements EditorSession.Host {
        boolean valid = true, accept = true;
        int writes, deletes, enters;
        String last;
        Runnable onWrite;
        public boolean current() { return valid; }
        public boolean commit(String text) {
            writes++;
            last = text;
            if (onWrite != null) onWrite.run();
            return accept;
        }
        public boolean backspace() { ++deletes; return accept; }
        public boolean enter() { ++enters; return accept; }
    }

    private static void bridge(long runtime) throws Exception {
        long[] pair = new long[2];
        check(open(runtime, false, pair) == DENIED && pair[0] == 0);
        check(open(runtime, true, new long[1]) == INVALID);
        check(open(runtime, true, pair) == OK);
        long session = pair[0], generation = pair[1];
        long[] ids = new long[3 + ROWS];
        String[] text = new String[1 + ROWS];
        int[] wrong = new int[2];
        Thread other = new Thread(() -> {
            wrong[0] = input(session, generation, "a", ids, text);
            wrong[1] = close(session);
        });
        other.start();
        other.join();
        check(wrong[0] == WRONG_THREAD && wrong[1] == WRONG_THREAD);
        check(release(runtime) == BUSY);
        for (String invalid : new String[] { null, "\uD800", "\uDC00", "a\0b", "a".repeat(257) })
            check(input(session, generation, invalid, ids, text) == INVALID);
        check(input(session, generation, "a", new long[1], text) == INVALID);
        check(input(session, generation, "a", ids, new String[0]) == INVALID);
        check(input(session, generation, "A🚀", ids, text) == OK && text[0].equals("A🚀"));
        check(input(session, generation, "hel", ids, text) == OK && ids[2] > 1);
        long oldVersion = ids[1], oldCandidate = ids[4];
        for (int i = 0; i < 1024; ++i) {
            check(input(session, generation, "hel", ids, text) == OK && ids[0] == generation);
        }
        long[] token = new long[1];
        String[] commit = new String[1];
        check(select(session, generation, oldVersion, oldCandidate, token, commit) == STALE);
        check(select(session, generation, ids[1], oldCandidate, token, commit) == STALE);
        check(select(session, generation, ids[1], ids[4], token, commit) == OK);
        check(commit[0].equals(text[2]) && token[0] > 0);
        check(ack(session, generation, token[0], false) == OK);
        check(ack(session, generation, token[0], true) == STALE);
        check(close(session) == OK && close(session) == CLOSED);
        check(input(session, generation, "a", ids, text) == CLOSED);
        check(open(runtime, true, pair) == OK && pair[0] != session && pair[1] != generation);
        check(input(pair[0], generation, "a", ids, text) == STALE);
        check(select(pair[0], pair[1], oldVersion, oldCandidate, token, commit) == STALE);
        check(close(pair[0]) == OK);
        check(previous("\ud800") == -1 && previous(null) == -1 && previous("") == -1);
        for (String cluster : new String[] { "e\u0301", "👩🏽‍💻", "🇫🇷", "\r\n", "🚀", "क्ष" })
            check(previous("a" + cluster) == 1);
        System.out.println("PASS checked JNI, 1024 snapshots, UTF-16, clusters, thread, generation, stale IDs");
    }

    private static void editor(long runtime) {
        Field old = new Field();
        EditorSession first = new EditorSession(old, true);
        first.attach(runtime);
        check(first.predictive() && first.type("h") && first.type("e"));
        EditorSession.Menu stale = first.menu();
        check(first.type("l") && !first.choose(stale, 1) && old.writes == 0);
        EditorSession.Menu shown = first.menu();
        check(shown.preedit().equals("hel") && shown.count() > 1);
        check(first.choose(shown, 1) && old.writes == 1 && shown.label(1).equals(old.last));
        check(!first.choose(shown, 1) && old.writes == 1);
        check(first.separator(" ") && first.menu().count() > 0 && old.writes == 2);
        check(first.type("a") && first.type("👩🏽‍💻") && first.backspace());
        check(first.menu().preedit().equals("a") && old.deletes == 0);
        check(first.backspace() && first.menu() == null && first.backspace() && old.deletes == 1);
        check(first.type("b") && first.type("r") && first.type("b"));
        shown = first.menu();
        check(shown.label(1).equals("be right back"));
        old.valid = false;
        check(!first.choose(shown, 1) && !first.enter() && !first.backspace());
        first.close();
        first.close();
        old.valid = true;
        check(!first.separator(" ") && old.writes == 2 && old.enters == 0 && old.deletes == 1);
        Field current = new Field();
        try (EditorSession second = new EditorSession(current, true)) {
            second.attach(runtime);
            check(!second.choose(shown, 1) && current.writes == 0);
            check(second.type("H") && second.type("i") && second.separator(" "));
            check(current.writes == 1 && current.last.equals("Hi "));
            current.accept = false;
            check(second.type("a") && !second.enter() && current.enters == 0);
            current.accept = true;
            check(!second.type("b") && !second.enter() && !second.backspace());
            check(current.writes == 2 && current.deletes == 0 && current.enters == 0);
        }
        try (EditorSession rebound = new EditorSession(current, true)) {
            rebound.attach(runtime);
            current.onWrite = () -> current.valid = false;
            check(rebound.type("b") && !rebound.enter() && current.enters == 0);
            current.valid = true;
            check(!rebound.type("c") && current.writes == 3);
        }
        for (int operation = 0; operation < 4; ++operation) {
            Field rejected = new Field();
            rejected.accept = false;
            try (EditorSession directOnly = new EditorSession(rejected, false)) {
                check(!switch (operation) {
                    case 0 -> directOnly.type("a");
                    case 1 -> directOnly.separator(" ");
                    case 2 -> directOnly.enter();
                    default -> directOnly.backspace();
                });
                rejected.accept = true;
                check(!directOnly.type("b") && !directOnly.active());
                check(rejected.writes + rejected.enters + rejected.deletes == 1);
            }
        }
        Field direct = new Field();
        try (EditorSession sensitive = new EditorSession(direct, false)) {
            sensitive.attach(runtime);
            check(!sensitive.predictive() && sensitive.type("1") && sensitive.menu() == null);
            check(!sensitive.choose(shown, 1) && direct.writes == 1);
        }
        try (EditorSession unavailable = new EditorSession(direct, true)) {
            unavailable.attach(0);
            check(!unavailable.predictive() && unavailable.type("z") && unavailable.menu() == null);
        }
        System.out.println("PASS editor replay, prediction, selection, failed writes, old-field isolation, direct input");
    }

    private static void fields() {
        check(!FieldPolicy.foreignComposition(-1, -1));
        check(FieldPolicy.foreignComposition(0, 4));
        check(FieldPolicy.foreignComposition(-1, 4));
        check(FieldPolicy.foreignComposition(0, -1));
        check(FieldPolicy.normal(TYPE_CLASS_TEXT, 0, 0, 0));
        check(FieldPolicy.normal(TYPE_CLASS_TEXT | TYPE_TEXT_FLAG_MULTI_LINE, 0, 5, 5));
        for (int type : new int[] { TYPE_NULL, TYPE_CLASS_TEXT | TYPE_TEXT_VARIATION_PASSWORD,
                TYPE_CLASS_TEXT | TYPE_TEXT_VARIATION_VISIBLE_PASSWORD,
                TYPE_CLASS_TEXT | TYPE_TEXT_VARIATION_WEB_PASSWORD,
                TYPE_CLASS_TEXT | TYPE_TEXT_VARIATION_EMAIL_ADDRESS,
                TYPE_CLASS_TEXT | TYPE_TEXT_FLAG_NO_SUGGESTIONS,
                TYPE_CLASS_TEXT | TYPE_TEXT_FLAG_AUTO_COMPLETE,
                TYPE_CLASS_NUMBER | TYPE_NUMBER_VARIATION_PASSWORD, TYPE_CLASS_NUMBER,
                TYPE_CLASS_PHONE, TYPE_CLASS_DATETIME }) {
            check(!FieldPolicy.normal(type, 0, 0, 0));
        }
        check(!FieldPolicy.normal(TYPE_CLASS_TEXT, IME_FLAG_NO_PERSONALIZED_LEARNING, 0, 0));
        check(!FieldPolicy.normal(TYPE_CLASS_TEXT, 0, -1, -1));
        check(!FieldPolicy.normal(TYPE_CLASS_TEXT, 0, 0, 1));
        System.out.println("PASS SDK field classification, opt-out, unknown and noncollapsed selection");
    }

    public static void main(String[] args) throws Exception {
        fields();
        Path assets = Path.of(args[0]);
        long[] runtime = new long[1];
        check(create(null, null, runtime) == RESOURCE && runtime[0] == 0);
        byte[] model = Files.readAllBytes(assets.resolve("model.tsv"));
        byte[] expansions = Files.readAllBytes(assets.resolve("abbreviations.tsv"));
        model[0] ^= 1;
        check(create(model, expansions, runtime) == RESOURCE && runtime[0] == 0);
        model[0] ^= 1;
        check(create(model, expansions, runtime) == OK && runtime[0] > 0);
        bridge(runtime[0]);
        editor(runtime[0]);
        check(release(runtime[0]) == OK && release(runtime[0]) == CLOSED);
        check(open(runtime[0], true, new long[2]) == CLOSED);
        System.out.println("PASS checks=" + checks);
    }
}
