/* led_client.c — APK 侧 JNI 库 (libledclient.so)
 *
 * 两种后端, 由编译开关切换。**Java 侧 API 完全一样**, 切换不动 APK 代码:
 *
 *   默认 (socket 模式)     连 abstract socket 找 ledd, ledd 才碰 spidev。
 *                          不需要改 ROM, 但需要 adb root 手动起 ledd —— 开发期用这个。
 *
 *   -DLED_DIRECT_SPI       本进程直接 open /dev/spidev1.0, 不需要 ledd。
 *                          前提是 APK 为平台签名 system uid, 且 vendor ueventd.rc
 *                          有一行 "/dev/spidev1.0 0660 system system"。
 *                          出厂形态用这个 —— 少一个进程、少一层 IPC、少一个攻击面。
 *
 * 这个开关就是「争取到那一行权限」与「争取不到」之间的全部差异。
 */
#include <jni.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <android/log.h>

#include "proto.h"

#define TAG "LedClient"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  TAG, __VA_ARGS__)

/* 与 Java 侧 LedStrip.ERR_* 对应 */
#define ERR_CONNECT   (-1)
#define ERR_IO        (-2)
#define ERR_PROTO     (-3)
#define ERR_RANGE     (-4)
#define ERR_STATE     (-5)

/* ---- 会话状态。灯带是独占资源, 一个进程一个会话就够, 不做多实例 ---- */
static int      g_n_led = 0;
static uint8_t *g_rgb   = NULL;   /* ARGB->RGB 转换的落点, 复用避免每帧 malloc */

#ifdef LED_DIRECT_SPI
/* ===================== 直驱后端 ===================== */
#include "led_core.h"
static struct led_ctx g_ctx;
static int            g_open = 0;

static int backend_open(int n_led, const char *scheme, int budget_ma)
{
    if (led_open(&g_ctx, LED_SPIDEV_DEF, scheme, (size_t)n_led,
                 (unsigned)budget_ma) < 0)
        return ERR_CONNECT;
    g_open = 1;
    return 0;
}
static int backend_send(const uint8_t *rgb, int n, int bright)
{
    (void)n;   /* 调用方已把 rgb 补齐到会话灯数 */
    if (!g_open) return ERR_STATE;
    return led_send(&g_ctx, rgb, (uint8_t)bright) == 0 ? 0 : ERR_IO;
}
static int backend_off(void)
{
    if (!g_open) return ERR_STATE;
    return led_off(&g_ctx) == 0 ? 0 : ERR_IO;
}
static void backend_close(void)
{
    if (g_open) { led_off(&g_ctx); led_close(&g_ctx); g_open = 0; }
}

#else
/* ===================== socket 后端 ===================== */
#include <sys/socket.h>
#include <sys/un.h>
#include <stddef.h>

static int g_fd = -1;

static int write_full(int fd, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    while (len) {
        ssize_t w = write(fd, p, len);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        p += w; len -= (size_t)w;
    }
    return 0;
}

static int read_full(int fd, void *buf, size_t len)
{
    uint8_t *p = buf;
    while (len) {
        ssize_t r = read(fd, p, len);
        if (r == 0) return -1;
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        p += r; len -= (size_t)r;
    }
    return 0;
}

static int backend_open(int n_led, const char *scheme, int budget_ma)
{
    struct sockaddr_un sa;
    size_t nlen = strlen(LEDD_SOCK_NAME);
    socklen_t alen;

    (void)scheme; (void)budget_ma;   /* socket 模式下这两项由 ledd 的启动参数决定 */

    g_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (g_fd < 0) { LOGE("socket: %s", strerror(errno)); return ERR_CONNECT; }

    memset(&sa, 0, sizeof sa);
    sa.sun_family  = AF_UNIX;
    sa.sun_path[0] = '\0';                 /* abstract namespace */
    memcpy(sa.sun_path + 1, LEDD_SOCK_NAME, nlen);
    alen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + nlen);

    if (connect(g_fd, (struct sockaddr *)&sa, alen) < 0) {
        LOGE("connect(\\0%s): %s  —— ledd 没在跑? "
             "adb root && adb shell /data/local/tmp/ledd /dev/spidev1.0 %d n8 &",
             LEDD_SOCK_NAME, strerror(errno), n_led);
        close(g_fd); g_fd = -1;
        return ERR_CONNECT;
    }

    /* PING 一次确认对端是 ledd 而不是别的什么占了这个名字, 顺手拿灯数上限 */
    struct ledd_hdr h; struct ledd_rep rep;
    memset(&h, 0, sizeof h);
    h.magic = LEDD_MAGIC; h.ver = LEDD_VER; h.cmd = LEDD_CMD_PING; h.bright = 255;
    if (write_full(g_fd, &h, sizeof h) < 0 ||
        read_full(g_fd, &rep, sizeof rep) < 0 || rep.magic != LEDD_MAGIC) {
        LOGE("PING 失败, 对端不是 ledd?");
        close(g_fd); g_fd = -1;
        return ERR_PROTO;
    }
    if (rep.n_led_max && n_led > rep.n_led_max) {
        LOGE("灯数 %d 超过 ledd 报告的上限 %u", n_led, rep.n_led_max);
        close(g_fd); g_fd = -1;
        return ERR_RANGE;
    }
    LOGI("已连上 ledd, 灯数上限 %u", rep.n_led_max);
    return 0;
}

