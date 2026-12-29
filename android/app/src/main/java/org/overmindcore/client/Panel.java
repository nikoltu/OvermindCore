package org.overmindcore.client;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.Shader;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.RippleDrawable;
import android.view.View;
import android.view.ViewGroup;

final class Panel {
    static final int GROUND = Color.rgb(0x04, 0x08, 0x14);
    static final int DEEP = Color.rgb(0x08, 0x14, 0x2c);
    static final int TOP = Color.rgb(0x11, 0x27, 0x44);
    static final int LOW = Color.rgb(0x06, 0x0e, 0x1d);
    static final int LINE = Color.rgb(0x2c, 0x54, 0x7e);
    static final int STEEL = Color.rgb(0x70, 0xac, 0xd6);
    static final int CYAN = Color.rgb(0x4a, 0xce, 0xff);
    static final int BLUE = Color.rgb(0x1a, 0x70, 0xe6);
    static final int ICE = Color.rgb(0xe2, 0xf9, 0xff);
    static final int TEXT = Color.rgb(0xd0, 0xe4, 0xf4);
    static final int DIM = Color.rgb(0x92, 0xb0, 0xca);
    static final int WARN = Color.rgb(0xff, 0xc1, 0x6b);

    enum Look { CONSOLE, CARD, CARD_HOT, BUTTON, BUTTON_MAIN, STEP }

    private Panel() {}

    static int fade(int color, int alpha) { return (color & 0xffffff) | alpha << 24; }

    static Drawable frame(Context c, Look look) { return new Frame(c.getResources().getDisplayMetrics().density, look, false); }

    static Drawable press(Context c, Look look) {
        float dp = c.getResources().getDisplayMetrics().density;
        return new RippleDrawable(ColorStateList.valueOf(fade(CYAN, 0x60)), new Frame(dp, look, false), new Frame(dp, look, true));
    }

    static final class Frame extends Drawable {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();
        private final float dp;
        private final Look look;
        private final boolean mask;

        Frame(float dp, Look look, boolean mask) {
            this.dp = dp;
            this.look = look;
            this.mask = mask;
        }

        private void shape(Rect b, float in, float cut) {
            float l = b.left + in, t = b.top + in, r = b.right - in, m = b.bottom - in;
            boolean full = look == Look.CONSOLE;
            path.reset();
            path.moveTo(l + cut, t);
            path.lineTo(full ? r - cut : r, t);
            path.lineTo(r, full ? t + cut : t);
            path.lineTo(r, m - cut);
            path.lineTo(r - cut, m);
            path.lineTo(full ? l + cut : l, m);
            path.lineTo(l, full ? m - cut : m);
            path.lineTo(l, t + cut);
            path.close();
        }

        private void stroke(Canvas c, int color, float width) {
            paint.setShader(null);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(width);
            paint.setColor(color);
            c.drawPath(path, paint);
        }

        private void energy(Canvas c, float... points) {
            path.reset();
            path.moveTo(points[0], points[1]);
            for (int i = 2; i < points.length; i += 2) path.lineTo(points[i], points[i + 1]);
            stroke(c, fade(BLUE, 0x30), 9 * dp);
            stroke(c, fade(BLUE, 0x60), 5 * dp);
            stroke(c, CYAN, 2 * dp);
        }

        @Override
        public void draw(Canvas c) {
            Rect b = getBounds();
            boolean console = look == Look.CONSOLE, main = look == Look.BUTTON_MAIN;
            boolean hot = main || look == Look.CARD_HOT || look == Look.STEP;
            float cut = (console ? 16 : 9) * dp, half = dp * 0.75f;
            shape(b, half, cut);
            paint.setStyle(Paint.Style.FILL);
            if (mask) {
                paint.setShader(null);
                paint.setColor(Color.WHITE);
                c.drawPath(path, paint);
                return;
            }
            int top = main ? Color.rgb(0x1f, 0x74, 0xcc) : console ? fade(TOP, 0xec) : hot ? Color.rgb(0x12, 0x36, 0x5e) : Color.rgb(0x10, 0x22, 0x3a);
            int low = main ? Color.rgb(0x0c, 0x3a, 0x7e) : console ? fade(LOW, 0xf0) : hot ? Color.rgb(0x0a, 0x1d, 0x38) : Color.rgb(0x08, 0x13, 0x24);
            paint.setColor(Color.WHITE);
            paint.setShader(new LinearGradient(0, b.top, 0, console ? b.top + b.height() * 0.75f : b.bottom, top, low, Shader.TileMode.CLAMP));
            c.drawPath(path, paint);
            if (hot) stroke(c, fade(BLUE, 0x48), 5 * dp);
            stroke(c, hot ? CYAN : console ? fade(STEEL, 0xb0) : LINE, 1.5f * dp);
            if (console) {
                shape(b, 5 * dp, cut - 2 * dp);
                stroke(c, fade(LINE, 0x90), dp);
                float l = b.left + half, t = b.top + half, r = b.right - half, m = b.bottom - half;
                energy(c, l, t + cut, l + cut, t, l + cut + 110 * dp, t);
                energy(c, r, m - cut, r - cut, m, r - cut - 50 * dp, m);
            }
        }

