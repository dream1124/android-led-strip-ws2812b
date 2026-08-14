/* ws2812b.c — WS2812B over spidev 的编码层实现（RK3576 / Android 14）
 *
 * S2 · 2026-08-10：本文件是从 ws2812b_rk3576.c 里**原样搬出来**的编码层。
 * `SCHEMES` 表、`lut_init`、`build_frame`、`expect_baudr`、`spi_setup`、`spi_send`
 * 逐行照搬，**时序参数一个都没改**（06 §2 那 8 条 SPI 时序红线是踩坑踩出来的）。
 *
 * 唯一的结构性改动：`lut` 从文件级 `static uint8_t lut[256][8]` 挪进了
 * `struct ws2812b_ctx`。理由：ledd 要能同时持有多个编码上下文，文件级 static
 * 意味着第二次 lut_init 会把第一次的表冲掉 —— 单进程单灯带时看不出来，
 * 加第二条灯带那天会变成一个「颜色偶尔错乱」的幽灵 bug。
 * 代价是 enc_test.c 里 15 处 `lut[x][y]` 要改成 `c->lut[x][y]`。
 * 见 ../DECISIONS.md「S2-1」与 09 施工日志同日条目。
 *
 * 三种编码可选（父时钟 198 MHz 实测, BAUDR 只能偶数, 驱动向上取整）:
 *   n3  每位 3 SPI bit, 0->100 / 1->110, 请求 2750000 -> BAUDR 72 -> 2.750000 MHz
 *       9 字节/像素。与板商 pwm-spi-customer-guide 的编码字节一致 (92 49 24 / DB 6D B6)。
 *       T0H=363.6ns, 双规余量 16.4ns —— 波形与 n6 逐项相同, 内存只要一半。
 *       (旧版曾用请求 2414635 -> BAUDR 82 -> 2.414634 MHz, T0H=414ns 超 V5 的 380ns
 *        上限、仅 pre-V5 可用。越界是那个落点的属性, 不是 N=3 的, 故已改用 BAUDR 72。)
 *   n6  每位 6 SPI bit, 请求 5500000 -> BAUDR 36 -> 5.500000 MHz
 *       18 字节/像素, T0H=363.6ns, 双规余量 16.4ns。与 n3 波形相同但费一倍内存。
 *   n8  每位 8 SPI bit, 0->0xC0 / 1->0xF8, 请求 6600000 -> BAUDR 30 -> 6.600000 MHz
 *       24 字节/像素。经典与 V5 双规兼容, 最小余量 53ns。不确定器件版本时用这个。
 *
 * 整帧一次 ioctl 送出。帧结构 [前置RESET][数据][后置RESET]，见 build_frame 注释。
 */
#define _GNU_SOURCE
#include "ws2812b.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>

#define PARENT_HZ   198000000u

struct scheme {
    const char *name;
    unsigned    n;          /* 每个 WS2812B 位用几个 SPI bit */
    unsigned    hz;         /* 请求的 speed_hz */
    unsigned    spb;        /* 每个颜色字节展开成几个 SPI 字节 = n */
    unsigned    reset;      /* 单侧 RESET 字节数(帧首帧尾各一份), 按 >=280us 算 */
    unsigned    p0, p1;     /* 0 码 / 1 码 的高电平 SPI bit 数 */
};

static const struct scheme SCHEMES[] = {
    /* name  n  请求Hz     spb reset p0 p1   -> BAUDR / SCLK / T0H
       n3    3  2750000    3    97   1  2      72 / 2.750000M / 363.6ns  双规 16.4ns, 最省内存
       n6    6  5500000    6   193   2  4      36 / 5.500000M / 363.6ns  与 n3 同波形, 双倍内存
       n8    8  6600000    8   231   2  5      30 / 6.600000M / 303.0ns  双规余量最好
       三个请求值都整除 198e6 (198e6/72=2750000, /36=5500000, /30=6600000),
       不受 DIV_ROUND_UP 取整陷阱影响。 */
    { "n3", 3, 2750000u, 3,  97u, 1, 2 },
    { "n6", 6, 5500000u, 6, 193u, 2, 4 },
    { "n8", 8, 6600000u, 8, 231u, 2, 5 },
};

struct ws2812b_ctx {
    int                  fd;
    const struct scheme *s;
    size_t               max_led;   /* open 时预分配的灯数上限 */
    uint8_t             *buf;       /* 整帧缓冲, 容量 frame_bytes(max_led) */
    size_t               cap;
    /* 展开表: 一个颜色字节 -> spb 个 SPI 字节。
     * 原来是文件级 static，S2 挪进 ctx —— 见文件头注释。 */
    uint8_t              lut[256][8];   /* 最大 spb = 8 */
};

static const struct scheme *scheme_find(const char *name)
{
    for (unsigned i = 0; i < sizeof SCHEMES / sizeof SCHEMES[0]; i++)
        if (!strcmp(name, SCHEMES[i].name)) return &SCHEMES[i];
    return NULL;
}

