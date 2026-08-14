package com.lzmh.ledstrip;

import android.util.Log;

/**
 * WS2812B 灯带门面。
 *
 * <p>这套 API 在两种后端下完全一致，切换不改调用方代码：
 * <ul>
 *   <li><b>socket 后端</b>（默认，开发期）—— 连 abstract socket 找 {@code ledd}，
 *       需要先 {@code adb root} 手动起 ledd。不改 ROM。</li>
 *   <li><b>直驱后端</b>（出厂）—— so 里直接 open {@code /dev/spidev1.0}。
 *       需要平台签名 system uid + vendor ueventd.rc 里一行
 *       {@code /dev/spidev1.0 0660 system system}。</li>
 * </ul>
 * 用 {@link #isDirectMode()} 可以在运行时看当前 so 是哪种。
 *
 * <p><b>线程约束</b>：所有方法都 synchronized，动画线程与 UI 线程可以混着调，
 * 但底层是一条 SPI 总线，串行化不可避免 —— 别指望并发能提高帧率。
 *
 * <p><b>不要在主线程调</b>：单帧约 1 ms（10 颗 n8），连续刷新会拖 UI。
 * 用 {@link Marquee} 或自己起线程。
 */
public final class LedStrip implements AutoCloseable {

    private static final String TAG = "LedStrip";

    /** n8 编码在默认 spidev bufsiz=4096 下的灯数上限 */
    public static final int MAX_LED_N8 = 151;
    /** n3 编码（9 字节/像素）的上限 */
    public static final int MAX_LED_N3 = 433;

    public static final int ERR_CONNECT = -1;   // ledd 没在跑 / 开不了设备
    public static final int ERR_IO      = -2;
    public static final int ERR_PROTO   = -3;
    public static final int ERR_RANGE   = -4;
    public static final int ERR_STATE   = -5;

    static {
        System.loadLibrary("ledclient");
    }

    private static native int     nativeOpen(int nLed, String scheme, int budgetMa);
    private static native int     nativeSetPixels(int[] argb, int bright);
    private static native int     nativeSetAll(int argb, int bright);
    private static native int     nativeOff();
    private static native void    nativeClose();
    private static native boolean nativeIsDirectMode();

    /** 当前 so 是否为直驱后端（不经 ledd） */
    public static boolean isDirectMode() {
        return nativeIsDirectMode();
    }

    private final int nLed;
    private int  brightness = 255;
    private boolean closed = false;

    private LedStrip(int nLed) {
        this.nLed = nLed;
    }

    /**
     * 打开灯带。本板实测 10 颗、n8 编码。
     *
     * @param nLed 灯珠数，1..{@link #MAX_LED_N8}（n8）
     * @throws LedException 打开失败（最常见原因：ledd 没在跑）
     */
    public static LedStrip open(int nLed) throws LedException {
        return open(nLed, "n8", 0);
    }

    /**
     * @param scheme   "n8"（余量最大，24 B/像素）/ "n3"（最省内存，9 B/像素）/ "n6"（无使用理由）
     * @param budgetMa 电流上限，0 = 不限流。超限时整体等比缩小、保持色相。
     *                 单通道满值按 20 mA 估算，10 颗满白约 600 mA。
     *                 <b>注意：socket 后端下这个参数无效</b> —— 限流由 ledd 的启动参数决定。
     */
    public static synchronized LedStrip open(int nLed, String scheme, int budgetMa)
            throws LedException {
        int max = "n3".equals(scheme) ? MAX_LED_N3 : MAX_LED_N8;
        if (nLed <= 0 || nLed > max) {
            throw new LedException(ERR_RANGE,
                    scheme + " 编码在默认 bufsiz 下上限 " + max + " 颗，收到 " + nLed);
        }
        int rc = nativeOpen(nLed, scheme, budgetMa);
        if (rc != 0) throw new LedException(rc, describe(rc));
        Log.i(TAG, "已打开 " + nLed + " 颗 / " + scheme
                + " / " + (isDirectMode() ? "直驱" : "socket→ledd"));
        return new LedStrip(nLed);
    }

    public int size() { return nLed; }

    /** 全局亮度 0..255。作用在每帧之上，不改动传入的像素值。 */
    public synchronized void setBrightness(int b) {
        brightness = b < 0 ? 0 : (b > 255 ? 255 : b);
    }

    public synchronized int getBrightness() { return brightness; }

    /**
     * 逐像素写一帧。跑马灯每帧调一次。
     *
     * @param argb 0xAARRGGBB 数组，A 忽略。长度可少于灯数，剩余自动补黑
     *             （不补的话第 n+1 颗之后会保持上一帧颜色）。
     */
    public synchronized void setPixels(int[] argb) throws LedException {
        checkOpen();
        int rc = nativeSetPixels(argb, brightness);
        if (rc != 0) throw new LedException(rc, describe(rc));
    }

    /** 整条同色。{@code argb} 用 {@link android.graphics.Color} 的常量也行。 */
    public synchronized void setAll(int argb) throws LedException {
        checkOpen();
        int rc = nativeSetAll(argb, brightness);
        if (rc != 0) throw new LedException(rc, describe(rc));
    }

    /** 全灭。不抛异常 —— 熄灯通常在 finally / onPause 里调，那儿不该再炸。 */
    public synchronized void off() {
        if (closed) return;
        int rc = nativeOff();
        if (rc != 0) Log.w(TAG, "off() 失败: " + describe(rc));
    }

    /** 熄灭并释放。socket 后端下 ledd 侧也会兜底熄灭一次。 */
    @Override
    public synchronized void close() {
        if (closed) return;
        closed = true;
        nativeClose();
    }

    private void checkOpen() throws LedException {
        if (closed) throw new LedException(ERR_STATE, "已 close");
    }

    private static String describe(int rc) {
        switch (rc) {
            case ERR_CONNECT:
                return isDirectMode()
                        ? "开不了 /dev/spidev1.0 —— 检查 ueventd.rc 那行权限是否已加，"
                          + "以及本应用是否为平台签名 system uid"
                        : "连不上 ledd —— adb root 后跑: "
                          + "/data/local/tmp/ledd /dev/spidev1.0 10 n8 &";
            case ERR_IO:    return "SPI 传输失败（整帧是否超过 bufsiz=4096？）";
            case ERR_PROTO: return "协议不匹配（so 与 ledd 版本不一致？）";
            case ERR_RANGE: return "灯数或参数越界";
            case ERR_STATE: return "会话未打开或已关闭";
            default:        return "未知错误 " + rc;
        }
    }

    /** 灯带操作失败。{@link #code} 是上面的 ERR_* 之一。 */
    public static final class LedException extends Exception {
        public final int code;
        LedException(int code, String msg) {
            super(msg + " (code=" + code + ")");
            this.code = code;
        }
    }
}
