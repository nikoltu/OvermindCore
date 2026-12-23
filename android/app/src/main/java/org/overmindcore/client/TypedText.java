package org.overmindcore.client;

final class TypedText {
    private final StringBuilder out = new StringBuilder();
    private int composing;

    synchronized void clear() {
        out.setLength(0);
        composing = 0;
    }

    synchronized void compose(CharSequence text) {
        erase(composing);
        composing = append(text);
    }

    synchronized void commit(CharSequence text) {
        erase(composing);
        composing = 0;
        append(text);
    }

    synchronized void finish() {
        composing = 0;
    }

    synchronized void delete(int count) {
        composing = Math.max(0, composing - count);
        erase(count);
    }

    synchronized void enter() {
        composing = 0;
        out.append('\n');
    }

    synchronized String take() {
        String s = out.toString();
        out.setLength(0);
        return s;
    }

    private void erase(int count) {
        for (int i = 0; i < count; ++i) out.append('\b');
    }

    private int append(CharSequence text) {
        int n = 0;
        for (int i = 0; text != null && i < text.length(); ++i) {
            char c = text.charAt(i);
            if (c < 0x20 || c >= 0x7F) continue;
            out.append(c);
            ++n;
        }
        return n;
    }
}
