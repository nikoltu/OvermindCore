package org.overmindcore.client;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.graphics.drawable.Icon;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;

public class CopyService extends Service {
    static final String STOP = "org.overmindcore.client.STOP_COPY";
    private static final String CHANNEL = "copy";
    private static final int PROGRESS = 1;
    private static final int RESULT = 2;
    private static final int STEP_MS = 1000;
    static boolean visible;

    private final Handler clock = new Handler(Looper.getMainLooper());
    private final Runnable step = this::step;
    private CopyJob job;
    private int last;

    @Override
    public IBinder onBind(Intent i) { return null; }

    @Override
    public int onStartCommand(Intent i, int flags, int id) {
        last = id;
        if (i != null && STOP.equals(i.getAction())) {
            if (CopyJob.current() != null) CopyJob.current().stop();
        } else {
            job = CopyJob.current();
            channel(this);
            try {
                if (Build.VERSION.SDK_INT >= 29) startForeground(PROGRESS, progress(), ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
                else startForeground(PROGRESS, progress());
            } catch (IllegalStateException | SecurityException e) {
                android.util.Log.w("overmindcore", "copying without a notification: " + e);
                stopSelf();
                return START_NOT_STICKY;
            }
        }
        clock.removeCallbacks(step);
        step();
        return START_NOT_STICKY;
    }

    public void onTimeout(int id, int type) {
        if (job != null) job.stop();
        step();
    }

    private void step() {
        clock.removeCallbacks(step);
        if (job != null && job.state() == CopyJob.State.COPYING) {
            getSystemService(NotificationManager.class).notify(PROGRESS, progress());
            clock.postDelayed(step, STEP_MS);
            return;
        }
        stopForeground(STOP_FOREGROUND_REMOVE);
        if (job != null && !visible) getSystemService(NotificationManager.class).notify(RESULT, result(job.state()));
        job = null;
        stopSelfResult(last);
    }

    @Override
    public void onDestroy() {
        clock.removeCallbacks(step);
        super.onDestroy();
    }

    static void seen(Context c) { c.getSystemService(NotificationManager.class).cancel(RESULT); }

    private static void channel(Context c) {
        NotificationChannel n = new NotificationChannel(CHANNEL, c.getString(R.string.copy_channel), NotificationManager.IMPORTANCE_LOW);
        n.setShowBadge(false);
        c.getSystemService(NotificationManager.class).createNotificationChannel(n);
    }

    private Notification.Builder base(int title) {
        Intent open = new Intent(this, ImportActivity.class).setAction(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        return new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.ic_copy).setColor(Panel.BLUE).setContentTitle(getString(title))
                .setContentIntent(PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT));
    }

    private Notification progress() {
        Notification.Builder b = base(R.string.copy_title).setOngoing(true).setOnlyAlertOnce(true).setCategory(Notification.CATEGORY_PROGRESS);
        if (job != null) {
            b.setProgress(1000, Math.round(job.part() * 1000), false).setContentText(CopyText.line(this, job));
            Intent stop = new Intent(this, CopyService.class).setAction(STOP);
            PendingIntent tap = PendingIntent.getService(this, 1, stop, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
            b.addAction(new Notification.Action.Builder(Icon.createWithResource(this, R.drawable.ic_copy), getString(R.string.stop_button), tap).build());
        }
        if (Build.VERSION.SDK_INT >= 31) b.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
        return b.build();
    }

    private Notification result(CopyJob.State s) {
        boolean done = s == CopyJob.State.DONE;
        return base(done ? R.string.copied_title : R.string.stopped_title).setAutoCancel(true)
                .setContentText(getString(done ? R.string.copied_text : R.string.stopped_tap)).build();
    }
}
