package org.overmindcore.client;

import android.content.Context;
import android.content.Intent;
import android.os.PowerManager;

import java.io.File;
import java.io.IOException;
import java.util.concurrent.CancellationException;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;

final class CopyJob {
    enum State { COPYING, STOPPED, FAILED, DONE }

    private static final ExecutorService WORKER = Executors.newSingleThreadExecutor();
    private static CopyJob current;

    final DataFolder.Result source;
    private final File own;
    private final File saved;
    private final DataCopy.Meter meter = new DataCopy.Meter();
    private Future<?> run;
    private State state = State.COPYING;
    private DataFolder.Result copied;
    private DataCopy.Failure failure;
    private boolean unsaved;
    private long done, all, last = -1000, left = -1;
    private double speed;

    private CopyJob(DataFolder.Result source, File own, File saved) {
        this.source = source;
        this.own = own;
        this.saved = saved;
        this.all = source.bytes;
    }

    static synchronized CopyJob current() { return current; }

    static synchronized void forget(CopyJob job) {
        if (current == job) current = null;
    }

    static CopyJob start(Context c, DataFolder.Result source) {
        final Context app = c.getApplicationContext();
        final CopyJob job = new CopyJob(source, app.getExternalFilesDir(null), ImportActivity.savedFile(app));
        final PowerManager.WakeLock awake = service() ? app.getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "overmindcore:copy") : null;
        synchronized (CopyJob.class) {
            if (current != null) current.stop();
            current = job;
        }
        job.run = WORKER.submit(() -> {
            if (awake != null) awake.acquire();
            try {
                job.work();
            } finally {
                if (awake != null) awake.release();
            }
        });
        if (service()) {
            try {
                app.startForegroundService(new Intent(app, CopyService.class));
            } catch (IllegalStateException | SecurityException e) {
                android.util.Log.w("overmindcore", "copying without a service: " + e);
            }
        }
        return job;
    }

    static boolean service() { return System.getenv("OMC_COPY_SERVICE_OLD") == null; }

    static void waitUntilIdle() {
        try {
            WORKER.submit(() -> { }).get();
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        } catch (ExecutionException e) {
            throw new IllegalStateException(e);
        }
    }

    void stop() {
        if (end(State.STOPPED) && run != null) run.cancel(true);
    }

    private void work() {
        try {
            if (!new File(own, DataFolder.DATA).exists()) DataCopy.run(DataCopy.plan(source.root, own), this::at);
            DataFolder.Result r = DataFolder.check(own, true);
            boolean failed = false;
            synchronized (this) {
                if (state != State.COPYING) return;
                if (r.complete()) {
                    try {
                        DataFolder.save(saved, r);
                    } catch (IOException e) {
                        failed = true;
                    }
                }
                copied = r;
                unsaved = failed;
                end(r.complete() && !failed ? State.DONE : State.FAILED);
            }
        } catch (DataCopy.Failure e) {
            synchronized (this) {
                failure = e;
                end(State.FAILED);
            }
        } catch (CancellationException e) {
            end(State.STOPPED);
        }
    }

    private synchronized boolean end(State s) {
        if (state != State.COPYING) return false;
        state = s;
        return true;
    }

    private synchronized void at(long now, long whole) {
        long ms = System.nanoTime() / 1_000_000;
        done = now;
        all = whole;
        if (ms - last < 250 && now < whole) return;
        last = ms;
        meter.add(ms, now);
        speed = meter.speed();
        left = meter.secondsLeft(whole);
    }

    synchronized State state() { return state; }

    synchronized DataFolder.Result copied() { return copied; }

    synchronized DataCopy.Failure failure() { return failure; }

    synchronized boolean unsaved() { return unsaved; }

    synchronized float part() { return all > 0 ? done / (float) all : 0; }

    synchronized long done() { return done; }

    synchronized long all() { return all; }

    synchronized double speed() { return speed; }

    synchronized long secondsLeft() { return left; }
}
