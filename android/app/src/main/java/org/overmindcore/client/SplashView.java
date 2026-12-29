package org.overmindcore.client;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.View;

import java.nio.ByteBuffer;

final class SplashView extends View {
    private static final class Layer {
        final Bitmap[] pages = new Bitmap[3];
        final RectF at = new RectF();
        int shown = -1;
    }

    private final Layer[] layers = {new Layer(), new Layer(), new Layer(), new Layer()};
    private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final RectF to = new RectF();
    private int viewW, viewH;

    SplashView(Context c) {
        super(c);
        setBackgroundColor(Panel.GROUND);
        setContentDescription(c.getString(R.string.loading));
        setAlpha(0);
    }

    void layer(int id, int x, int y, int w, int h, int wholeW, int wholeH, ByteBuffer rgba) {
        if (id < 0 || id >= layers.length) return;
        Layer l = layers[id];
        int next;
        synchronized (this) {
            next = (l.shown + 1) % l.pages.length;
        }
        Bitmap b = l.pages[next];
        if (b == null || b.getWidth() != w || b.getHeight() != h) {
            b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
            b.setHasAlpha(false);
        }
        b.copyPixelsFromBuffer(rgba);
        synchronized (this) {
            l.pages[next] = b;
            l.shown = next;
            l.at.set(x, y, x + w, y + h);
            viewW = wholeW;
            viewH = wholeH;
        }
        if (id == 0) post(() -> animate().alpha(1).setDuration(250));
        postInvalidateOnAnimation();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        synchronized (this) {
            if (viewW <= 0 || viewH <= 0) return;
            float k = Math.max(getWidth() / (float) viewW, getHeight() / (float) viewH);
            float left = (getWidth() - viewW * k) * 0.5f, top = (getHeight() - viewH * k) * 0.5f;
            for (Layer l : layers) {
                if (l.shown < 0) continue;
                to.set(left + l.at.left * k, top + l.at.top * k, left + l.at.right * k, top + l.at.bottom * k);
                canvas.drawBitmap(l.pages[l.shown], null, to, paint);
            }
        }
    }
}
