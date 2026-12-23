package org.overmindcore.client;

import android.Manifest;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.content.res.ColorStateList;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.Settings;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class ImportActivity extends Activity {
    static final String CHOOSE = "choose";
    static final String REASON = "reason";
    static final String ARGS = "omc_args";

    private static final int PICK = 1;
    private static final int BACK = Color.rgb(0x0a, 0x0e, 0x16);
    private static final int PANEL = Color.rgb(0x0e, 0x1c, 0x34);
    private static final int BORDER = Color.rgb(0x28, 0x45, 0x6e);
    private static final int ACCENT = Color.rgb(0x2a, 0x8a, 0xff);
    private static final int TITLE = Color.rgb(0xe1, 0xf8, 0xff);
    private static final int TEXT = Color.rgb(0xd6, 0xe6, 0xf5);
    private static final int DIM = Color.rgb(0x8f, 0xab, 0xc6);
    private static final int WARN = Color.rgb(0xff, 0xc1, 0x6b);

    private enum Screen { NONE, ACCESS, SEARCH, CHECK, PROBLEM, GUIDE, BROWSE }

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private Screen screen = Screen.NONE;
    private int task;
    private boolean choosing;
    private File folder;
    private String reason;
    private LinearLayout content;
    private LinearLayout actions;
    private final TextView[] steps = new TextView[4];

    static File savedFile(Activity a) { return new File(a.getFilesDir(), "data_folder.txt"); }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        choosing = getIntent().getBooleanExtra(CHOOSE, false);
        reason = getIntent().getStringExtra(REASON);
        build();
        DataFolder.Saved saved = DataFolder.load(savedFile(this));
        if (choosing || reason != null || saved == null) {
            begin();
            return;
        }
        show(Screen.CHECK);
        final int id = ++task;
        worker.execute(() -> {
            DataFolder.Result quick = DataFolder.check(saved.root, false);
            final DataFolder.Result r = quick.complete() && quick.bytes != saved.bytes ? DataFolder.check(saved.root, true) : quick;
            runOnUiThread(() -> {
                if (id != task || isFinishing()) return;
                if (r.complete()) {
                    launch();
                    return;
                }
                reason = getString(allowed() ? R.string.gone_folder : R.string.gone_access, saved.root.getPath());
                begin();
            });
        });
    }

    @Override
    protected void onDestroy() {
        ++task;
        worker.shutdownNow();
        super.onDestroy();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (screen == Screen.ACCESS && allowed()) search();
        else if (screen == Screen.SEARCH && !allowed()) begin();
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] names, int[] results) {
        if (screen == Screen.ACCESS && allowed()) search();
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        if (screen == Screen.BROWSE && folder != null) browse(DataFolder.above(folder, volumes()));
        else if (screen == Screen.GUIDE || screen == Screen.PROBLEM || screen == Screen.BROWSE) begin();
        else super.onBackPressed();
    }

    private boolean allowed() {
        if (Build.VERSION.SDK_INT >= 30) return Environment.isExternalStorageManager();
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private void askAccess() {
        if (Build.VERSION.SDK_INT < 30) {
            requestPermissions(new String[] {Manifest.permission.READ_EXTERNAL_STORAGE}, PICK);
            return;
        }
        try {
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName())));
        } catch (ActivityNotFoundException e) {
            startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
        }
    }

    private void begin() {
        final File own = getExternalFilesDir(null);
        if (allowed()) {
            search();
            return;
        }
        if (own == null || choosing || reason != null || !new File(own, DataFolder.DATA).isDirectory()) {
            showAccess();
            return;
        }
        use(own);
    }

    private void showAccess() {
        show(Screen.ACCESS);
        title(R.string.access_title);
        if (reason != null) note(reason, WARN);
        note(getString(R.string.access_text), TEXT);
        note(getString(R.string.access_why), DIM);
        button(R.string.access_button, true, v -> askAccess());
        button(R.string.guide_button, false, v -> showGuide());
        button(choosing ? R.string.back : R.string.exit, false, v -> finish());
    }

    private List<File> volumes() {
        List<File> out = new ArrayList<>();
        out.add(Environment.getExternalStorageDirectory());
        if (Build.VERSION.SDK_INT >= 30) {
            for (StorageVolume v : getSystemService(StorageManager.class).getStorageVolumes()) {
                File d = v.getDirectory();
                if (d != null && !out.contains(d)) out.add(d);
            }
        }
        return out;
    }

    private void search() {
        show(Screen.SEARCH);
        title(R.string.search_title);
        busy(R.string.search_busy);
        final int id = ++task;
        final File own = getExternalFilesDir(null);
        final List<File> volumes = volumes();
        worker.execute(() -> {
            final List<DataFolder.Result> found = new ArrayList<>();
            for (File f : DataFolder.search(own, volumes)) found.add(DataFolder.check(f, false));
            runOnUiThread(() -> {
                if (id == task && !isFinishing()) showFound(found);
            });
        });
    }

    private void showFound(List<DataFolder.Result> found) {
        show(Screen.SEARCH);
        title(found.isEmpty() ? R.string.none_title : R.string.found_title);
        if (reason != null) note(reason, WARN);
        note(getString(found.isEmpty() ? R.string.none_text : R.string.found_text), TEXT);
        for (final DataFolder.Result r : found) row(r);
        button(R.string.other_button, found.isEmpty(), v -> pick());
        button(R.string.again_button, false, v -> search());
        button(R.string.guide_button, false, v -> showGuide());
        button(choosing ? R.string.back : R.string.exit, false, v -> finish());
    }

    private void showGuide() {
        show(Screen.GUIDE);
        title(R.string.guide_title);
        note(getString(R.string.guide_1), TEXT);
        note(getString(R.string.guide_2), TEXT);
        note(getString(R.string.guide_3), TEXT);
        note(getString(R.string.guide_4), TEXT);
        button(R.string.back, true, v -> begin());
    }

    private void pick() {
        List<File> v = volumes();
        browse(v.size() == 1 ? v.get(0) : null);
    }

    private void browse(final File dir) {
        final List<File> roots = volumes();
        folder = dir;
        show(Screen.BROWSE);
        title(R.string.browse_title);
        note(dir == null ? getString(R.string.browse_text) : dir.getPath(), DIM);
        final int id = ++task;
        worker.execute(() -> {
            final List<File> inside = dir == null ? roots : DataFolder.folders(dir);
            final List<Boolean> game = new ArrayList<>();
            for (File f : inside) game.add(new File(f, DataFolder.DATA).isDirectory());
            runOnUiThread(() -> {
                if (id != task || isFinishing()) return;
                for (int i = 0; i < inside.size(); ++i) {
                    final File f = inside.get(i);
                    line(roots.contains(f) ? volumeName(f) : f.getName(), game.get(i), v -> browse(f));
                }
                if (inside.isEmpty()) note(getString(R.string.browse_empty), DIM);
            });
        });
        if (dir != null) button(R.string.use_button, true, v -> use(dir));
        if (dir != null && (roots.size() > 1 || !roots.contains(dir))) {
            button(R.string.browse_up, false, v -> browse(DataFolder.above(dir, roots)));
        }
        button(R.string.back, false, v -> begin());
    }

    private String volumeName(File f) {
        return f.equals(Environment.getExternalStorageDirectory()) ? getString(R.string.browse_storage) : getString(R.string.browse_card, f.getName());
    }

    private void line(String name, boolean game, View.OnClickListener click) {
        LinearLayout l = new LinearLayout(this);
        l.setGravity(Gravity.CENTER_VERTICAL);
        l.setMinimumHeight(dp(48));
        l.setPadding(dp(14), dp(6), dp(14), dp(6));
        l.setBackground(new RippleDrawable(ColorStateList.valueOf(BORDER), box(BACK, game ? ACCENT : BORDER, 6), null));
        l.addView(text(name, 16, game ? TITLE : TEXT), new LinearLayout.LayoutParams(0, -2, 1));
        l.addView(text(game ? getString(R.string.browse_game) : "\u203a", game ? 13 : 20, game ? ACCENT : DIM));
        l.setFocusable(true);
        l.setOnClickListener(click);
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(-1, -2);
        at.bottomMargin = dp(6);
        content.addView(l, at);
    }

    private void use(File chosen) {
        show(Screen.CHECK);
        title(R.string.check_title);
        note(chosen.getPath(), DIM);
        busy(R.string.check_busy);
        final int id = ++task;
        worker.execute(() -> {
            DataFolder.Result checked = DataFolder.check(DataFolder.normalize(chosen), true);
            String failed = null;
            if (checked.complete()) {
                try {
                    DataFolder.save(savedFile(this), checked);
                } catch (IOException e) {
                    failed = getString(R.string.not_saved);
                }
            }
            final String error = failed;
            runOnUiThread(() -> {
                if (id != task || isFinishing()) return;
                if (error != null) problem(error);
                else if (checked.complete()) done();
                else problem(explain(checked));
            });
        });
    }

    private String explain(DataFolder.Result r) {
        switch (r.state) {
            case UNREADABLE: return getString(R.string.unreadable, r.part);
            case DAMAGED: return getString(R.string.damaged, r.part);
            default: return getString(r.part.equals(DataFolder.DATA) ? R.string.not_game : R.string.missing, r.part);
        }
    }

    private void problem(String text) {
        ++task;
        show(Screen.PROBLEM);
        title(R.string.problem_title);
        note(text, WARN);
        note(getString(R.string.problem_text), TEXT);
        button(R.string.other_button, true, v -> pick());
        button(R.string.again_button, false, v -> begin());
        button(R.string.guide_button, false, v -> showGuide());
    }

    private void done() {
        if (choosing) {
            Toast.makeText(this, R.string.next_start, Toast.LENGTH_LONG).show();
            finish();
        } else {
            launch();
        }
    }

    private void launch() {
        Intent i = new Intent(this, OmcActivity.class);
        String args = getIntent().getStringExtra(ARGS);
        if (args != null) i.putExtra(ARGS, args);
        startActivity(i);
        finish();
        overridePendingTransition(0, 0);
    }

    private int dp(float v) { return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v, getResources().getDisplayMetrics())); }

    private GradientDrawable box(int fill, int stroke, float radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setStroke(dp(1), stroke);
        d.setCornerRadius(dp(radius));
        return d;
    }

    private TextView text(CharSequence s, float sp, int color) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(sp);
        t.setTextColor(color);
        t.setLineSpacing(0, 1.15f);
        return t;
    }

    private void build() {
        getWindow().setStatusBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarColor(Color.TRANSPARENT);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.HORIZONTAL);
        page.setBackgroundColor(BACK);
        page.setOnApplyWindowInsetsListener((v, in) -> {
            int l = in.getSystemWindowInsetLeft(), t = in.getSystemWindowInsetTop(), r = in.getSystemWindowInsetRight(), b = in.getSystemWindowInsetBottom();
            if (in.getDisplayCutout() != null) {
                l = Math.max(l, in.getDisplayCutout().getSafeInsetLeft());
                r = Math.max(r, in.getDisplayCutout().getSafeInsetRight());
            }
            v.setPadding(l + dp(20), t + dp(16), r + dp(20), b + dp(16));
            return in.consumeSystemWindowInsets();
        });

        LinearLayout rail = new LinearLayout(this);
        rail.setOrientation(LinearLayout.VERTICAL);
        ImageView mark = new ImageView(this);
        mark.setImageResource(R.mipmap.ic_launcher);
        mark.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        rail.addView(mark, new LinearLayout.LayoutParams(dp(56), dp(56)));
        TextView name = text(getString(R.string.app_name), 17, TITLE);
        name.setTypeface(Typeface.DEFAULT_BOLD);
        name.setPadding(0, dp(8), 0, dp(14));
        rail.addView(name);
        int[] labels = {R.string.step_access, R.string.step_folder, R.string.step_check, R.string.step_ready};
        for (int i = 0; i < labels.length; ++i) {
            steps[i] = text((i + 1) + "   " + getString(labels[i]), 14, DIM);
            steps[i].setPadding(dp(10), dp(7), dp(10), dp(7));
            rail.addView(steps[i], new LinearLayout.LayoutParams(-1, -2));
        }
        page.addView(rail, new LinearLayout.LayoutParams(dp(150), -1));

        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(box(PANEL, BORDER, 10));
        panel.setPadding(dp(22), dp(16), dp(22), dp(14));
        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(content);
        panel.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
        actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        panel.addView(actions, new LinearLayout.LayoutParams(-1, -2));
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(0, -1, 1);
        at.leftMargin = dp(18);
        page.addView(panel, at);
        setContentView(page);
    }

    private void show(Screen s) {
        screen = s;
        content.removeAllViews();
        actions.removeAllViews();
        int step = s == Screen.ACCESS ? 0 : s == Screen.CHECK ? 2 : 1;
        for (int i = 0; i < steps.length; ++i) {
            steps[i].setTextColor(i == step ? TITLE : i < step ? ACCENT : DIM);
            steps[i].setBackground(i == step ? box(PANEL, ACCENT, 6) : null);
        }
    }

    private void title(int id) {
        TextView t = text(getString(id), 21, TITLE);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        if (Build.VERSION.SDK_INT >= 28) t.setAccessibilityHeading(true);
        t.setPadding(0, 0, 0, dp(8));
        content.addView(t);
    }

    private void note(CharSequence s, int color) {
        TextView t = text(s, 15, color);
        t.setPadding(0, 0, 0, dp(8));
        content.addView(t);
    }

    private void busy(int id) {
        LinearLayout l = new LinearLayout(this);
        l.setGravity(Gravity.CENTER_VERTICAL);
        ProgressBar p = new ProgressBar(this);
        p.setIndeterminateTintList(ColorStateList.valueOf(ACCENT));
        l.addView(p, new LinearLayout.LayoutParams(dp(32), dp(32)));
        TextView t = text(getString(id), 15, TEXT);
        t.setPadding(dp(12), 0, 0, 0);
        l.addView(t);
        l.setPadding(0, dp(8), 0, dp(8));
        content.addView(l);
    }

    private void row(final DataFolder.Result r) {
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setPadding(dp(14), dp(10), dp(14), dp(10));
        l.setMinimumHeight(dp(56));
        l.setBackground(new RippleDrawable(ColorStateList.valueOf(BORDER), box(BACK, r.complete() ? ACCENT : BORDER, 8), null));
        TextView name = text(r.root.getName().equals("files") ? getString(R.string.own_folder) : r.root.getName(), 16, TITLE);
        name.setTypeface(Typeface.DEFAULT_BOLD);
        l.addView(name);
        l.addView(text(r.root.getPath(), 13, DIM));
        l.addView(text(r.complete() ? getString(R.string.row_info, r.version, String.format(Locale.getDefault(), "%.1f", r.bytes / 1e9)) : explain(r),
                13, r.complete() ? TEXT : WARN));
        l.setFocusable(true);
        l.setOnClickListener(v -> use(r.root));
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(-1, -2);
        at.bottomMargin = dp(8);
        content.addView(l, at);
    }

    private void button(int id, boolean main, View.OnClickListener click) {
        TextView t = text(getString(id), 15, main ? Color.WHITE : TEXT);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setGravity(Gravity.CENTER);
        t.setMinHeight(dp(48));
        t.setPadding(dp(16), dp(4), dp(16), dp(4));
        t.setBackground(new RippleDrawable(ColorStateList.valueOf(BORDER), box(main ? Color.rgb(0x1c, 0x5f, 0xb4) : BACK, main ? ACCENT : BORDER, 8), null));
        t.setFocusable(true);
        t.setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override
            public void onInitializeAccessibilityNodeInfo(View host, android.view.accessibility.AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info);
                info.setClassName("android.widget.Button");
            }
        });
        t.setOnClickListener(click);
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(-2, -2);
        at.topMargin = dp(10);
        at.rightMargin = dp(10);
        actions.addView(t, at);
    }
}
