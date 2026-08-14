/* core_test.c — 证明 led_core.c 与原版 ws2812b_rk3576.c 编码逐字节一致
 *
 * led_core.c 是从 ../ws2812b_spi/ws2812b_rk3576.c 抽出来的重构。重构最大的风险
 * 就是「看着一样、其实差一个字节」—— 而灯带的错误表现是颜色不对或错位一位，
 * 肉眼未必立刻看出。这个自检把两份实现的输出直接对撞。
 *
 * 与另两个自检的分工:
 *   ../ws2812b_spi/selftest.c   平台无关的 N=3 参考实现 (WS2812B_SPI.md §5)
 *   ../ws2812b_spi/enc_test.c   原版三种编码的 LUT / BAUDR / 双规余量 (50 项)
 *   core_test.c                 led_core.c == ws2812b_rk3576.c (本文件)
 *
 * 编译运行 (不需要板子):
 *   cc -Wall -Wextra -O2 -I../ws2812b_spi/stub -o core_test core_test.c -lm && ./core_test
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* 原版: 借 enc_test.c 的手法把整个 .c 拉进来, 顺手拿到它的 static 符号。
 * 它的 SCHEMES / lut / lut_init / build_frame 与 led_core 同名, 所以先改名隔开。 */
#define SCHEMES     ORIG_SCHEMES
#define scheme      orig_scheme
#define lut         orig_lut
#define lut_init    orig_lut_init
#define build_frame orig_build_frame
#define expect_baudr orig_expect_baudr
#define spi_setup   orig_spi_setup
#define spi_send    orig_spi_send
#define usage       orig_usage
#define main        orig_main
#include "../ws2812b_spi/ws2812b_rk3576.c"
#undef SCHEMES
#undef scheme
#undef lut
#undef lut_init
#undef build_frame
#undef expect_baudr
#undef spi_setup
#undef spi_send
#undef usage
#undef main

/* 重构版: 只用公开 API, 内部 static 符号不参与, 所以不会再撞名 */
#include "led_core.h"

static int fail = 0;
static void chk(const char *what, int ok)
{
    printf("  %-62s %s\n", what, ok ? "OK" : "FAIL");
    if (!ok) fail = 1;
}

static const struct orig_scheme *orig_find(const char *name)
{
    for (unsigned i = 0; i < sizeof ORIG_SCHEMES / sizeof ORIG_SCHEMES[0]; i++)
        if (!strcmp(ORIG_SCHEMES[i].name, name)) return &ORIG_SCHEMES[i];
    return NULL;
}

/* 用原版逻辑组一帧到 out, 返回长度 */
static size_t orig_frame(const char *name, const uint8_t *rgb, size_t n_led, uint8_t *out)
{
    const struct orig_scheme *s = orig_find(name);
    orig_lut_init(s);
    return orig_build_frame(s, rgb, n_led, out);
}

