package org.epocanva.ime;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.Locale;

/** Compact English keyboard with an IME-local, horizontally scrollable preedit. */
final class KeyboardView extends LinearLayout {
    private static final int INK = 0xff182532, PANEL = 0xffdce4ec, ACTION = 0xffbbcbd9,
            ACCENT = 0xff09675e, PAPER = 0xfffcfdff;
    private final Runnable switchIme;
    private final HorizontalScrollView strip;
    private final LinearLayout candidates;
    private final LinearLayout keys;
    private EditorSession editor;
    private boolean shift;

    KeyboardView(Context context, Runnable switchIme) {
        super(context);
        this.switchIme = switchIme;
        setOrientation(VERTICAL);
        setLayoutDirection(LAYOUT_DIRECTION_LTR);
        setBackgroundColor(PANEL);
        setPadding(dp(3), dp(2), dp(3), dp(5));
        strip = new HorizontalScrollView(context);
        strip.setHorizontalScrollBarEnabled(false);
        candidates = new LinearLayout(context);
        candidates.setGravity(Gravity.CENTER_VERTICAL);
        strip.addView(candidates, new HorizontalScrollView.LayoutParams(
                LayoutParams.WRAP_CONTENT, LayoutParams.MATCH_PARENT));
        addView(strip, new LayoutParams(LayoutParams.MATCH_PARENT, dp(46)));
        keys = new LinearLayout(context);
        keys.setOrientation(VERTICAL);
        addView(keys);
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    void bind(EditorSession next) {
        editor = next;
        shift = false;
        rebuild();
        render();
    }

    private Button button(String text, int color, int sizeSp) {
        Button button = new Button(getContext());
        button.setAllCaps(false);
        button.setSingleLine(true);
        button.setText(text);
        button.setTextSize(sizeSp);
        button.setTextColor(color == ACCENT ? PAPER : INK);
        button.setMinWidth(0);
        button.setMinimumWidth(0);
        button.setMinHeight(0);
        button.setMinimumHeight(0);
        button.setPadding(0, 0, 0, 0);
        button.setStateListAnimator(null);
        button.setGravity(Gravity.CENTER);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(color);
        bg.setCornerRadius(dp(8));
        button.setBackground(new RippleDrawable(ColorStateList.valueOf(0x30154058), bg, null));
        return button;
    }

    private LinearLayout row() {
        LinearLayout row = new LinearLayout(getContext());
        keys.addView(row, new LayoutParams(LayoutParams.MATCH_PARENT, dp(50)));
        return row;
    }

    private void key(LinearLayout row, String label, int description, float weight,
                     int color, Runnable command) {
        EditorSession bound = editor;
        Button key = button(label, color, label.length() > 1 ? 15 : 20);
        if (description != 0) key.setContentDescription(getResources().getString(description));
        key.setOnClickListener(view -> {
            if (bound == null || editor != bound || !bound.active()) return;
            command.run();
            if (editor == bound) render();
        });
        LayoutParams layout = new LayoutParams(0, LayoutParams.MATCH_PARENT, weight);
        layout.setMargins(dp(2), dp(3), dp(2), dp(3));
        row.addView(key, layout);
    }

    private void letters(LinearLayout row, String chars) {
        for (int unit = 0; unit < chars.length(); ++unit) {
            String plain = chars.substring(unit, unit + 1);
            String letter = shift ? plain.toUpperCase(Locale.ROOT) : plain;
            key(row, letter, 0, 1, PAPER, () -> {
                if (editor.type(letter) && shift) {
                    shift = false;
                    rebuild();
                }
            });
        }
    }

    private void rebuild() {
        keys.removeAllViews();
        letters(row(), "1234567890");
        letters(row(), "qwertyuiop");
        letters(row(), "asdfghjkl");
        LinearLayout third = row();
        key(third, "⇧", R.string.shift, 1.5f, shift ? ACCENT : ACTION, () -> {
            shift = !shift;
            rebuild();
        });
        letters(third, "zxcvbnm");
        key(third, "⌫", R.string.delete, 1.5f, ACTION, () -> editor.backspace());
        LinearLayout last = row();
        key(last, "⌨", R.string.switch_ime, 1.4f, ACTION, switchIme);
        key(last, "'", 0, 1, PAPER, () -> editor.type("'"));
        key(last, "Space", R.string.space, 4.3f, PAPER, () -> editor.separator(" "));
        key(last, ",", 0, 1, PAPER, () -> editor.separator(","));
        key(last, ".", 0, 1, PAPER, () -> editor.separator("."));
        key(last, "↵", R.string.enter, 1.6f, ACCENT, () -> editor.enter());
    }

    void render() {
        candidates.removeAllViews();
        strip.scrollTo(0, 0);
        EditorSession bound = editor;
        if (bound == null || !bound.active()) return;
        EditorSession.Menu menu = bound.menu();
        if (menu == null || menu.count() == 0) {
            TextView hint = new TextView(getContext());
            hint.setText(bound.predictive() ? R.string.ready : R.string.direct);
            hint.setTextColor(INK);
            hint.setPadding(dp(14), 0, dp(14), 0);
            candidates.addView(hint);
            return;
        }
        for (int row = 0; row < menu.count(); ++row) {
            int selected = row;
            boolean literal = row == 0 && !menu.preedit().isEmpty();
            Button candidate = button(menu.label(row), literal ? ACCENT : PANEL, 17);
            candidate.setTypeface(Typeface.DEFAULT, literal ? Typeface.BOLD : Typeface.NORMAL);
            candidate.setPadding(dp(14), 0, dp(14), 0);
            candidate.setOnClickListener(view -> {
                if (editor != bound || menu != bound.menu()) return;
                bound.choose(menu, selected);
                if (editor == bound) render();
            });
            candidates.addView(candidate, new LayoutParams(LayoutParams.WRAP_CONTENT, dp(42)));
        }
    }
}
