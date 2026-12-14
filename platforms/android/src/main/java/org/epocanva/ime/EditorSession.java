package org.epocanva.ime;

/** One binding per onStartInput, even if Android reuses the InputConnection.
 * All calls are on the IME thread. The editor owns its entire document. */
final class EditorSession implements AutoCloseable {
    interface Host {
        boolean current();
        boolean commit(String text);
        boolean backspace();
        boolean enter();
    }

    static final class Menu {
        private final long[] ids = new long[3 + NativeBridge.ROWS];
        private final String[] texts = new String[1 + NativeBridge.ROWS];
        int count() { return (int) ids[2]; }
        String label(int row) { return texts[row + 1]; }
        String preedit() { return texts[0]; }
    }

    private final Host host;
    private final boolean normal;
    private long session, generation;
    private boolean closed;
    private Menu menu;

    EditorSession(Host host, boolean normal) {
        this.host = host;
        this.normal = normal;
    }

    void attach(long runtime) {
        if (!normal || !active() || session != 0 || runtime == 0) return;
        long[] pair = new long[2];
        if (NativeBridge.open(runtime, true, pair) == NativeBridge.OK) {
            session = pair[0];
            generation = pair[1];
        }
    }

    Menu menu() { return menu; }
    boolean active() { return !closed && host.current(); }
    boolean predictive() { return session != 0; }
    private String raw() { return menu == null ? "" : menu.preedit(); }

    private boolean publish(String text) {
        Menu next = new Menu();
        if (NativeBridge.input(session, generation, text, next.ids, next.texts) != NativeBridge.OK)
            return false;
        menu = next;
        return true;
    }

    // A rejected or uncertain write retires this binding. Never retry it,
    // including a subsequent key delivered before Android's finish callback.
    private boolean completed(boolean accepted) {
        if (accepted && active()) return true;
        close();
        return false;
    }

    boolean type(String letter) {
        if (!active()) return false;
        // No model, sensitive, or unclassified: never even buffer the key.
        if (!predictive()) return completed(host.commit(letter));
        return publish(raw() + letter);
    }

    boolean backspace() {
        if (!active()) return false;
        String text = raw();
        if (text.isEmpty()) {
            menu = null;
            return completed(host.backspace());
        }
        int keepUtf16 = NativeBridge.previous(text);
        if (keepUtf16 < 0 || keepUtf16 >= text.length()) return false;
        if (keepUtf16 == 0) {
            // Also retire the native tokens when the last cluster disappears.
            boolean cleared = publish("");
            menu = null;
            return cleared;
        }
        return publish(text.substring(0, keepUtf16));
    }

    boolean choose(Menu shown, int row) {
        return select(shown, row, "");
    }

    private boolean select(Menu shown, int row, String suffix) {
        if (!active() || shown == null || menu != shown || row < 0 || row >= shown.count())
            return false;
        long[] token = new long[1];
        String[] text = new String[1];
        if (NativeBridge.select(session, shown.ids[0], shown.ids[1], shown.ids[row + 3], token, text)
                != NativeBridge.OK) return false;
        menu = null;
        boolean accepted = false;
        try {
            accepted = active() && host.commit(text[0] + suffix);
        } finally {
            // A reentrant start/finish may have already destroyed this session.
            if (!closed) {
                int status = NativeBridge.ack(session, generation, token[0], accepted && active());
                if (status != NativeBridge.OK || !accepted || !active()) close();
            }
        }
        if (!completed(accepted)) return false;
        if (suffix.equals(" ")) publish("");
        return true;
    }

    boolean separator(String symbol) {
        if (!active()) return false;
        // Row zero of a non-empty preedit is always the explicit literal.
        if (!raw().isEmpty()) return select(menu, 0, symbol);
        menu = null;
        if (!completed(host.commit(symbol))) return false;
        if (predictive() && symbol.equals(" ")) publish("");
        return true;
    }

    boolean enter() {
        if (!active()) return false;
        if (!raw().isEmpty() && !select(menu, 0, "")) return false;
        menu = null;
        return active() && completed(host.enter());
    }

    @Override public void close() {
        closed = true;
        menu = null;
        if (session != 0) NativeBridge.close(session);
        session = generation = 0;
    }
}
