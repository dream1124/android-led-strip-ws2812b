/* led_core.h — WS2812B 编码 / 整帧组装 / 电流限流, 可反复调用的版本
 *
 * 编码本身与 ../ws2812b_spi/ws2812b_rk3576.c 完全同源 (同一套 SCHEMES / LUT / 帧结构),
 * 差别只在生命周期: 那个是「发一帧就退出」, 这个是常驻 ——
 * LUT 和整帧缓冲在 open 时一次分配, 之后每帧只做 build + 一次 ioctl。
 * 跑马灯每秒调 30~60 次, 不能反复 malloc / lut_init。
 */
#ifndef LED_CORE_H
#define LED_CORE_H

#include <stdint.h>
#include <stddef.h>

#define LED_PARENT_HZ   198000000u   /* SPI 父时钟, 实测 gpll 1188 / div6 */
#define LED_SPIDEV_DEF  "/dev/spidev1.0"
#define LED_BUFSIZ_DEF  4096u        /* spidev 默认 bufsiz, 只读参数 */

/* 单通道满值电流 ~20 mA, 单颗满白 60 mA
 * (与文档「满白 10 颗约 0.6 A」一致) */
#define LED_MA_PER_CH   20u

struct led_scheme {
    const char *name;
    unsigned    n;       /* 每个 WS2812B 位用几个 SPI bit */
    unsigned    hz;      /* 请求的 speed_hz */
    unsigned    spb;     /* 每个颜色字节展开成几个 SPI 字节 (= n) */
    unsigned    reset;   /* 单侧 RESET 字节数, 按 >=280us 算 */
    unsigned    p0, p1;  /* 0 码 / 1 码 的高电平 SPI bit 数 */
};

struct led_ctx {
    int  fd;
    const struct led_scheme *s;
    size_t   n_led;
    uint8_t *frame;      /* 预分配整帧: [前置RESET][数据][后置RESET] */
    size_t   frame_len;
    uint8_t *scratch;    /* 亮度/限流后的 RGB, n_led*3 */
    uint8_t *fill;       /* led_send_all 铺同色用, n_led*3 (不能借 scratch: shape 读入写出同一块会自污染) */
    uint8_t  lut[256][8];/* 最大 spb = 8 */
    unsigned budget_ma;  /* 0 = 不限流 */
    unsigned last_est_ma;/* 最近一帧的估算电流, 供日志 */
    int      last_scaled;/* 最近一帧是否被限流缩放过 */
};

const struct led_scheme *led_scheme_by_name(const char *name);

/* 该编码在给定 spidev bufsiz 下能带几颗 */
size_t led_max_leds(const struct led_scheme *s, unsigned bufsiz);

/* 驱动实际会落到的 BAUDR (DIV_ROUND_UP 后偶数化) */
unsigned led_expect_baudr(unsigned req_hz);

/* 打开设备并把 SPI 配好。scheme 传 "n3"/"n6"/"n8"; budget_ma 传 0 关限流。
 * 返回 0 成功, <0 失败 (已 perror)。*/
int  led_open(struct led_ctx *c, const char *dev, const char *scheme,
              size_t n_led, unsigned budget_ma);

/* led_open 的前半段: 只建 LUT 和缓冲, 不碰设备。
 * 单独暴露是为了让 core_test.c 能在本机验证编码 —— 不然自检必须有真板。 */
int  led_prepare(struct led_ctx *c, const char *scheme, size_t n_led, unsigned budget_ma);

/* led_send 的前半段: 亮度 -> 限流 -> 通道重排 -> 组装整帧到 c->frame。
 * 返回帧长 (= c->frame_len)。不碰设备。 */
size_t led_build(struct led_ctx *c, const uint8_t *rgb, uint8_t bright);

/* 发一帧。rgb 为 n_led*3 字节的 R,G,B; bright 0..255 全局亮度。
 * 通道重排 (G->R->B) 与限流在内部完成, 不修改调用方的 rgb。*/
int  led_send(struct led_ctx *c, const uint8_t *rgb, uint8_t bright);

/* 整条同色 / 全灭 */
int  led_send_all(struct led_ctx *c, uint8_t r, uint8_t g, uint8_t b, uint8_t bright);
int  led_off(struct led_ctx *c);

void led_close(struct led_ctx *c);

#endif /* LED_CORE_H */
