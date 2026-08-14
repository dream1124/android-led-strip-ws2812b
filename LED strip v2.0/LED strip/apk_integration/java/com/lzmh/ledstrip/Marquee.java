package com.lzmh.ledstrip;

import android.graphics.Color;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;

/**
 * 跑马灯动画驱动器。
 *
 * <p>自带一条 HandlerThread —— 不能在主线程刷灯：10 颗 n8 单帧约 1 ms
 * （851 µs 传输 + 135.9 µs ioctl 固定开销），30 fps 下每秒占 30 ms，
 * 放主线程会明显掉帧。
 *
 * <p>帧率上限的算法：单帧耗时 ≈ 整帧字节数 × 8 / SCLK + 135.9 µs。
 * 10 颗 n8 是 702 B → 851 µs + 136 µs ≈ 1 ms，理论 1000 fps，
 * 所以 30/60 fps 毫无压力。灯数多了要重算 —— 151 颗 n8 是 4062 B → 约 5 ms/帧，
 * 60 fps 仍够，但已经用掉 30% 占空。
 *
 * <pre>{@code
 * LedStrip strip = LedStrip.open(10);
 * Marquee m = new Marquee(strip);
 * m.setMode(Marquee.Mode.COMET);
 * m.setColor(Color.RED);
 * m.start();
 * ...
 * m.stop();       // 停动画并熄灭
 * strip.close();
 * }</pre>
 */
public final class Marquee {

    private static final String TAG = "Marquee";

    public enum Mode {
        /** 单点跑马：一个亮点循环移动，其余全灭 */
        DOT,
        /** 彗尾跑马：亮点带一条指数衰减的尾巴，视觉上最像"跑" */
        COMET,
        /** 彩虹流动：整条铺满色环并整体旋转 */
        RAINBOW,
        /** 呼吸：整条同色，亮度正弦起伏 */
        BREATH,
    }

    private final LedStrip strip;
    private final int      n;
    private final int[]    frame;

    private HandlerThread thread;
    private Handler       handler;

    private volatile Mode mode     = Mode.COMET;
    private volatile int  color    = Color.RED;
    private volatile int  fps      = 30;
    private volatile int  tailLen  = 4;     // COMET 尾巴长度
    private volatile int  stepPer  = 1;     // 每帧前进几颗（负数反向）
    private volatile boolean running = false;

    private int    pos   = 0;               // 当前头部位置
    private double phase = 0.0;             // RAINBOW / BREATH 用的相位 0..1

    public Marquee(LedStrip strip) {
        this.strip = strip;
        this.n     = strip.size();
        this.frame = new int[n];
    }

    public Marquee setMode(Mode m)      { this.mode = m; return this; }
    public Marquee setColor(int argb)   { this.color = argb; return this; }
    /** 帧率，1..120。10 颗灯建议 30 —— 再高人眼看不出，只是白烧 SPI。 */
    public Marquee setFps(int f)        { this.fps = clamp(f, 1, 120); return this; }
    /** COMET 尾巴长度，1..n */
    public Marquee setTailLength(int t) { this.tailLen = clamp(t, 1, n); return this; }
    /** 每帧前进几颗；负数反向跑 */
    public Marquee setStep(int s)       { this.stepPer = s; return this; }

    public boolean isRunning() { return running; }

    public synchronized void start() {
        if (running) return;
        running = true;
        thread  = new HandlerThread("marquee");
        thread.start();
        handler = new Handler(thread.getLooper());
        handler.post(tick);
    }

    /** 停动画并熄灭。可重复调。 */
    public synchronized void stop() {
        if (!running) return;
        running = false;
        if (handler != null) handler.removeCallbacksAndMessages(null);
        if (thread != null) {
            thread.quitSafely();
            try { thread.join(500); } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }
            thread = null;
        }
        handler = null;
        strip.off();      // 停了不熄灯会留一条亮着
    }

    private final Runnable tick = new Runnable() {
        @Override public void run() {
            if (!running) return;
            long t0 = System.nanoTime();

            render();
            try {
                strip.setPixels(frame);
            } catch (LedStrip.LedException e) {
                // 传输失败通常是 ledd 挂了或被拔线，重试没意义，停掉更诚实
                Log.e(TAG, "刷帧失败，停止动画: " + e.getMessage());
                running = false;
                return;
            }

            advance();

            // 补偿本帧的渲染+传输耗时，避免实际帧率被拖低
            long spentMs = (System.nanoTime() - t0) / 1_000_000L;
            long delay   = Math.max(0, (1000L / fps) - spentMs);
            if (running && handler != null) handler.postDelayed(this, delay);
        }
    };

    private void render() {
        switch (mode) {
            case DOT:     renderDot();     break;
            case COMET:   renderComet();   break;
            case RAINBOW: renderRainbow(); break;
            case BREATH:  renderBreath();  break;
        }
    }

    private void renderDot() {
        java.util.Arrays.fill(frame, 0);
        frame[mod(pos, n)] = color;
    }

    /** 头部满亮，往后每颗按 1/2 衰减 —— 指数衰减比线性更像真实余晖 */
    private void renderComet() {
        java.util.Arrays.fill(frame, 0);
        int r = Color.red(color), g = Color.green(color), b = Color.blue(color);
        for (int i = 0; i < tailLen; i++) {
            int idx = mod(pos - i * sign(stepPer), n);
            int num = 1 << (tailLen - 1 - i);           // 权重: ...8,4,2,1
            int den = 1 << (tailLen - 1);
            frame[idx] = Color.rgb(r * num / den, g * num / den, b * num / den);
        }
    }

    private void renderRainbow() {
        for (int i = 0; i < n; i++) {
            double h = phase + (double) i / n;
            frame[i] = hsvToRgb(h - Math.floor(h), 1.0, 1.0);
        }
    }

    private void renderBreath() {
        // 0.5 + 0.5*sin 让亮度在 0..1 之间平滑往复
        double k = 0.5 + 0.5 * Math.sin(phase * 2 * Math.PI);
        int r = (int) (Color.red(color)   * k);
        int g = (int) (Color.green(color) * k);
        int b = (int) (Color.blue(color)  * k);
        java.util.Arrays.fill(frame, Color.rgb(r, g, b));
    }

    private void advance() {
        pos = mod(pos + stepPer, n);
        // 彩虹转一圈 / 呼吸一个周期都取约 2 秒
        phase += 1.0 / (fps * 2.0);
        if (phase >= 1.0) phase -= 1.0;
    }

    /** h,s,v ∈ [0,1] */
    private static int hsvToRgb(double h, double s, double v) {
        int    i = (int) (h * 6);
        double f = h * 6 - i;
        double p = v * (1 - s);
        double q = v * (1 - f * s);
        double t = v * (1 - (1 - f) * s);
        double r, g, b;
        switch (i % 6) {
            case 0:  r = v; g = t; b = p; break;
            case 1:  r = q; g = v; b = p; break;
            case 2:  r = p; g = v; b = t; break;
            case 3:  r = p; g = q; b = v; break;
            case 4:  r = t; g = p; b = v; break;
            default: r = v; g = p; b = q; break;
        }
        return Color.rgb((int) (r * 255), (int) (g * 255), (int) (b * 255));
    }

    /** Java 的 % 对负数返回负值，这里要真正的模 */
    private static int mod(int a, int m) { return ((a % m) + m) % m; }
    private static int sign(int v)       { return v >= 0 ? 1 : -1; }
    private static int clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
}
