package org.overmindcore.client;

import android.app.AlertDialog;
import android.app.NativeActivity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.os.Bundle;
import android.view.View;
import android.view.WindowManager;

public class OmcActivity extends NativeActivity {
    private volatile int dialogResult = -1;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        hideBars();
    }

    @Override
    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) hideBars();
    }

    private void hideBars() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    public String launchArgs() {
        String a = getIntent().getStringExtra("omc_args");
        return a == null ? "" : a;
    }

    public String clipboardText() {
        ClipboardManager cm = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
        ClipData clip = cm == null ? null : cm.getPrimaryClip();
        if (clip == null || clip.getItemCount() == 0) return "";
        CharSequence t = clip.getItemAt(0).coerceToText(this);
        return t == null ? "" : t.toString();
    }

    public void startDialog(final String title, final String message, final String yes, final String no) {
        dialogResult = -1;
        runOnUiThread(() -> {
            AlertDialog.Builder b = new AlertDialog.Builder(this).setTitle(title).setMessage(message).setCancelable(false)
                    .setPositiveButton(yes, (d, w) -> dialogResult = 1);
            if (no != null) b.setNegativeButton(no, (d, w) -> dialogResult = 0);
            b.show();
        });
    }

    public int pollDialog() {
        return dialogResult;
    }
}