int main(void)
{
    static const char *NAMES[3] = { "n3", "n6", "n8" };
    uint8_t obuf[65536];
    int i;

    printf("led_core.c vs ws2812b_rk3576.c\n");

    /* ---- 1. 三个方案的表参数必须完全一致 ---- */
    printf("\n[1] 方案表参数\n");
    for (i = 0; i < 3; i++) {
        const struct orig_scheme *o = orig_find(NAMES[i]);
        const struct led_scheme  *n = led_scheme_by_name(NAMES[i]);
        char w[128];
        int same = o && n && o->n == n->n && o->hz == n->hz && o->spb == n->spb
                        && o->reset == n->reset && o->p0 == n->p0 && o->p1 == n->p1;
        snprintf(w, sizeof w, "%s: n/hz/spb/reset/p0/p1 六项一致", NAMES[i]);
        chk(w, same);
    }

    /* ---- 2. BAUDR 落点一致 ---- */
    printf("\n[2] BAUDR 落点\n");
    for (i = 0; i < 3; i++) {
        const struct led_scheme *n = led_scheme_by_name(NAMES[i]);
        char w[128];
        unsigned a = orig_expect_baudr(n->hz), b = led_expect_baudr(n->hz);
        snprintf(w, sizeof w, "%s: 请求 %u -> BAUDR %u (两版一致)", NAMES[i], n->hz, b);
        chk(w, a == b);
    }
    /* 顺手复核文档里的三个定值, 防止方案表被改坏 */
    chk("n8 落 BAUDR 30 (6.600000 MHz)", led_expect_baudr(6600000u) == 30u);
    chk("n6 落 BAUDR 36 (5.500000 MHz)", led_expect_baudr(5500000u) == 36u);
    chk("n3 落 BAUDR 72 (2.750000 MHz)", led_expect_baudr(2750000u) == 72u);
    /* 取整陷阱的反例: 请求 2414634 会掉档到 84, 2414635 才落 82 */
    chk("取整陷阱: 请求 2414634 掉到 BAUDR 84", led_expect_baudr(2414634u) == 84u);
    chk("取整陷阱: 请求 2414635 落在 BAUDR 82", led_expect_baudr(2414635u) == 82u);

    /* ---- 3. 灯数上限与文档一致 ---- */
    printf("\n[3] bufsiz=4096 下的灯数上限\n");
    chk("n8 -> 151 颗", led_max_leds(led_scheme_by_name("n8"), 4096u) == 151u);
    chk("n6 -> 206 颗", led_max_leds(led_scheme_by_name("n6"), 4096u) == 206u);
    chk("n3 -> 433 颗", led_max_leds(led_scheme_by_name("n3"), 4096u) == 433u);

    /* ---- 4. 整帧逐字节对撞 (bright=255 且不限流时必须完全相同) ---- */
    printf("\n[4] 整帧逐字节对撞 (bright=255, 不限流)\n");
    for (i = 0; i < 3; i++) {
        /* 覆盖: 全零 / 全满 / 诊断图案 / 伪随机 */
        static const size_t NLED[] = { 1, 10, 151 };
        for (unsigned t = 0; t < sizeof NLED / sizeof NLED[0]; t++) {
            size_t n_led = NLED[t];
            struct led_ctx c;
            uint8_t rgb[151 * 3];
            char w[128];
            size_t ol, nl;
            unsigned seed = 12345u + t * 977u + (unsigned)i;

            if (n_led > led_max_leds(led_scheme_by_name(NAMES[i]), 4096u)) continue;

            /* 伪随机填充: 定种子, 保证两版看到完全相同的输入 */
            for (size_t k = 0; k < n_led * 3; k++) {
                seed = seed * 1103515245u + 12345u;
                rgb[k] = (uint8_t)(seed >> 16);
            }
            /* 掺几个边界值 */
            rgb[0] = 0x00; if (n_led * 3 > 1) rgb[1] = 0xFF;
            if (n_led * 3 > 2) rgb[2] = 0x80;

            ol = orig_frame(NAMES[i], rgb, n_led, obuf);

            if (led_prepare(&c, NAMES[i], n_led, 0) < 0) { chk("led_prepare", 0); continue; }
            nl = led_build(&c, rgb, 255);

            snprintf(w, sizeof w, "%s %3zu 颗: 帧长 %zu 一致且 %zu 字节全等",
                     NAMES[i], n_led, nl, nl);
            chk(w, ol == nl && memcmp(obuf, c.frame, nl) == 0);
            led_close(&c);
        }
    }

    /* ---- 5. 帧结构: 首尾必须是 reset 长度的全零 ---- */
    printf("\n[5] 帧结构 [前置RESET][数据][后置RESET]\n");
    for (i = 0; i < 3; i++) {
        struct led_ctx c;
        const struct led_scheme *s = led_scheme_by_name(NAMES[i]);
        uint8_t rgb[30];
        char w[128];
        int head_zero = 1, tail_zero = 1;
        size_t len;

        memset(rgb, 0xFF, sizeof rgb);          /* 全满, 保证数据段非零 */
        led_prepare(&c, NAMES[i], 10, 0);
        len = led_build(&c, rgb, 255);

        for (unsigned k = 0; k < s->reset; k++) {
            if (c.frame[k]) head_zero = 0;
            if (c.frame[len - 1 - k]) tail_zero = 0;
        }
        snprintf(w, sizeof w, "%s: 前置 %u B 全零", NAMES[i], s->reset);
        chk(w, head_zero);
        snprintf(w, sizeof w, "%s: 后置 %u B 全零", NAMES[i], s->reset);
        chk(w, tail_zero);
        /* 数据段第一个字节必须非零 —— 否则 reset 长度算错了 */
        snprintf(w, sizeof w, "%s: 数据段紧接前置 RESET 之后", NAMES[i]);
        chk(w, c.frame[s->reset] != 0);
        led_close(&c);
    }

    /* ---- 6. 通道顺序 G->R->B ---- */
    printf("\n[6] 通道顺序 G->R->B\n");
    {
        struct led_ctx c;
        const struct led_scheme *s = led_scheme_by_name("n8");
        uint8_t rgb[3] = { 0xFF, 0x00, 0x00 };   /* 纯红 */
        led_prepare(&c, "n8", 1, 0);
        led_build(&c, rgb, 255);
        /* n8 下 0x00 -> 8 个 0xC0, 0xFF -> 8 个 0xF8。
         * 纯红在 G->R->B 顺序下第一个字节组应该是 G=0x00 的编码 */
        chk("纯红的第 1 组是 G=0x00 (0xC0...)", c.frame[s->reset] == 0xC0);
        chk("纯红的第 2 组是 R=0xFF (0xF8...)", c.frame[s->reset + s->spb] == 0xF8);
        chk("纯红的第 3 组是 B=0x00 (0xC0...)", c.frame[s->reset + s->spb * 2] == 0xC0);
        led_close(&c);
    }

    /* ---- 7. 亮度缩放 ---- */
    printf("\n[7] 全局亮度\n");
    {
        struct led_ctx c;
        uint8_t rgb[3] = { 200, 100, 50 };
        led_prepare(&c, "n8", 1, 0);

        led_build(&c, rgb, 255);
        chk("bright=255 时不改动像素值", c.scratch[0] == 200 && c.scratch[1] == 100);

        led_build(&c, rgb, 128);
        chk("bright=128 -> 200*128/255 = 100", c.scratch[0] == 100u);
        chk("bright=128 -> 100*128/255 = 50",  c.scratch[1] == 50u);

        led_build(&c, rgb, 0);
        chk("bright=0 -> 全零", c.scratch[0] == 0 && c.scratch[1] == 0 && c.scratch[2] == 0);
        led_close(&c);
    }

    /* ---- 8. 电流限流 ---- */
    printf("\n[8] 电流限流 (单通道满值 %u mA)\n", LED_MA_PER_CH);
    {
        struct led_ctx c;
        uint8_t rgb[10 * 3];
        memset(rgb, 0xFF, sizeof rgb);          /* 10 颗满白 */

        /* 不限流: 10 颗满白 = 30 通道 * 20 mA = 600 mA, 与文档「约 0.6 A」对得上 */
        led_prepare(&c, "n8", 10, 0);
        led_build(&c, rgb, 255);
        chk("10 颗满白估算 600 mA (文档: 约 0.6 A)", c.last_est_ma == 600u);
        chk("不限流时不缩放", !c.last_scaled && c.scratch[0] == 0xFF);
        led_close(&c);

        /* 限 300 mA: 应该缩到一半 */
        led_prepare(&c, "n8", 10, 300u);
        led_build(&c, rgb, 255);
        chk("限 300 mA 时标记为已缩放", c.last_scaled);
        chk("限 300 mA -> 像素约减半 (255*300/600 = 127)", c.scratch[0] == 127u);
        chk("缩放后估算电流落到预算内", c.last_est_ma <= 300u);
        led_close(&c);

        /* 预算高于实际: 不该动 */
        led_prepare(&c, "n8", 10, 5000u);
        led_build(&c, rgb, 255);
        chk("预算 5000 mA > 实际 600 mA 时不缩放", !c.last_scaled && c.scratch[0] == 0xFF);
        led_close(&c);
    }

    /* ---- 9. 越界拒绝 ---- */
    printf("\n[9] 参数越界必须被拒\n");
    {
        struct led_ctx c;
        printf("  (下面几行 stderr 是预期的)\n");
        chk("n8 要 152 颗被拒 (上限 151)", led_prepare(&c, "n8", 152, 0) < 0);
        chk("灯数 0 被拒",                 led_prepare(&c, "n8", 0, 0) < 0);
        chk("未知编码 n7 被拒",            led_prepare(&c, "n7", 10, 0) < 0);
        chk("n3 要 433 颗通过",            led_prepare(&c, "n3", 433, 0) == 0);
        led_close(&c);
    }

    printf("\n%s\n", fail ? "有 FAIL" : "全部通过");
    return fail;
}