static int send_msg(uint8_t cmd, int n_led, int bright,
                    const uint8_t *payload, size_t plen)
{
    struct ledd_hdr h; struct ledd_rep rep;
    if (g_fd < 0) return ERR_STATE;

    memset(&h, 0, sizeof h);
    h.magic  = LEDD_MAGIC;
    h.ver    = LEDD_VER;
    h.cmd    = cmd;
    h.n_led  = (uint16_t)n_led;
    h.bright = (uint8_t)bright;

    if (write_full(g_fd, &h, sizeof h) < 0) return ERR_IO;
    if (plen && write_full(g_fd, payload, plen) < 0) return ERR_IO;
    if (read_full(g_fd, &rep, sizeof rep) < 0) return ERR_IO;
    if (rep.magic != LEDD_MAGIC) return ERR_PROTO;
    return rep.status == LEDD_OK ? 0 : ERR_IO;
}

static int backend_send(const uint8_t *rgb, int n, int bright)
{
    return send_msg(LEDD_CMD_SET_PIXELS, n, bright, rgb, (size_t)n * 3u);
}
static int backend_off(void)
{
    return send_msg(LEDD_CMD_OFF, 0, 255, NULL, 0);
}
static void backend_close(void)
{
    if (g_fd >= 0) { backend_off(); close(g_fd); g_fd = -1; }
}
#endif

/* ===================== JNI 导出 ===================== */

JNIEXPORT jint JNICALL
Java_com_lzmh_ledstrip_LedStrip_nativeOpen(JNIEnv *env, jclass cls,
                                           jint nLed, jstring jscheme, jint budgetMa)
{
    (void)cls;
    if (nLed <= 0 || nLed > 65535) return ERR_RANGE;

    const char *scheme = jscheme ? (*env)->GetStringUTFChars(env, jscheme, NULL) : "n8";
    int rc;

    /* 重复 open 而没 close 是真实场景 (Activity 重建)。不先关一次的话
     * 上一个 socket / spidev fd 就漏了, 而 ledd 那边是单客户端独占,
     * 漏掉的连接会一直占着位置, 新连接卡在 backlog 里 —— 表现为"第二次打不开"。 */
    backend_close();

    free(g_rgb);
    g_rgb = malloc((size_t)nLed * 3u);
    if (!g_rgb) { g_n_led = 0; rc = ERR_STATE; goto out; }
    memset(g_rgb, 0, (size_t)nLed * 3u);
    g_n_led = nLed;

    rc = backend_open(nLed, scheme, budgetMa);
    if (rc != 0) { free(g_rgb); g_rgb = NULL; g_n_led = 0; }

out:
    if (jscheme) (*env)->ReleaseStringUTFChars(env, jscheme, scheme);
    return rc;
}

/* argb: Android 惯用的 0xAARRGGBB, A 忽略 (灯带没有 alpha)。
 * 长度可以小于会话灯数, 剩余补黑 —— 否则第 n+1 颗之后会保持上一帧颜色。 */
JNIEXPORT jint JNICALL
Java_com_lzmh_ledstrip_LedStrip_nativeSetPixels(JNIEnv *env, jclass cls,
                                                jintArray argb, jint bright)
{
    (void)cls;
    if (!g_rgb || g_n_led <= 0) return ERR_STATE;
    if (!argb) return ERR_RANGE;

    jsize n = (*env)->GetArrayLength(env, argb);
    if (n <= 0 || n > g_n_led) return ERR_RANGE;

    jint *px = (*env)->GetIntArrayElements(env, argb, NULL);
    if (!px) return ERR_STATE;

    for (jsize i = 0; i < n; i++) {
        uint32_t v = (uint32_t)px[i];
        g_rgb[i*3 + 0] = (uint8_t)((v >> 16) & 0xFF);   /* R */
        g_rgb[i*3 + 1] = (uint8_t)((v >>  8) & 0xFF);   /* G */
        g_rgb[i*3 + 2] = (uint8_t)( v        & 0xFF);   /* B */
    }
    (*env)->ReleaseIntArrayElements(env, argb, px, JNI_ABORT);   /* 只读, 不回写 */

    if (n < g_n_led) memset(g_rgb + (size_t)n * 3u, 0, (size_t)(g_n_led - n) * 3u);

    /* 通道顺序 G->R->B 的重排在编码侧做 (ledd 或 led_core), 这里一律 R,G,B */
    return backend_send(g_rgb, g_n_led, bright < 0 ? 0 : (bright > 255 ? 255 : bright));
}

JNIEXPORT jint JNICALL
Java_com_lzmh_ledstrip_LedStrip_nativeSetAll(JNIEnv *env, jclass cls,
                                             jint argb, jint bright)
{
    (void)env; (void)cls;
    if (!g_rgb || g_n_led <= 0) return ERR_STATE;
    uint8_t r = (uint8_t)((argb >> 16) & 0xFF);
    uint8_t g = (uint8_t)((argb >>  8) & 0xFF);
    uint8_t b = (uint8_t)( argb        & 0xFF);
    for (int i = 0; i < g_n_led; i++) {
        g_rgb[i*3 + 0] = r; g_rgb[i*3 + 1] = g; g_rgb[i*3 + 2] = b;
    }
    return backend_send(g_rgb, g_n_led, bright < 0 ? 0 : (bright > 255 ? 255 : bright));
}

JNIEXPORT jint JNICALL
Java_com_lzmh_ledstrip_LedStrip_nativeOff(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return backend_off();
}

JNIEXPORT void JNICALL
Java_com_lzmh_ledstrip_LedStrip_nativeClose(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    backend_close();
    free(g_rgb); g_rgb = NULL; g_n_led = 0;
}

JNIEXPORT jboolean JNICALL
Java_com_lzmh_ledstrip_LedStrip_nativeIsDirectMode(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
#ifdef LED_DIRECT_SPI
    return JNI_TRUE;
#else
    return JNI_FALSE;
#endif
}
