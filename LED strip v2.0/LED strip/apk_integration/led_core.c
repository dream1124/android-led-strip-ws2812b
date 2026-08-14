/* led_core.c — 见 led_core.h 顶部说明 */
#define _GNU_SOURCE
#include "led_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>

/* 三个请求值都整除 198e6 (198e6/72=2750000, /36=5500000, /30=6600000),
 * 所以不受 DIV_ROUND_UP 取整陷阱影响 —— 详见 ../rk3576_ws2812b.md §1 的警示框。 */
static const struct led_scheme SCHEMES[] = {
    /* name  n  请求Hz     spb reset p0 p1   -> BAUDR / SCLK / T0H / 双规余量 */
    { "n3", 3, 2750000u, 3,  97u, 1, 2 },  /* 72 / 2.750000M / 363.6ns / 16.4ns  最省内存 */
    { "n6", 6, 5500000u, 6, 193u, 2, 4 },  /* 36 / 5.500000M / 363.6ns / 16.4ns  与 n3 同波形 */
    { "n8", 8, 6600000u, 8, 231u, 2, 5 },  /* 30 / 6.600000M / 303.0ns / 53.0ns  余量最大 */
};

const struct led_scheme *led_scheme_by_name(const char *name)
{
    if (!name) return NULL;
    for (unsigned i = 0; i < sizeof SCHEMES / sizeof SCHEMES[0]; i++)
        if (!strcmp(SCHEMES[i].name, name)) return &SCHEMES[i];
    return NULL;
}

size_t led_max_leds(const struct led_scheme *s, unsigned bufsiz)
{
    size_t overhead = (size_t)s->reset * 2u;          /* 前置 + 后置 RESET */
    if (bufsiz <= overhead) return 0;
    return (bufsiz - overhead) / ((size_t)s->spb * 3u);
}

unsigned led_expect_baudr(unsigned req_hz)
{
    unsigned d = (LED_PARENT_HZ + req_hz - 1u) / req_hz;   /* DIV_ROUND_UP */
    if (d < 2u) d = 2u;
    if (d & 1u) d++;                                       /* 只能偶数 */
    return d;
}

static void lut_init(struct led_ctx *c)
{
    const struct led_scheme *s = c->s;
    for (unsigned v = 0; v < 256; v++) {
        unsigned char bits[64];
        unsigned nb = 0;
        for (int i = 7; i >= 0; i--) {                     /* MSB first */
            unsigned hi = ((v >> i) & 1) ? s->p1 : s->p0;
            for (unsigned k = 0; k < s->n; k++)
                bits[nb++] = (k < hi) ? 1 : 0;
        }
        for (unsigned b = 0; b < s->spb; b++) {
            uint8_t acc = 0;
            for (unsigned k = 0; k < 8; k++)
                acc = (uint8_t)((acc << 1) | bits[b * 8 + k]);
            c->lut[v][b] = acc;
        }
    }
}

/* 亮度 + 电流限流, 结果写入 c->scratch (不动调用方的 rgb)
 *
 * 顺序是「先亮度, 再按缩放后的值估电流, 再限流」—— 反过来会把亮度调低的帧
 * 也按满值算电流, 白限一遍。
 */
static void shape(struct led_ctx *c, const uint8_t *rgb, uint8_t bright)
{
    size_t   n3 = c->n_led * 3u;
    uint32_t sum = 0;

    if (bright == 255) {
        memcpy(c->scratch, rgb, n3);
        for (size_t i = 0; i < n3; i++) sum += rgb[i];
    } else {
        for (size_t i = 0; i < n3; i++) {
            uint8_t v = (uint8_t)((rgb[i] * (unsigned)bright) / 255u);
            c->scratch[i] = v;
            sum += v;
        }
    }

    /* 每个满值通道 LED_MA_PER_CH, 按比例线性估算 */
    c->last_est_ma = (unsigned)(sum * LED_MA_PER_CH / 255u);
    c->last_scaled = 0;

    if (c->budget_ma && c->last_est_ma > c->budget_ma) {
        /* 整体等比缩小, 保持色相。用 32 位整数算, 避免浮点 */
        uint32_t num = c->budget_ma, den = c->last_est_ma;
        for (size_t i = 0; i < n3; i++)
            c->scratch[i] = (uint8_t)((c->scratch[i] * num) / den);
        c->last_est_ma = c->budget_ma;
        c->last_scaled = 1;
    }
}

/* 帧结构: [前置 RESET][像素数据][后置 RESET]
 *
 * 前置 RESET 不是冗余。RK3576 的 MOSI 引脚 bias disabled (实测 pinconf-pins),
 * 传输之间浮空而非拉低, 线会飘高; 传输开始的下降沿会被 WS2812B 当成一个杂散
 * '1' 位, 使整条流错位一位 (症状: 发全零第一颗却亮绿; 发纯红看到白)。
 *
 * 连续刷新时也不能省 —— 每次 SPI_IOC_MESSAGE 的固定开销实测 135.9us,
 * 那就是帧间隔, 引脚在这段时间依旧浮空。10 颗灯时 RESET 占了整帧 66%,
 * 看着浪费, 但省下的 462 字节换来的是错位一位。根治办法是数据线加 10k 下拉。
 */
