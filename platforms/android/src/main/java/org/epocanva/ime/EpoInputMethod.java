package org.epocanva.ime;

import android.inputmethodservice.InputMethodService;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;

/** Offline keyboard. Only the keyboard owns preedit, never the host document. */
public final class EpoInputMethod extends InputMethodService {
    private final Handler main = new Handler(Looper.getMainLooper());
    private long runtime;
    private boolean destroyed;
    private Binding binding;
    private EditorSession editor;
    private KeyboardView keyboard;

    private byte[] asset(String name, int limitBytes) throws IOException {
        try (InputStream input = getAssets().open("data/backend/en/" + name);
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[32768];
            for (int n; (n = input.read(buffer)) != -1;) {
                if (n > limitBytes - output.size()) throw new IOException();
                output.write(buffer, 0, n);
            }
            return output.toByteArray();
        }
    }

    @Override public void onCreate() {
        super.onCreate();
        // Only immutable package data crosses threads. Bind the session on main.
        new Thread(() -> {
            long[] result = new long[1];
            try {
                if (NativeBridge.create(asset("model.tsv", 16 * 1024 * 1024),
                        asset("abbreviations.tsv", 65536), result) != NativeBridge.OK) return;
            } catch (IOException | LinkageError unavailable) {
                return; // Keep direct input available without logging user data.
            }
            if (!main.post(() -> {
                if (destroyed) {
                    NativeBridge.release(result[0]);
                    return;
                }
                runtime = result[0];
                if (editor != null) editor.attach(runtime);
                refresh();
            })) NativeBridge.release(result[0]);
        }, "EpoCanvaAssets").start();
    }

    private final class Binding implements EditorSession.Host {
        final InputConnection connection;
        final EditorInfo info;
        // Keep only the expected caret in UTF-16 code units, never host text.
        // This is used to invalidate stale suggestions, never to address a write.
        int expectedUtf16;
        boolean awaitingSelection;
        boolean foreignComposition;
        Binding(InputConnection connection, EditorInfo info) {
            this.connection = connection;
            this.info = info;
            expectedUtf16 = info.initialSelStart;
        }
        boolean bound() {
            return binding == this && !destroyed && connection != null && getCurrentInputStarted()
                    && getCurrentInputConnection() == connection && getCurrentInputEditorInfo() == info;
        }
        @Override public boolean current() { return bound() && !foreignComposition; }
        @Override public boolean commit(String text) {
            if (!current()) return false;
            if (editor.predictive() && expectedUtf16 >= 0 && expectedUtf16 <= Integer.MAX_VALUE - text.length()) {
                expectedUtf16 += text.length();
                awaitingSelection = true;
            }
            return connection.commitText(text, 1);
        }
        @Override public boolean backspace() {
            // InputConnection supplies no lock over a full document snapshot.
            // Delegate to the editor, never splice a guessed UTF-16 range.
            long now = SystemClock.uptimeMillis();
            return current() && connection.sendKeyEvent(new KeyEvent(now, now, KeyEvent.ACTION_DOWN,
                    KeyEvent.KEYCODE_DEL, 0)) && current() && connection.sendKeyEvent(
                    new KeyEvent(now, SystemClock.uptimeMillis(), KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DEL, 0));
        }
        @Override public boolean enter() {
            if (!current()) return false;
            int action = info.imeOptions & EditorInfo.IME_MASK_ACTION;
            if ((info.imeOptions & EditorInfo.IME_FLAG_NO_ENTER_ACTION) == 0
                    && action != EditorInfo.IME_ACTION_UNSPECIFIED && action != EditorInfo.IME_ACTION_NONE)
                return connection.performEditorAction(action);
            return commit("\n");
        }
    }

    private void reset() {
        binding = null;
        if (editor != null) editor.close();
        editor = null;
        if (keyboard != null) keyboard.bind(null);
    }

    private void bind(EditorInfo info, boolean allowSuggestions) {
        reset();
        InputConnection connection = getCurrentInputConnection();
        if (info == null || connection == null || destroyed) return;
        binding = new Binding(connection, info);
        editor = new EditorSession(binding, allowSuggestions && FieldPolicy.normal(
                info.inputType, info.imeOptions, info.initialSelStart, info.initialSelEnd));
        editor.attach(runtime);
        if (keyboard != null) keyboard.bind(editor);
    }

    @Override public void onStartInput(EditorInfo info, boolean restarting) {
        super.onStartInput(info, restarting);
        bind(info, true);
    }
    @Override public void onStartInputView(EditorInfo info, boolean restarting) {
        super.onStartInputView(info, restarting);
        if (binding == null || !binding.bound()) bind(info, true);
    }
    @Override public void onUpdateSelection(int oldStartUtf16, int oldEndUtf16,
            int startUtf16, int endUtf16, int composingStartUtf16, int composingEndUtf16) {
        super.onUpdateSelection(oldStartUtf16, oldEndUtf16, startUtf16, endUtf16,
                composingStartUtf16, composingEndUtf16);
        if (binding == null || !binding.bound()) return;
        if (FieldPolicy.foreignComposition(composingStartUtf16, composingEndUtf16)) {
            binding.foreignComposition = true;
            editor.close();
            refresh();
            return;
        }
        boolean valid = startUtf16 >= 0 && startUtf16 == endUtf16;
        boolean expected = valid && binding.awaitingSelection && binding.expectedUtf16 == startUtf16;
        boolean moved = oldStartUtf16 != startUtf16 || oldEndUtf16 != endUtf16;
        if (binding.foreignComposition || !valid || (moved && !expected && editor.predictive())) {
            bind(binding.info, valid);
        }
        if (binding != null) {
            binding.awaitingSelection = false;
            binding.expectedUtf16 = valid ? startUtf16 : -1;
        }
    }
    // The default finish callbacks call finishComposingText on the host. We
    // never created a host span, so only discard our own state.
    @Override public void onFinishInputView(boolean finishingInput) { reset(); }
    @Override public void onFinishCandidatesView(boolean finishingInput) { reset(); }
    @Override public void onFinishInput() { reset(); }
    @Override public void onUnbindInput() { reset(); super.onUnbindInput(); }
    @Override public boolean onEvaluateFullscreenMode() { return false; }
    @Override public void onDestroy() {
        destroyed = true;
        reset();
        if (runtime != 0) NativeBridge.release(runtime);
        runtime = 0;
        keyboard = null;
        super.onDestroy();
    }
    private void refresh() { if (keyboard != null) keyboard.render(); }
    @Override public View onCreateInputView() {
        if (keyboard != null) keyboard.bind(null);
        keyboard = new KeyboardView(this, () -> getSystemService(InputMethodManager.class).showInputMethodPicker());
        keyboard.bind(editor);
        return keyboard;
    }
}
