package org.overmindcore.client;

import android.content.Context;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

final class TextInputView extends View {
    private final TypedText typed;

    TextInputView(Context context, TypedText typed) {
        super(context);
        this.typed = typed;
        setFocusable(true);
        setFocusableInTouchMode(true);
    }

    void show() {
        setVisibility(VISIBLE);
        requestFocus();
        InputMethodManager imm = keyboard();
        if (imm == null) return;
        imm.restartInput(this);
        imm.showSoftInput(this, 0);
    }

    void hide() {
        InputMethodManager imm = keyboard();
        if (imm != null) imm.hideSoftInputFromWindow(getWindowToken(), 0);
        clearFocus();
        setVisibility(GONE);
    }

    private InputMethodManager keyboard() {
        return (InputMethodManager) getContext().getSystemService(Context.INPUT_METHOD_SERVICE);
    }

    @Override
    public boolean onCheckIsTextEditor() {
        return true;
    }

    @Override
    public InputConnection onCreateInputConnection(EditorInfo info) {
        info.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        info.imeOptions = EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_FULLSCREEN;
        return new BaseInputConnection(this, false) {
            @Override
            public boolean setComposingText(CharSequence text, int cursor) {
                typed.compose(text);
                return true;
            }

            @Override
            public boolean commitText(CharSequence text, int cursor) {
                typed.commit(text);
                return true;
            }

            @Override
            public boolean finishComposingText() {
                typed.finish();
                return true;
            }

            @Override
            public boolean deleteSurroundingText(int before, int after) {
                typed.delete(before);
                return true;
            }

            @Override
            public boolean performEditorAction(int action) {
                typed.enter();
                return true;
            }

            @Override
            public boolean sendKeyEvent(KeyEvent e) {
                if (e.getAction() != KeyEvent.ACTION_DOWN) return true;
                if (e.getKeyCode() == KeyEvent.KEYCODE_DEL) typed.delete(1);
                else if (e.getKeyCode() == KeyEvent.KEYCODE_ENTER) typed.enter();
                else if (e.getUnicodeChar() != 0) typed.commit(String.valueOf((char) e.getUnicodeChar()));
                return true;
            }
        };
    }
}