        @Override
        public void setAlpha(int alpha) {}

        @Override
        public void setColorFilter(ColorFilter f) {}

        @Override
        public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    static final class Backdrop extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        Backdrop(Context c) {
            super(c);
            setLayerType(LAYER_TYPE_HARDWARE, null);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), dp = getResources().getDisplayMetrics().density;
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.WHITE);
            paint.setShader(new LinearGradient(0, 0, 0, h, GROUND, DEEP, Shader.TileMode.CLAMP));
            c.drawRect(0, 0, w, h, paint);
            paint.setShader(new RadialGradient(w * 0.16f, h * 0.26f, h * 0.8f, fade(BLUE, 0x3c), fade(BLUE, 0), Shader.TileMode.CLAMP));
            c.drawRect(0, 0, w, h, paint);
            paint.setShader(null);
            java.util.Random random = new java.util.Random(11);
            for (int i = 0; i < 150; ++i) {
                float bright = random.nextFloat();
                paint.setColor(fade(ICE, (int) (40 + 170 * bright * bright * bright)));
                c.drawCircle(random.nextFloat() * w, random.nextFloat() * h, (0.4f + 0.7f * bright * bright) * dp, paint);
            }
            float cx = w + h * 0.10f, cy = h * 0.47f, r = h * 0.86f, side = h * 0.036f;
            path.reset();
            for (int row = -1; row * side * 1.5f < h + side; ++row) {
                for (float x = (row & 1) == 0 ? 0 : side * 0.866f; x < w + side; x += side * 1.732f) {
                    float y = row * side * 1.5f;
                    if (Math.hypot(x - cx, y - cy) > r - side) continue;
                    path.moveTo(x, y - side);
                    path.lineTo(x + side * 0.866f, y - side * 0.5f);
                    path.lineTo(x + side * 0.866f, y + side * 0.5f);
                    path.lineTo(x, y + side);
                }
            }
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(dp * 0.8f);
            paint.setColor(fade(CYAN, 0x38));
            c.drawPath(path, paint);
            int[] alpha = {0x18, 0x28, 0x48, 0xd0};
            float[] width = {16, 9, 4.5f, 1.5f};
            for (int i = 0; i < alpha.length; ++i) {
                paint.setStrokeWidth(width[i] * dp);
                paint.setColor(fade(i == 3 ? ICE : BLUE, alpha[i]));
                c.drawCircle(cx, cy, r, paint);
            }
        }
    }

    static final class Wordmark extends View {
        private static final String LETTERS = "OVERMINDCORE";
        private static final float TRACK = 1.8f;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();

        Wordmark(Context c) {
            super(c);
            setContentDescription(c.getString(R.string.app_name));
        }

        private static float width(char c) { return c == 'I' ? 0 : 4; }

        private static String strokes(char c) {
            switch (c) {
                case 'O': return "10 30 41 45 36 16 05 01 10";
                case 'V': return "00 26 40";
                case 'E': return "40 00 06 46,03 33";
                case 'R': return "06 00 30 41 42 33 03,23 46";
                case 'M': return "06 00 23 40 46";
                case 'I': return "00 06";
                case 'N': return "06 00 46 40";
                case 'D': return "00 30 41 45 36 06 00";
                default: return "41 30 10 01 05 16 36 45";
            }
        }

        @Override
        protected void onDraw(Canvas c) {
            float units = -TRACK;
            for (int i = 0; i < LETTERS.length(); ++i) units += width(LETTERS.charAt(i)) + TRACK;
            float k = Math.min(getWidth() / (units + 2), getHeight() / 8f), x = k, y = (getHeight() - 6 * k) * 0.5f;
            path.reset();
            for (int i = 0; i < LETTERS.length(); ++i) {
                char letter = LETTERS.charAt(i);
                for (String line : strokes(letter).split(",")) {
                    boolean open = false;
                    for (String p : line.split(" ")) {
                        float px = x + (p.charAt(0) - '0') * k, py = y + (p.charAt(1) - '0') * k;
                        if (open) path.lineTo(px, py);
                        else path.moveTo(px, py);
                        open = true;
                    }
                }
                x += (width(letter) + TRACK) * k;
            }
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeCap(Paint.Cap.ROUND);
            paint.setStrokeJoin(Paint.Join.ROUND);
            paint.setShader(null);
            paint.setColor(fade(BLUE, 0x50));
            paint.setStrokeWidth(2.4f * k);
            c.drawPath(path, paint);
            paint.setColor(Color.WHITE);
            paint.setShader(new LinearGradient(0, y, 0, y + 6 * k, ICE, CYAN, Shader.TileMode.CLAMP));
            paint.setStrokeWidth(0.95f * k);
            c.drawPath(path, paint);
        }
    }

    static final class Bar extends View {
        private static final int CELLS = 40;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();
        private float part = -1;

        Bar(Context c) { super(c); }

        void set(float value) {
            part = value;
            setContentDescription(value < 0 ? null : Math.round(value * 100) + "%");
            invalidate();
        }

        @Override
        protected void onDraw(Canvas c) {
            float dp = getResources().getDisplayMetrics().density, lean = getHeight() * 0.4f, w = getWidth() - lean, pitch = w / CELLS;
            float move = (android.os.SystemClock.uptimeMillis() % 2400) / 2400f;
            for (int i = 0; i < CELLS; ++i) {
                float on;
                if (part < 0) {
                    float d = Math.abs((i + 0.5f) / CELLS - (move * 1.4f - 0.2f));
                    on = Math.max(0, 1 - d * 6);
                } else {
                    on = Math.max(0, Math.min(1, part * CELLS - i));
                }
                float x = i * pitch + dp, r = (i + 1) * pitch - dp;
                path.reset();
                path.moveTo(x + lean, 0);
                path.lineTo(r + lean, 0);
                path.lineTo(r, getHeight());
                path.lineTo(x, getHeight());
                path.close();
                paint.setShader(null);
                paint.setColor(Color.rgb(0x12, 0x2a, 0x46));
                c.drawPath(path, paint);
                if (on <= 0) continue;
                paint.setColor(Color.WHITE);
                paint.setShader(new LinearGradient(0, 0, 0, getHeight(), CYAN, BLUE, Shader.TileMode.CLAMP));
                paint.setAlpha((int) (255 * on));
                c.drawPath(path, paint);
            }
            if (part < 0) postInvalidateDelayed(40);
        }
    }

    static final class Flow extends ViewGroup {
        private final int gap;

        Flow(Context c, int gap) {
            super(c);
            this.gap = gap;
        }

        private int place(int width, boolean set) {
            int x = 0, y = 0, row = 0;
            for (int i = 0; i < getChildCount(); ++i) {
                View v = getChildAt(i);
                int w = v.getMeasuredWidth(), h = v.getMeasuredHeight();
                if (x > 0 && x + w > width) {
                    x = 0;
                    y += row + gap;
                    row = 0;
                }
                if (set) v.layout(x, y, x + w, y + h);
                x += w + gap;
                row = Math.max(row, h);
            }
            return y + row;
        }

        @Override
        protected void onMeasure(int widthSpec, int heightSpec) {
            int width = MeasureSpec.getSize(widthSpec);
            for (int i = 0; i < getChildCount(); ++i) {
                getChildAt(i).measure(MeasureSpec.makeMeasureSpec(width, MeasureSpec.AT_MOST), MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED));
            }
            setMeasuredDimension(width, place(width, false));
        }

        @Override
        protected void onLayout(boolean changed, int l, int t, int r, int b) { place(r - l, true); }
    }
}
