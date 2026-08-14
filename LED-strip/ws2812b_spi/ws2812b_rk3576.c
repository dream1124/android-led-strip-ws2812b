/* ws2812b_rk3576.c — WS2812B 命令行工具（RK3576 / Android 14，经 spidev）
 *
 * S2 · 2026-08-10：编码层已搬进 ws2812b.c / ws2812b.h，本文件只剩命令行外壳。
 * `SCHEMES` 表、`lut_init`、`build_frame`、`spi_setup`、`spi_send` 都在 ws2812b.c，
 * **时序参数一个都没改**。三种编码的说明也搬到了 ws2812b.c 头部。
 *
 * `pat` 图案行为是上板回归基准（1红 2绿 3蓝 4白，其余灭），S12 靠人眼验它 ——
 * **改本文件时不要动 pat 的颜色和顺序**。
 *
 * 编译：
 *   主机语法检查   cc -std=c11 -Wall -Wextra -Istub -o /tmp/rk ws2812b_rk3576.c ws2812b.c
 *   上板（交叉）   见 build_ledd.sh
 */
#define _GNU_SOURCE
#include "ws2812b.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static void usage(const char *p)
{
    fprintf(stderr,
        "用法: %s <spidev> <灯数> <n3|n6|n8> [R G B | pat]\n"
        "  n3   9 字节/像素  2.750000 MHz  双规余量 16.4ns  最省内存 (编码字节与板商一致)\n"
        "  n6  18 字节/像素  5.500000 MHz  双规余量 16.4ns  与 n3 同波形, 内存翻倍\n"
        "  n8  24 字节/像素  6.600000 MHz  双规余量 53.0ns  <-- 余量最大, 推荐\n"
        "pat = 诊断图案: 1红 2绿 3蓝 4白, 其余灭\n"
        "例: %s /dev/spidev1.0 10 n8 pat   (本板灯带在 SPI1, MOSI = GPIO3_C6/gpio-118, 共 10 颗)\n", p, p);
}

int main(int argc, char **argv)
{
    if (argc < 4) { usage(argv[0]); return 2; }
    const char *dev = argv[1];
    long n = strtol(argv[2], NULL, 10);
    if (n <= 0 || n > 100000) { fprintf(stderr, "灯数非法\n"); return 2; }
    size_t n_led = (size_t)n;
    const char *enc = argv[3];
    if (strcmp(enc, "n3") && strcmp(enc, "n6") && strcmp(enc, "n8")) {
        fprintf(stderr, "编码只能是 n3 / n6 / n8\n"); usage(argv[0]); return 2;
    }

    int pattern = (argc >= 5 && !strcmp(argv[4], "pat"));
    uint8_t r = 8, g = 0, b = 0;
    if (!pattern && argc >= 7) {
        r = (uint8_t)strtol(argv[4], NULL, 0);
        g = (uint8_t)strtol(argv[5], NULL, 0);
        b = (uint8_t)strtol(argv[6], NULL, 0);
    }

    uint8_t *rgb = malloc(n_led * 3);
    if (!rgb) { fprintf(stderr, "内存不足\n"); return 1; }

    if (pattern) {
        /* 自识别诊断图案: 1红 2绿 3蓝 4白, 其余灭 —— S12 的上板回归基准，别改 */
        static const uint8_t P[4][3] = {
            {255,0,0}, {0,255,0}, {0,0,255}, {64,64,64}
        };
        memset(rgb, 0, n_led * 3);
        for (size_t i = 0; i < n_led && i < 4; i++) {
            rgb[i*3+0] = P[i][0]; rgb[i*3+1] = P[i][1]; rgb[i*3+2] = P[i][2];
        }
        printf("图案: 第1颗红 第2颗绿 第3颗蓝 第4颗白, 其余灭\n");
    } else {
        for (size_t i = 0; i < n_led; i++) {
            rgb[i*3 + 0] = r; rgb[i*3 + 1] = g; rgb[i*3 + 2] = b;
        }
    }

    ws2812b_ctx *c = ws2812b_open(dev, enc, n_led);
    if (!c) { free(rgb); return 1; }

    printf("编码 %s: 实际 SCLK %.6f MHz\n",
           ws2812b_enc_name(c), ws2812b_sclk_hz(c) / 1e6);
    printf("整帧 %zu 字节 (含前后两段 RESET)\n", ws2812b_frame_bytes(c, n_led));

    int rc = (ws2812b_show(c, rgb, n_led) == 0) ? 0 : 1;

    ws2812b_close(c);
    free(rgb);
    return rc;
}