static void lut_init(ws2812b_ctx *c, const struct scheme *s)
{
    c->s = s;
    for (unsigned v = 0; v < 256; v++) {
        unsigned char bits[64];
        unsigned nb = 0;
        for (int i = 7; i >= 0; i--) {                 /* MSB first */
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

/* 帧结构: [前置 RESET][像素数据][后置 RESET]
 *
 * 前置 RESET 不是冗余。RK3576 的 MOSI 引脚 bias disabled(实测 pinconf-pins),
 * 传输之间浮空而非拉低, 线会飘高; 传输开始时的下降沿会被 WS2812B 当成一个
 * 杂散 '1' 位, 使整条流错位一位(症状: 发全零第一颗却亮绿; 发纯红看到白)。
 * 帧首先给一段 >=280us 的低电平, 灯带据此复位计数器并丢弃杂散位, 之后对齐。
 * 根治办法是在数据线上加 10k 下拉到地。
 */
static size_t build_frame(const ws2812b_ctx *c, const uint8_t *rgb,
                          size_t n_led, uint8_t *buf)
{
    const struct scheme *s = c->s;
    size_t o = 0;
    memset(buf + o, 0x00, s->reset); o += s->reset;
    for (size_t i = 0; i < n_led; i++) {
        const uint8_t ord[3] = { rgb[i*3 + 1],   /* G */
                                 rgb[i*3 + 0],   /* R */
                                 rgb[i*3 + 2] }; /* B */
        for (int ch = 0; ch < 3; ch++) {
            memcpy(buf + o, c->lut[ord[ch]], s->spb);
            o += s->spb;
        }
    }
    memset(buf + o, 0x00, s->reset); o += s->reset;
    return o;
}

static unsigned expect_baudr(unsigned req)
{
    unsigned d = (PARENT_HZ + req - 1u) / req;
    if (d < 2u) d = 2u;
    if (d & 1u) d++;
    return d;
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

static int spi_send(int fd, const uint8_t *buf, size_t len, unsigned hz)
{
    struct spi_ioc_transfer tr;
    memset(&tr, 0, sizeof tr);
    tr.tx_buf        = (unsigned long)buf;
    tr.len           = (uint32_t)len;
    tr.speed_hz      = hz;
    tr.bits_per_word = 8;
    if (ioctl(fd, SPI_IOC_MESSAGE(1), &tr) < 0) {
        if (errno == EMSGSIZE) {
            fprintf(stderr,
                "整帧 %zu 字节超过 spidev bufsiz。\n"
                "  查看: cat /sys/module/spidev/parameters/bufsiz\n"
                "  抬高: 内核命令行加 spidev.bufsiz=65536\n"
                "  或换用 n3 编码 (9 字节/像素, 约为 n8 的 3/8)\n"
                "  切勿拆成两次传输 —— 间隔会被当成 RESET。\n", len);
        } else {
            perror("SPI_IOC_MESSAGE");
        }
        return -1;
    }
    return 0;
}

/* ---- 公共接口（07 §3.1）------------------------------------------------ */

ws2812b_ctx *ws2812b_open(const char *dev, const char *enc, size_t max_led)
{
    const struct scheme *s = scheme_find(enc);
    if (!s) {
        fprintf(stderr, "编码只能是 n3 / n6 / n8（收到 \"%s\"）\n", enc ? enc : "(null)");
        return NULL;
    }

    ws2812b_ctx *c = calloc(1, sizeof *c);
    if (!c) { perror("calloc"); return NULL; }

    lut_init(c, s);
    c->max_led = max_led;
    c->cap     = (size_t)s->reset * 2u + (size_t)s->spb * 3u * max_led;
    c->buf     = malloc(c->cap);
    if (!c->buf) { perror("malloc"); free(c); return NULL; }

    c->fd = open(dev, O_RDWR);
    if (c->fd < 0) { perror(dev); free(c->buf); free(c); return NULL; }

    if (spi_setup(c->fd, s->hz) < 0) {
        close(c->fd); free(c->buf); free(c);
        return NULL;
    }
    return c;
}

int ws2812b_show(ws2812b_ctx *c, const uint8_t *rgb, size_t n_led)
{
    if (!c || !rgb) return -1;
    if (n_led > c->max_led) {
        fprintf(stderr, "ws2812b_show: %zu 颗超过 open 时预分配的 %zu 颗\n",
                n_led, c->max_led);
        return -1;
    }
    size_t len = build_frame(c, rgb, n_led, c->buf);
    return spi_send(c->fd, c->buf, len, c->s->hz);
}

size_t ws2812b_frame_bytes(const ws2812b_ctx *c, size_t n_led)
{
    if (!c) return 0;
    return (size_t)c->s->reset * 2u + (size_t)c->s->spb * 3u * n_led;
}

const char *ws2812b_enc_name(const ws2812b_ctx *c)
{
    return c ? c->s->name : "";
}

double ws2812b_sclk_hz(const ws2812b_ctx *c)
{
    if (!c) return 0.0;
    return (double)PARENT_HZ / expect_baudr(c->s->hz);
}

void ws2812b_close(ws2812b_ctx *c)
{
    if (!c) return;
    if (c->fd >= 0) close(c->fd);
    free(c->buf);
    free(c);
}