static void build_frame_locked(struct led_ctx *c)
{
    const struct led_scheme *s = c->s;
    const uint8_t *rgb = c->scratch;
    size_t o = 0;

    memset(c->frame + o, 0x00, s->reset); o += s->reset;
    for (size_t i = 0; i < c->n_led; i++) {
        const uint8_t ord[3] = { rgb[i*3 + 1],   /* G */
                                 rgb[i*3 + 0],   /* R */
                                 rgb[i*3 + 2] }; /* B */
        for (int ch = 0; ch < 3; ch++) {
            memcpy(c->frame + o, c->lut[ord[ch]], s->spb);
            o += s->spb;
        }
    }
    memset(c->frame + o, 0x00, s->reset); o += s->reset;
    c->frame_len = o;
}

static int spi_setup(int fd, unsigned hz)
{
    uint8_t mode = SPI_MODE_0, bits = 8, lsb = 0;
    if (ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0)
        { perror("SPI_IOC_WR_MODE"); return -1; }
    if (ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0)
        { perror("SPI_IOC_WR_BITS_PER_WORD"); return -1; }
    if (ioctl(fd, SPI_IOC_WR_LSB_FIRST, &lsb) < 0)
        { perror("SPI_IOC_WR_LSB_FIRST"); return -1; }
    if (ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz) < 0)
        { perror("SPI_IOC_WR_MAX_SPEED_HZ"); return -1; }
    return 0;
}

size_t led_build(struct led_ctx *c, const uint8_t *rgb, uint8_t bright)
{
    shape(c, rgb, bright);
    build_frame_locked(c);
    return c->frame_len;
}

int led_prepare(struct led_ctx *c, const char *scheme, size_t n_led, unsigned budget_ma)
{
    memset(c, 0, sizeof *c);
    c->fd = -1;

    c->s = led_scheme_by_name(scheme);
    if (!c->s) { fprintf(stderr, "编码只能是 n3 / n6 / n8, 收到 \"%s\"\n",
                         scheme ? scheme : "(null)"); return -1; }

    size_t cap = led_max_leds(c->s, LED_BUFSIZ_DEF);
    if (n_led == 0 || n_led > cap) {
        fprintf(stderr,
            "灯数 %zu 越界: %s 编码在 bufsiz=%u 下上限 %zu 颗。\n"
            "  换 n3 可到 %zu 颗, 或内核命令行加 spidev.bufsiz=65536\n",
            n_led, c->s->name, LED_BUFSIZ_DEF, cap,
            led_max_leds(led_scheme_by_name("n3"), LED_BUFSIZ_DEF));
        return -1;
    }
    c->n_led     = n_led;
    c->budget_ma = budget_ma;

    lut_init(c);

    size_t frame_cap = (size_t)c->s->reset * 2u + (size_t)c->s->spb * 3u * n_led;
    c->frame   = malloc(frame_cap);
    c->scratch = malloc(n_led * 3u);
    c->fill    = malloc(n_led * 3u);
    if (!c->frame || !c->scratch || !c->fill) {
        fprintf(stderr, "内存不足\n");
        free(c->frame); free(c->scratch); free(c->fill);
        c->frame = c->scratch = c->fill = NULL;
        return -1;
    }

    return 0;
}

int led_open(struct led_ctx *c, const char *dev, const char *scheme,
             size_t n_led, unsigned budget_ma)
{
    if (led_prepare(c, scheme, n_led, budget_ma) < 0) return -1;

    c->fd = open(dev, O_RDWR);
    if (c->fd < 0) {
        /* 最常见的失败就是这里: 节点是 crw------- root root, 非 root 直接 EACCES */
        fprintf(stderr, "open(%s): %s\n", dev, strerror(errno));
        if (errno == EACCES || errno == EPERM)
            fprintf(stderr,
                "  该节点默认 crw------- root root, 只有 root 能开。\n"
                "  开发期: adb root 后跑 ledd。\n"
                "  出厂: vendor ueventd.rc 加一行 \"%s 0660 system system\"\n", dev);
        led_close(c);
        return -1;
    }

    if (spi_setup(c->fd, c->s->hz) < 0) { led_close(c); return -1; }
    return 0;
}

int led_send(struct led_ctx *c, const uint8_t *rgb, uint8_t bright)
{
    struct spi_ioc_transfer tr;

    led_build(c, rgb, bright);

    memset(&tr, 0, sizeof tr);
    tr.tx_buf        = (unsigned long)c->frame;
    tr.len           = (uint32_t)c->frame_len;
    tr.speed_hz      = c->s->hz;
    tr.bits_per_word = 8;

    if (ioctl(c->fd, SPI_IOC_MESSAGE(1), &tr) < 0) {
        if (errno == EMSGSIZE)
            fprintf(stderr,
                "整帧 %zu 字节超过 spidev bufsiz。\n"
                "  查看: cat /sys/module/spidev/parameters/bufsiz\n"
                "  抬高: 内核命令行加 spidev.bufsiz=65536\n"
                "  或换 n3 编码 (9 字节/像素, 约 n8 的 3/8)\n"
                "  切勿拆成两次传输 —— 间隔会被当成 RESET。\n", c->frame_len);
        else
            perror("SPI_IOC_MESSAGE");
        return -1;
    }
    return 0;
}

int led_send_all(struct led_ctx *c, uint8_t r, uint8_t g, uint8_t b, uint8_t bright)
{
    for (size_t i = 0; i < c->n_led; i++) {
        c->fill[i*3 + 0] = r; c->fill[i*3 + 1] = g; c->fill[i*3 + 2] = b;
    }
    return led_send(c, c->fill, bright);
}

int led_off(struct led_ctx *c)
{
    return led_send_all(c, 0, 0, 0, 255);
}

void led_close(struct led_ctx *c)
{
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
    free(c->frame);   c->frame = NULL;
    free(c->scratch); c->scratch = NULL;
    free(c->fill);    c->fill = NULL;
}
