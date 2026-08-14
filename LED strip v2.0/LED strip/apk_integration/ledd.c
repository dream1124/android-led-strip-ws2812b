/* ledd.c — 常驻灯带服务: 独占 /dev/spidev1.0, 从 abstract unix socket 收 RGB 帧
 *
 * 为什么要 daemon 而不是让 APK 直接 open spidev:
 *   节点是 crw------- root root, APK 进程 (system uid 也一样) DAC 就被拦住。
 *   把 .so 打进 APK 不改变进程的 uid, 所以「so 直驱」在不改 ROM 时不成立。
 *   详见 ../rk3576_research.md §4.2。
 *
 * 为什么用 abstract namespace socket (sun_path[0]='\0') 而不是 /dev/socket/ledd:
 *   /dev/socket 下的节点要 init 在 .rc 里声明才会创建 —— 那是 ROM 改动。
 *   abstract socket 不占文件系统、不受文件权限约束、进程自己就能 bind,
 *   所以开发期一行 ROM 都不用改。Android 的 LocalSocket 用的就是这个命名空间。
 *
 *   ⚠ 代价: abstract socket 没有文件权限这一层, **任何进程都能连上**。
 *      SELinux Permissive 下也没有 MAC 兜着。出厂必须换成
 *      init.rc 声明的 /dev/socket/ledd (0660 system system) + sepolicy,
 *      或者干脆走「一行 ueventd.rc + so 直驱」省掉本进程。见 README.md。
 *
 * 开发期用法:
 *   adb root && adb push ledd /data/local/tmp/ && adb shell chmod 755 /data/local/tmp/ledd
 *   adb shell /data/local/tmp/ledd /dev/spidev1.0 10 n8 &
 */
#define _GNU_SOURCE
#include "led_core.h"
#include "proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>

static volatile sig_atomic_t g_quit = 0;
static void on_signal(int sig) { (void)sig; g_quit = 1; }

/* SOCK_STREAM 不保证一次 read 拿全一条消息, 必须读满。
 * 返回 1 读满, 0 对端正常关闭, -1 出错 */
static int read_full(int fd, void *buf, size_t len)
{
    uint8_t *p = buf;
    while (len) {
        ssize_t r = read(fd, p, len);
        if (r == 0) return 0;
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        p += r; len -= (size_t)r;
    }
    return 1;
}

static void reply(int fd, uint8_t status, size_t cap)
{
    struct ledd_rep rep;
    rep.magic     = LEDD_MAGIC;
    rep.status    = status;
    rep.n_led_max = (uint8_t)(cap > 255 ? 255 : cap);
    (void)!write(fd, &rep, sizeof rep);   /* 客户端可能已跑掉, 写失败不算错 */
}

/* 处理一条消息。返回 0 继续, -1 该断开连接 */
static int handle_msg(int cfd, struct led_ctx *c, uint8_t *rxbuf, size_t rxcap)
{
    struct ledd_hdr h;
    size_t cap = led_max_leds(c->s, LED_BUFSIZ_DEF);

    int r = read_full(cfd, &h, sizeof h);
    if (r <= 0) return -1;                  /* 断开或出错 */

    /* ⚠ 头里的每个字段都来自客户端, 一律不可信 */
    if (h.magic != LEDD_MAGIC || h.ver != LEDD_VER) {
        fprintf(stderr, "[ledd] 坏包: magic=%04X ver=%u\n", h.magic, h.ver);
        reply(cfd, LEDD_EBADMSG, cap);
        return -1;                          /* 协议已失同步, 直接断 */
    }

    switch (h.cmd) {
    case LEDD_CMD_SET_PIXELS: {
        /* n_led 必须同时不超过本次会话的灯数和缓冲上限 —— 前者防越界写 rxbuf,
         * 后者防 EMSGSIZE。两个都查, 不靠其中任一个兜。 */
        if (h.n_led == 0 || h.n_led > c->n_led || (size_t)h.n_led * 3u > rxcap) {
            fprintf(stderr, "[ledd] n_led=%u 越界 (本会话 %zu 颗)\n",
                    h.n_led, c->n_led);
            reply(cfd, LEDD_ERANGE, cap);
            return -1;
        }
        size_t need = (size_t)h.n_led * 3u;
        if (read_full(cfd, rxbuf, need) <= 0) return -1;

        /* 客户端给的灯数可以少于会话灯数, 剩下的补黑 ——
         * 否则第 n+1 颗之后会保持上一帧颜色 (见 rk3576_ws2812b.md §2 的提醒) */
        if ((size_t)h.n_led < c->n_led)
            memset(rxbuf + need, 0, (c->n_led - h.n_led) * 3u);

        int ok = led_send(c, rxbuf, h.bright) == 0;
        reply(cfd, ok ? LEDD_OK : LEDD_EIO, cap);
        return ok ? 0 : -1;
    }
    case LEDD_CMD_SET_ALL: {
        uint8_t rgb[3];
        if (read_full(cfd, rgb, 3) <= 0) return -1;
        int ok = led_send_all(c, rgb[0], rgb[1], rgb[2], h.bright) == 0;
        reply(cfd, ok ? LEDD_OK : LEDD_EIO, cap);
        return ok ? 0 : -1;
    }
    case LEDD_CMD_OFF: {
        int ok = led_off(c) == 0;
        reply(cfd, ok ? LEDD_OK : LEDD_EIO, cap);
        return ok ? 0 : -1;
    }
    case LEDD_CMD_PING:
        reply(cfd, LEDD_OK, cap);
        return 0;
    default:
        fprintf(stderr, "[ledd] 未知 cmd=%u\n", h.cmd);
        reply(cfd, LEDD_EBADMSG, cap);
        return -1;
    }
}

