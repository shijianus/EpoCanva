package org.epocanva.ime;

import android.text.InputType;
import android.view.inputmethod.EditorInfo;

/** Only ordinary text with a known collapsed selection gets predictions. */
final class FieldPolicy {
    private FieldPolicy() {}

    // The keyboard never creates a host composing span, so even a partial
    // range reported by the editor must be treated as foreign.
    static boolean foreignComposition(int startUtf16, int endUtf16) {
        return startUtf16 != -1 || endUtf16 != -1;
    }

    static boolean normal(int type, int options, int startUtf16, int endUtf16) {
        return (type & InputType.TYPE_MASK_CLASS) == InputType.TYPE_CLASS_TEXT
                && (type & InputType.TYPE_MASK_VARIATION) == InputType.TYPE_TEXT_VARIATION_NORMAL
                && (type & (InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS | InputType.TYPE_TEXT_FLAG_AUTO_COMPLETE)) == 0
                && (options & EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING) == 0
                && startUtf16 >= 0 && startUtf16 == endUtf16;
    }
}
