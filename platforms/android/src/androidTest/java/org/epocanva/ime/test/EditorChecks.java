package org.epocanva.ime.test;

import android.app.Activity;
import android.os.Bundle;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputConnectionWrapper;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/** Interactive Android-only acceptance fixture. Enter synthetic data only. */
public final class EditorChecks extends Activity {
    private int staleWrites;
    private TextView result;

    private final class Field extends EditText {
        private int generation;
        Field(String hint, int type) {
            super(EditorChecks.this);
            setHint(hint);
            setInputType(type);
            setSaveEnabled(false);
            setImeOptions(EditorInfo.IME_ACTION_NONE);
            if (android.os.Build.VERSION.SDK_INT >= 26) setImportantForAutofill(IMPORTANT_FOR_AUTOFILL_NO);
        }
        @Override public InputConnection onCreateInputConnection(EditorInfo info) {
            InputConnection base = super.onCreateInputConnection(info);
            if (base == null) return null;
            int opened = ++generation;
            return new InputConnectionWrapper(base, false) {
                private boolean current() {
                    if (opened == generation && hasFocus()) return true;
                    ++staleWrites;
                    result.setText("FAIL · inactive connection received an edit");
                    return false;
                }
                @Override public boolean commitText(CharSequence text, int cursorUtf16) {
                    return current() && super.commitText(text, cursorUtf16);
                }
                @Override public boolean setComposingText(CharSequence text, int cursorUtf16) {
                    return current() && super.setComposingText(text, cursorUtf16);
                }
                @Override public boolean deleteSurroundingText(int beforeUtf16, int afterUtf16) {
                    return current() && super.deleteSurroundingText(beforeUtf16, afterUtf16);
                }
                @Override public boolean sendKeyEvent(KeyEvent event) {
                    return current() && super.sendKeyEvent(event);
                }
                @Override public boolean performEditorAction(int action) {
                    return current() && super.performEditorAction(action);
                }
            };
        }
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        ScrollView scroll = new ScrollView(this);
        LinearLayout form = new LinearLayout(this);
        form.setOrientation(LinearLayout.VERTICAL);
        int inset = Math.round(16 * getResources().getDisplayMetrics().density);
        form.setPadding(inset, inset, inset, inset);
        scroll.addView(form);
        TextView instructions = new TextView(this);
        instructions.setText("Select EpoCanva on a test device. Use only the samples below.\n"
                + "1. Wait for English · US. Type brb and tap the full expansion.\n"
                + "2. Type hel in the same field. While suggestions are visible, switch to field 2. "
                + "The old menu must disappear. Type Shift, h, i, Space.\n"
                + "3. Put the caret after the flag. Press Backspace once.\n"
                + "4. In the PIN field verify Direct input with no suggestions. Tap 1 then 2.");
        form.addView(instructions);
        Field first = new Field("1 · Expansion", InputType.TYPE_CLASS_TEXT);
        Field second = new Field("2 · Literal", InputType.TYPE_CLASS_TEXT);
        Field cluster = new Field("3 · Editor deletion", InputType.TYPE_CLASS_TEXT);
        cluster.setText("a🇫🇷");
        cluster.setSelection(cluster.length()); // UTF-16 code units
        Field pin = new Field("4 · Synthetic PIN", InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_VARIATION_PASSWORD);
        form.addView(first);
        form.addView(second);
        form.addView(cluster);
        form.addView(pin);
        Button check = new Button(this);
        check.setText("Check editor results");
        form.addView(check);
        result = new TextView(this);
        form.addView(result);
        check.setOnClickListener(view -> {
            boolean pass = staleWrites == 0 && "be right back".contentEquals(first.getText())
                    && "Hi ".contentEquals(second.getText()) && "a".contentEquals(cluster.getText())
                    && pin.length() == 2; // UTF-16 code units, never copy the PIN
            result.setText((pass ? "PASS" : "FAIL") + " · editor contents and focus · stale writes=" + staleWrites);
        });
        setContentView(scroll);
    }
}