static int bind_abstract(const char *name)
{
    struct sockaddr_un sa;
    size_t nlen = strlen(name);
    int fd;

    if (nlen + 1 > sizeof sa.sun_path) {
        fprintf(stderr, "[ledd] socket 名过长\n");
        return -1;
    }
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) { perror("socket"); return -1; }

    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    sa.sun_path[0] = '\0';                       /* abstract namespace 标志 */
    memcpy(sa.sun_path + 1, name, nlen);

    /* 地址长度只算到名字末尾, 不含尾部的填充零 —— 多算会让名字里带上 '\0',
     * Java 侧的 LocalSocketAddress 就连不上了 */
    socklen_t alen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + nlen);

    if (bind(fd, (struct sockaddr *)&sa, alen) < 0) {
        perror("bind");
        if (errno == EADDRINUSE)
            fprintf(stderr, "  已经有一个 ledd 在跑? pkill ledd 后重试\n");
        close(fd); return -1;
    }
    if (listen(fd, 4) < 0) { perror("listen"); close(fd); return -1; }
    return fd;
}

static void usage(const char *p)
{
    fprintf(stderr,
        "用法: %s [spidev] [灯数] [n3|n6|n8] [限流mA]\n"
        "  默认: %s 10 n8 0(不限流)\n"
        "  限流按单通道满值 %u mA 线性估算; 10 颗满白约 600 mA。\n"
        "  socket: abstract namespace \"%s\" (Java 侧用 LocalSocketAddress ABSTRACT)\n",
        p, LED_SPIDEV_DEF, LED_MA_PER_CH, LEDD_SOCK_NAME);
}

int main(int argc, char **argv)
{
    const char *dev    = (argc > 1) ? argv[1] : LED_SPIDEV_DEF;
    const char *scheme = (argc > 3) ? argv[3] : "n8";
    long        nled   = (argc > 2) ? strtol(argv[2], NULL, 10) : 10;
    long        budget = (argc > 4) ? strtol(argv[4], NULL, 10) : 0;
    struct led_ctx ctx;
    int sfd;

    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")))
        { usage(argv[0]); return 0; }
    if (nled <= 0 || budget < 0) { usage(argv[0]); return 2; }

    /* 客户端半途跑掉时 write 会触发 SIGPIPE, 默认动作是杀进程 —— daemon 不能死在这 */
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT,  on_signal);
    signal(SIGTERM, on_signal);

    if (led_open(&ctx, dev, scheme, (size_t)nled, (unsigned)budget) < 0)
        return 1;

    unsigned baudr = led_expect_baudr(ctx.s->hz);
    printf("[ledd] %s %s %zu 颗 | BAUDR %u -> SCLK %.6f MHz | 整帧 %zu B (上限 %zu 颗)\n",
           dev, ctx.s->name, ctx.n_led, baudr,
           (double)LED_PARENT_HZ / baudr / 1e6,
           (size_t)ctx.s->reset * 2u + (size_t)ctx.s->spb * 3u * ctx.n_led,
           led_max_leds(ctx.s, LED_BUFSIZ_DEF));
    if (budget) printf("[ledd] 限流 %ld mA\n", budget);

    sfd = bind_abstract(LEDD_SOCK_NAME);
    if (sfd < 0) { led_close(&ctx); return 1; }
    printf("[ledd] 就绪, 监听 abstract socket \"%s\"\n", LEDD_SOCK_NAME);
    fflush(stdout);

    /* 开机先熄灭, 免得沿用上次残留 */
    led_off(&ctx);

    /* 单客户端独占: 灯带是独占资源, 两个客户端交替发帧只会互相打断。
     * accept 后一直服务到断开, 期间新连接排在 backlog 里等。 */
    uint8_t *rxbuf = malloc((size_t)ctx.n_led * 3u);
    if (!rxbuf) { fprintf(stderr, "内存不足\n"); close(sfd); led_close(&ctx); return 1; }

    while (!g_quit) {
        int cfd = accept(sfd, NULL, NULL);
        if (cfd < 0) { if (errno == EINTR) continue; perror("accept"); break; }
        printf("[ledd] 客户端接入\n"); fflush(stdout);

        while (!g_quit && handle_msg(cfd, &ctx, rxbuf, (size_t)ctx.n_led * 3u) == 0)
            ;

        close(cfd);
        /* 兜底熄灭: 客户端崩了不能留一条亮灯 —— 这正是 daemon 比 so 直驱多出来的价值 */
        led_off(&ctx);
        printf("[ledd] 客户端断开, 已熄灭\n"); fflush(stdout);
    }

    printf("[ledd] 退出\n");
    led_off(&ctx);
    free(rxbuf);
    close(sfd);
    led_close(&ctx);
    return 0;
}
