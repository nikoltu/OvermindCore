package org.overmindcore.client;

import android.Manifest;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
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
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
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
import java.util.concurrent.Future;

public class ImportActivity extends Activity {
    static final String CHOOSE = "choose";
    static final String REASON = "reason";
    static final String ARGS = "omc_args";

    private static final int PICK = 1;
    private static final int NOTIFY = 2;
    private static final int FOLLOW_MS = 250;
    private static final long READY_MS = 1200;
    private static final int MAX_GAPS = 5;

    private enum Screen { NONE, ACCESS, SEARCH, CHECK, PROBLEM, GUIDE, BROWSE, PLACE, COPY, STOPPED, READY }

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private Screen screen = Screen.NONE;
    private volatile int task;
    private Future<?> job;
    private boolean started;
    private boolean front;
    private Runnable waiting;
    private boolean choosing;
    private float scale = 1;
    private File folder;
    private String reason;
    private LinearLayout content;
    private Panel.Flow actions;
    private final TextView[] steps = new TextView[5];

    static File savedFile(Context c) { return new File(c.getFilesDir(), "data_folder.txt"); }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        choosing = getIntent().getBooleanExtra(CHOOSE, false);
        reason = getIntent().getStringExtra(REASON);
        scale = Math.max(1, Math.min(1.5f, getResources().getConfiguration().screenHeightDp / 480f));
        build();
        CopyJob before = CopyJob.current();
        if (before != null && before.state() != CopyJob.State.COPYING && (choosing || reason != null)) {
            CopyJob.forget(before);
            before = null;
        }
        if (before != null) {
            follow(before);
            return;
        }
        DataFolder.Saved saved = DataFolder.load(savedFile(this));
        if (choosing || reason != null || saved == null) {
            begin();
            return;
        }
        show(Screen.CHECK);
        title(R.string.check_title);
        busy(R.string.check_busy);
        final int id = ++task;
        job = worker.submit(() -> {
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
        drop();
        worker.shutdownNow();
        super.onDestroy();
    }

    @Override
    protected void onResume() {
        super.onResume();
        front = CopyService.visible = true;
        CopyService.seen(this);
        Runnable next = waiting;
        waiting = null;
        if (next != null) next.run();
        if (screen == Screen.ACCESS && allowed()) search();
        else if (screen == Screen.SEARCH && !allowed()) begin();
    }

    @Override
    protected void onPause() {
        front = CopyService.visible = false;
        super.onPause();
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] names, int[] results) {
        if (screen == Screen.ACCESS && allowed()) search();
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        if (screen == Screen.BROWSE && folder != null) browse(DataFolder.above(folder, volumes()));
        else if (screen == Screen.COPY) stop();
        else if (screen == Screen.GUIDE || screen == Screen.PROBLEM || screen == Screen.BROWSE || screen == Screen.PLACE || screen == Screen.STOPPED) begin();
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
        if (reason != null) note(reason, Panel.WARN);
        note(getString(R.string.access_text), Panel.TEXT);
        note(getString(R.string.access_why), Panel.DIM);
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
        job = worker.submit(() -> {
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
        if (reason != null) note(reason, Panel.WARN);
        note(getString(found.isEmpty() ? R.string.none_text : R.string.found_text), Panel.TEXT);
        for (final DataFolder.Result r : found) row(r);
        button(R.string.other_button, found.isEmpty(), v -> pick());
        button(R.string.again_button, false, v -> search());
        button(R.string.guide_button, false, v -> showGuide());
        button(choosing ? R.string.back : R.string.exit, false, v -> finish());
    }

    private void showGuide() {
        show(Screen.GUIDE);
        title(R.string.guide_title);
        note(getString(R.string.guide_1), Panel.TEXT);
        note(getString(R.string.guide_2), Panel.TEXT);
        note(getString(R.string.guide_3), Panel.TEXT);
        note(getString(R.string.guide_4), Panel.TEXT);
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
        note(dir == null ? getString(R.string.browse_text) : dir.getPath(), Panel.DIM);
        final int id = ++task;
        job = worker.submit(() -> {
            final List<File> inside = dir == null ? roots : DataFolder.folders(dir);
            final List<DataFolder.State> game = new ArrayList<>();
            for (File f : inside) game.add(new File(f, DataFolder.DATA).isDirectory() ? DataFolder.check(f, false).state : null);
            final DataFolder.State here = dir != null && new File(dir, DataFolder.DATA).isDirectory() ? DataFolder.check(dir, false).state : null;
            final List<File> files = dir == null ? new ArrayList<>() : DataFolder.files(dir);
            runOnUiThread(() -> {
                if (id != task || isFinishing()) return;
                for (int i = 0; i < inside.size(); ++i) {
                    final File f = inside.get(i);
                    line(roots.contains(f) ? volumeName(f) : f.getName(), game.get(i), v -> browse(f));
                }
                for (final File f : files) file(f, dir, here);
                if (inside.isEmpty() && files.isEmpty()) note(getString(R.string.browse_empty), Panel.DIM);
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

    private void line(String name, DataFolder.State state, View.OnClickListener click) {
        LinearLayout l = new LinearLayout(this);
        l.setGravity(Gravity.CENTER_VERTICAL);
        l.setMinimumHeight(dp(48));
        l.setPadding(dp(16), dp(6), dp(16), dp(6));
        final boolean game = state != null, whole = state == DataFolder.State.COMPLETE;
        l.addView(text(name, 16, game ? Panel.ICE : Panel.TEXT), new LinearLayout.LayoutParams(0, -2, 1));
        l.addView(text(!game ? "\u203a" : getString(whole ? R.string.browse_game : R.string.browse_part), game ? 13 : 20, !game ? Panel.DIM : whole ? Panel.CYAN : Panel.WARN));
        l.setBackground(Panel.press(this, whole ? Panel.Look.CARD_HOT : Panel.Look.CARD));
        l.setFocusable(true);
        l.setOnClickListener(click);
        content.addView(l, below(6));
    }

    private void file(File f, File dir, DataFolder.State here) {
        boolean mark = DataFolder.marks(f);
        if (mark) {
            line(f.getName(), here, v -> use(dir));
            return;
        }
        LinearLayout l = new LinearLayout(this);
        l.setPadding(dp(16), dp(4), dp(16), dp(4));
        l.addView(text(f.getName(), 14, Panel.DIM), new LinearLayout.LayoutParams(0, -2, 1));
        l.addView(text(getString(R.string.file_info, String.format(Locale.getDefault(), "%.1f", f.length() / 1e6)), 13, Panel.DIM));
        content.addView(l, below(2));
    }

    private LinearLayout.LayoutParams below(float gap) {
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(-1, -2);
        at.bottomMargin = dp(gap);
        return at;
    }

    private void use(File chosen) {
        drop();
        show(Screen.CHECK);
        title(R.string.check_title);
        note(chosen.getPath(), Panel.DIM);
        final Panel.Bar bar = bar();
        final TextView info = note(getString(R.string.check_busy), Panel.TEXT);
        button(R.string.cancel, false, v -> {
            drop();
            begin();
        });
        final File own = getExternalFilesDir(null);
        final int id = ++task;
        job = worker.submit(() -> {
            final DataFolder.Result checked = DataFolder.check(DataFolder.normalize(chosen), true, (done, all) -> runOnUiThread(() -> {
                if (id != task) return;
                bar.set(done / (float) all);
                info.setText(getString(R.string.check_step, done, all));
            }));
            final List<String> gaps = checked.complete() || checked.state == DataFolder.State.UNREADABLE ? new ArrayList<>() : DataFolder.gaps(checked.root);
            final DataCopy.Plan plan = checked.complete() && !linkOnly() && DataCopy.possible(checked.root, own) ? DataCopy.plan(checked.root, own) : null;
            runOnUiThread(() -> {
                if (id != task || isFinishing()) return;
                if (!checked.complete()) problem(explain(checked), gaps);
                else if (plan != null) place(checked, plan);
                else link(checked);
            });
        });
    }

    private static boolean linkOnly() { return System.getenv("OMC_IMPORT_LINK_OLD") != null; }

    private static String gb(long bytes) { return CopyText.gb(bytes); }

    private void place(final DataFolder.Result r, final DataCopy.Plan plan) {
        show(Screen.PLACE);
        title(R.string.place_title);
        note(getString(R.string.place_text, r.version, gb(r.bytes)), Panel.TEXT);
        card(getString(R.string.link_name), r.root.getPath(), getString(R.string.link_text), Panel.TEXT, true, v -> link(r));
        final boolean fits = plan.fits();
        card(getString(plan.done > 0 ? R.string.copy_resume : R.string.copy_name), null,
                getString(fits ? R.string.copy_text : R.string.copy_space, gb(fits ? plan.left() : plan.needed()), gb(plan.free)),
                fits ? Panel.TEXT : Panel.WARN, false, fits ? v -> copy(r) : null);
        button(R.string.other_button, false, v -> pick());
        button(R.string.back, false, v -> begin());
    }

    private void link(final DataFolder.Result r) {
        final File own = getExternalFilesDir(null);
        save(r, () -> {
            CopyJob.waitUntilIdle();
            DataCopy.discard(own);
        });
    }

    private void save(final DataFolder.Result r, final Runnable after) {
        final int id = ++task;
        job = worker.submit(() -> {
            String failed = null;
            try {
                DataFolder.save(savedFile(this), r);
                after.run();
            } catch (IOException e) {
                failed = getString(R.string.not_saved);
            }
            final String error = failed;
            runOnUiThread(() -> {
                if (id != task || isFinishing()) return;
                if (error != null) problem(error);
                else done(r);
            });
        });
    }

    private void copy(final DataFolder.Result r) {
        drop();
        if (CopyJob.service() && Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, NOTIFY);
        }
        follow(CopyJob.start(this, r));
    }

    private void follow(final CopyJob j) {
        show(Screen.COPY);
        if (!CopyJob.service()) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        title(R.string.copy_title);
        note(j.source.root.getPath(), Panel.DIM);
        final Panel.Bar bar = bar();
        LinearLayout line = new LinearLayout(this);
        final TextView size = text(CopyText.size(this, j), 18, Panel.ICE);
        final TextView speed = text("", 18, Panel.CYAN);
        final TextView left = text(getString(R.string.copy_wait), 16, Panel.TEXT);
        line.addView(size, new LinearLayout.LayoutParams(0, -2, 1));
        line.addView(speed, new LinearLayout.LayoutParams(0, -2, 1));
        line.addView(left, new LinearLayout.LayoutParams(0, -2, 1));
        content.addView(line, below(12));
        note(getString(CopyJob.service() ? R.string.copy_leave : R.string.copy_stay), Panel.DIM);
        button(R.string.stop_button, false, v -> stop());
        final int id = ++task;
        new Runnable() {
            @Override
            public void run() {
                if (id != task || isFinishing() || isDestroyed()) return;
                if (j.state() != CopyJob.State.COPYING) {
                    ended(j);
                    return;
                }
                bar.set(j.part());
                size.setText(CopyText.size(ImportActivity.this, j));
                speed.setText(CopyText.speed(ImportActivity.this, j));
                left.setText(CopyText.left(ImportActivity.this, j.secondsLeft()));
                content.postDelayed(this, FOLLOW_MS);
            }
        }.run();
    }

    private void ended(CopyJob j) {
        CopyJob.forget(j);
        DataFolder.Result copied = j.copied();
        if (j.state() == CopyJob.State.DONE) done(copied);
        else if (j.unsaved()) problem(getString(R.string.not_saved));
        else if (copied != null) problem(explain(copied));
        else stopped(j.source, j.failure());
    }

    private void stopped(final DataFolder.Result r, DataCopy.Failure why) {
        show(Screen.STOPPED);
        title(R.string.stopped_title);
        if (why != null && why.kind == DataCopy.Kind.READ) note(getString(R.string.stopped_read, why.part), Panel.WARN);
        if (why != null && why.kind == DataCopy.Kind.WRITE) note(getString(R.string.stopped_write, why.part), Panel.WARN);
        if (why != null && why.kind == DataCopy.Kind.SPACE) {
            DataCopy.Plan p = DataCopy.plan(r.root, getExternalFilesDir(null));
            note(getString(R.string.copy_space, gb(p.needed()), gb(p.free)), Panel.WARN);
        }
        note(getString(R.string.stopped_text), Panel.TEXT);
        button(R.string.resume_button, true, v -> copy(r));
        button(R.string.link_button, false, v -> link(r));
        button(R.string.other_button, false, v -> pick());
    }

    private void stop() {
        CopyJob j = CopyJob.current();
        if (j == null) return;
        j.stop();
        ++task;
        ended(j);
    }

    private void drop() {
        Future<?> running = job;
        job = null;
        ++task;
        if (running != null) running.cancel(true);
    }

    private String explain(DataFolder.Result r) {
        switch (r.state) {
            case UNREADABLE: return getString(R.string.unreadable, r.part);
            case DAMAGED: return getString(R.string.damaged, r.part);
            default: return getString(r.part.equals(DataFolder.DATA) ? R.string.not_game : R.string.missing, r.part);
        }
    }

    private void problem(String text) { problem(text, new ArrayList<>()); }

    private void problem(String text, List<String> gaps) {
        ++task;
        show(Screen.PROBLEM);
        title(R.string.problem_title);
        if (gaps.size() > 1) {
            StringBuilder names = new StringBuilder();
            for (int i = 0; i < Math.min(gaps.size(), MAX_GAPS); ++i) names.append(i > 0 ? "\n" : "").append(gaps.get(i));
            note(getString(R.string.gaps_title), Panel.WARN);
            note(names, Panel.TEXT);
            if (gaps.size() > MAX_GAPS) note(getString(R.string.gaps_more, gaps.size() - MAX_GAPS), Panel.DIM);
        } else {
            note(text, Panel.WARN);
        }
        note(getString(R.string.problem_text), Panel.TEXT);
        button(R.string.other_button, true, v -> pick());
        button(R.string.again_button, false, v -> begin());
        button(R.string.guide_button, false, v -> showGuide());
    }

    private void done(DataFolder.Result r) {
        if (choosing) {
            Toast.makeText(this, R.string.next_start, Toast.LENGTH_LONG).show();
            finish();
        } else if (linkOnly()) {
            launch();
        } else {
            show(Screen.READY);
            title(R.string.ready_title);
            note(getString(R.string.ready_text), Panel.TEXT);
            note(r.root.getPath(), Panel.DIM);
            bar().set(1);
            button(R.string.start_button, true, v -> launch());
            content.postDelayed(() -> {
                if (front) launch();
                else waiting = this::launch;
            }, READY_MS);
        }
    }

    private void launch() {
        if (started || isFinishing()) return;
        started = true;
        Intent i = new Intent(this, OmcActivity.class);
        String args = getIntent().getStringExtra(ARGS);
        if (args != null) i.putExtra(ARGS, args);
        startActivity(i);
        finish();
        overridePendingTransition(0, 0);
    }

    private int dp(float v) { return Math.round(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, v * scale, getResources().getDisplayMetrics())); }

    private TextView text(CharSequence s, float sp, int color) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(sp * scale);
        t.setTextColor(color);
        t.setLineSpacing(0, 1.15f);
        return t;
    }

    private void build() {
        getWindow().setStatusBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarColor(Color.TRANSPARENT);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        FrameLayout whole = new FrameLayout(this);
        whole.addView(new Panel.Backdrop(this), new FrameLayout.LayoutParams(-1, -1));
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.HORIZONTAL);
        whole.addView(page, new FrameLayout.LayoutParams(-1, -1));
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
        mark.setImageResource(R.drawable.ic_launcher_fg);
        mark.setScaleX(1.5f);
        mark.setScaleY(1.5f);
        mark.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        rail.addView(mark, new LinearLayout.LayoutParams(dp(72), dp(72)));
        LinearLayout.LayoutParams word = new LinearLayout.LayoutParams(-1, dp(26));
        word.topMargin = dp(2);
        word.bottomMargin = dp(14);
        rail.addView(new Panel.Wordmark(this), word);
        int[] labels = {R.string.step_access, R.string.step_folder, R.string.step_check, R.string.step_place, R.string.step_ready};
        for (int i = 0; i < labels.length; ++i) {
            steps[i] = text((i + 1) + "   " + getString(labels[i]), 14, Panel.DIM);
            steps[i].setPadding(dp(12), dp(7), dp(10), dp(7));
            LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(-1, -2);
            at.bottomMargin = dp(3);
            rail.addView(steps[i], at);
        }
        ScrollView side = new ScrollView(this);
        side.setVerticalScrollBarEnabled(false);
        side.addView(rail);
        page.addView(side, new LinearLayout.LayoutParams(dp(168), -1));

        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(Panel.frame(this, Panel.Look.CONSOLE));
        panel.setPadding(dp(26), dp(18), dp(26), dp(18));
        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(0, 0, dp(8), 0);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(content);
        panel.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
        actions = new Panel.Flow(this, dp(10));
        LinearLayout.LayoutParams foot = new LinearLayout.LayoutParams(-1, -2);
        foot.topMargin = dp(10);
        panel.addView(actions, foot);
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(0, -1, 1);
        at.leftMargin = dp(20);
        page.addView(panel, at);
        setContentView(whole);
    }

    private void show(Screen s) {
        screen = s;
        content.removeAllViews();
        actions.removeAllViews();
        if (s != Screen.COPY) getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        int step = 1;
        if (s == Screen.ACCESS) step = 0;
        else if (s == Screen.CHECK || s == Screen.PROBLEM) step = 2;
        else if (s == Screen.PLACE || s == Screen.COPY || s == Screen.STOPPED) step = 3;
        else if (s == Screen.READY) step = 4;
        for (int i = 0; i < steps.length; ++i) {
            steps[i].setTextColor(i == step ? Panel.ICE : i < step ? Panel.CYAN : Panel.DIM);
            steps[i].setBackground(i == step ? Panel.frame(this, Panel.Look.STEP) : null);
        }
    }

    private void title(int id) {
        TextView t = text(getString(id), 21, Panel.ICE);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        if (Build.VERSION.SDK_INT >= 28) t.setAccessibilityHeading(true);
        t.setPadding(0, 0, 0, dp(8));
        content.addView(t);
    }

    private TextView note(CharSequence s, int color) {
        TextView t = text(s, 15, color);
        t.setPadding(0, 0, 0, dp(8));
        content.addView(t);
        return t;
    }

    private Panel.Bar bar() {
        Panel.Bar b = new Panel.Bar(this);
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(-1, dp(18));
        at.topMargin = dp(8);
        at.bottomMargin = dp(12);
        content.addView(b, at);
        return b;
    }

    private void busy(int id) {
        bar();
        note(getString(id), Panel.TEXT);
    }

    private void card(String name, String path, String info, int color, boolean main, View.OnClickListener click) {
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setPadding(dp(16), dp(10), dp(16), dp(10));
        l.setMinimumHeight(dp(56));
        l.setBackground(click == null ? Panel.frame(this, Panel.Look.CARD) : Panel.press(this, main ? Panel.Look.CARD_HOT : Panel.Look.CARD));
        TextView head = text(name, 16, click == null ? Panel.DIM : Panel.ICE);
        head.setTypeface(Typeface.DEFAULT_BOLD);
        l.addView(head);
        if (path != null) l.addView(text(path, 13, Panel.DIM));
        l.addView(text(info, 13, color));
        if (click != null) {
            l.setFocusable(true);
            l.setOnClickListener(click);
        }
        content.addView(l, below(8));
    }

    private void row(final DataFolder.Result r) {
        card(r.root.getName().equals("files") ? getString(R.string.own_folder) : r.root.getName(), r.root.getPath(),
                r.complete() ? getString(R.string.row_info, r.version, gb(r.bytes)) : explain(r), r.complete() ? Panel.TEXT : Panel.WARN, r.complete(),
                v -> use(r.root));
    }

    private void button(int id, boolean main, View.OnClickListener click) {
        TextView t = text(getString(id), 15, main ? Color.WHITE : Panel.TEXT);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setGravity(Gravity.CENTER);
        t.setMinHeight(dp(48));
        t.setPadding(dp(16), dp(4), dp(16), dp(4));
        t.setBackground(Panel.press(this, main ? Panel.Look.BUTTON_MAIN : Panel.Look.BUTTON));
        t.setFocusable(true);
        t.setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override
            public void onInitializeAccessibilityNodeInfo(View host, android.view.accessibility.AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info);
                info.setClassName("android.widget.Button");
            }
        });
        t.setOnClickListener(click);
        actions.addView(t);
    }
}
