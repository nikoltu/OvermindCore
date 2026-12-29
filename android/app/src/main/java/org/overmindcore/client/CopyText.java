package org.overmindcore.client;

import android.content.Context;

import java.util.Locale;

final class CopyText {
    private CopyText() {}

    static String gb(long bytes) { return String.format(Locale.getDefault(), "%.1f", bytes / 1e9); }

    static String size(Context c, CopyJob j) { return c.getString(R.string.copy_size, gb(j.done()), gb(j.all())); }

    static String speed(Context c, CopyJob j) {
        return j.speed() <= 0 ? "" : c.getString(R.string.copy_speed, String.format(Locale.getDefault(), "%.0f", j.speed() / 1e6));
    }

    static String left(Context c, long seconds) {
        if (seconds < 0) return c.getString(R.string.copy_wait);
        if (seconds < 60) return c.getString(R.string.time_seconds);
        long minutes = (seconds + 59) / 60;
        return minutes < 60 ? c.getString(R.string.time_minutes, minutes) : c.getString(R.string.time_hours, minutes / 60, minutes % 60);
    }

    static String line(Context c, CopyJob j) {
        String speed = speed(c, j);
        return speed.isEmpty() ? size(c, j) : size(c, j) + "  \u00b7  " + speed + "  \u00b7  " + left(c, j.secondsLeft());
    }
}
