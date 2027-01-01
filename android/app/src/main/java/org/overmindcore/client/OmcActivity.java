package org.overmindcore.client;

import android.app.AlertDialog;
import android.app.Dialog;
import android.app.NativeActivity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.content.IntentFilter;
import android.content.pm.ApplicationInfo;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.view.Window;
import android.view.ViewGroup;
import android.os.PowerManager;
import android.view.DisplayCutout;
import android.view.RoundedCorner;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.nio.ByteBuffer;

public class OmcActivity extends NativeActivity {
    private volatile int dialogResult = -1;
    private AlertDialog dialog;
    private Dialog loading;
    private ProgressBar loadingBar;
    private volatile SplashView splash;
    private WifiManager.MulticastLock multicast;
    private boolean multicastWanted;
    private boolean started;
    private final TypedText typed = new TypedText();
    private TextInputView textInput;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        hideBars();
        showLoading();
    }

    private View oldLoading() {
        final float dp = getResources().getDisplayMetrics().density;
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER);
        box.setBackgroundColor(Color.rgb(0x0a, 0x0e, 0x16));
        ImageView mark = new ImageView(this);
        mark.setImageResource(R.mipmap.ic_launcher);
        box.addView(mark, new LinearLayout.LayoutParams(Math.round(96 * dp), Math.round(96 * dp)));
        TextView text = new TextView(this);
        text.setText(R.string.loading);
        text.setTextSize(16);
        text.setTextColor(Color.rgb(0xd6, 0xe6, 0xf5));
        text.setPadding(0, Math.round(18 * dp), 0, Math.round(10 * dp));
        box.addView(text, new LinearLayout.LayoutParams(-2, -2));
        loadingBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        loadingBar.setMax(100);
        loadingBar.setIndeterminate(true);
        loadingBar.setProgressTintList(ColorStateList.valueOf(Color.rgb(0x2a, 0x8a, 0xff)));
        loadingBar.setIndeterminateTintList(ColorStateList.valueOf(Color.rgb(0x2a, 0x8a, 0xff)));
        box.addView(loadingBar, new LinearLayout.LayoutParams(Math.round(320 * dp), -2));
        return box;
    }

    private static boolean splashOld() {
        String v = System.getenv("OMC_SPLASH_OLD");
        return v != null && !v.isEmpty() && v.charAt(0) != '0';
    }

    private void showLoading() {
        final View box;
        if (splashOld()) box = oldLoading();
        else box = splash = new SplashView(this);
        loading = new Dialog(this, android.R.style.Theme_Black_NoTitleBar_Fullscreen);
        loading.setCancelable(false);
        loading.setContentView(box);
        Window w = loading.getWindow();
        if (w != null) {
            w.setFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE, WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
            w.setBackgroundDrawable(new ColorDrawable(Color.rgb(0x0a, 0x0e, 0x16)));
            w.getAttributes().layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            w.getDecorView().setSystemUiVisibility(getWindow().getDecorView().getSystemUiVisibility());
        }
        loading.show();
    }

    public void setLoading(final int percent) {
        runOnUiThread(() -> {
            if (loading == null) return;
            if (percent < 0) {
                loading.dismiss();
                loading = null;
                splash = null;
                return;
            }
            if (percent > 0 && loadingBar != null) {
                loadingBar.setIndeterminate(false);
                loadingBar.setProgress(percent);
            }
        });
    }

    public void loadingLayer(int id, int x, int y, int w, int h, int viewW, int viewH, ByteBuffer rgba) {
        SplashView v = splash;
        if (v != null) v.layer(id, x, y, w, h, viewW, viewH, rgba);
    }

    @Override
    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) hideBars();
    }

    @Override
    protected void onStart() {
        super.onStart();
        started = true;
        applyMulticast();
    }

    @Override
    protected void onStop() {
        started = false;
        applyMulticast();
        super.onStop();
    }

    public void setMulticast(final boolean on) {
        runOnUiThread(() -> {
            multicastWanted = on;
            applyMulticast();
        });
    }

    private void applyMulticast() {
        final boolean hold = multicastWanted && started;
        if (hold && multicast == null) {
            WifiManager wifi = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
            if (wifi == null) return;
            multicast = wifi.createMulticastLock("overmindcore");
            multicast.setReferenceCounted(false);
        }
        if (multicast == null || multicast.isHeld() == hold) return;
        if (hold) multicast.acquire();
        else multicast.release();
    }

    @Override
    protected void onDestroy() {
        if (dialog != null) dialog.dismiss();
        dialog = null;
        if (loading != null) loading.dismiss();
        loading = null;
        splash = null;
        super.onDestroy();
    }

    private void hideBars() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    public void showTextInput() {
        typed.clear();
        runOnUiThread(() -> {
            getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING);
            if (textInput == null) {
                textInput = new TextInputView(this, typed);
                addContentView(textInput, new ViewGroup.LayoutParams(1, 1));
            }
            textInput.show();
        });
    }

    public void hideTextInput() {
        runOnUiThread(() -> {
            if (textInput != null) textInput.hide();
            typed.clear();
            hideBars();
        });
    }

    public String takeTypedText() {
        return typed.take();
    }

    public int batteryTenths() {
        Intent i = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        return i == null ? Integer.MIN_VALUE : i.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, Integer.MIN_VALUE);
    }

    public int thermalStatus() {
        PowerManager pm = (PowerManager) getSystemService(POWER_SERVICE);
        return pm == null ? -1 : pm.getCurrentThermalStatus();
    }

    public int keyboardHeight() {
        View root = getWindow().getDecorView();
        WindowInsets w = root.getRootWindowInsets();
        if (w == null) return 0;
        if (Build.VERSION.SDK_INT >= 30) return w.isVisible(WindowInsets.Type.ime()) ? w.getInsets(WindowInsets.Type.ime()).bottom : 0;
        Rect seen = new Rect();
        root.getWindowVisibleDisplayFrame(seen);
        int covered = root.getHeight() - seen.bottom;
        return covered > root.getHeight() / 8 ? covered : 0;
    }

    public int[] safeInsets() {
        WindowInsets w = getWindow().getDecorView().getRootWindowInsets();
        DisplayCutout c = w == null ? null : w.getDisplayCutout();
        int round = 0;
        if (w != null && Build.VERSION.SDK_INT >= 31)
            for (int at : new int[] {RoundedCorner.POSITION_TOP_LEFT, RoundedCorner.POSITION_TOP_RIGHT, RoundedCorner.POSITION_BOTTOM_RIGHT, RoundedCorner.POSITION_BOTTOM_LEFT}) {
                RoundedCorner corner = w.getRoundedCorner(at);
                if (corner != null) round = Math.max(round, corner.getRadius());
            }
        if (c == null) return new int[] {0, 0, 0, 0, round};
        return new int[] {c.getSafeInsetLeft(), c.getSafeInsetTop(), c.getSafeInsetRight(), c.getSafeInsetBottom(), round};
    }

    public int debuggable() {
        return (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0 ? 1 : 0;
    }

    public String launchArgs() {
        String a = getIntent().getStringExtra("omc_args");
        return a == null ? "" : a;
    }

    public String dataFolder() {
        DataFolder.Saved s = DataFolder.load(ImportActivity.savedFile(this));
        return s == null ? "" : s.root.getPath();
    }

    public void openImporter(final String reason) {
        final boolean choose = reason == null || reason.isEmpty();
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            setLoading(-1);
            Intent i = new Intent(this, ImportActivity.class).putExtra(ImportActivity.CHOOSE, choose);
            if (!choose) i.putExtra(ImportActivity.REASON, reason);
            startActivity(i);
        });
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
            if (isFinishing() || isDestroyed()) {
                dialogResult = 0;
                return;
            }
            AlertDialog.Builder b = new AlertDialog.Builder(this).setTitle(title).setMessage(message).setCancelable(false)
                    .setPositiveButton(yes, (d, w) -> dialogResult = 1);
            if (no != null) b.setNegativeButton(no, (d, w) -> dialogResult = 0);
            dialog = b.show();
        });
    }

    public int pollDialog() {
        return dialogResult;
    }
}
