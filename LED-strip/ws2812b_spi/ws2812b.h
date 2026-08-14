/* ws2812b.h · WS2812B over spidev 的编码层公共接口
 * 正本规格：Implementation plan/07-实现规格.md §3.1（本文件与该节逐行一致）。
 * 实现见 ws2812b.c，命令行工具见 ws2812b_rk3576.c。
 */
#ifndef WS2812B_H
#define WS2812B_H
#include <stddef.h>
#include <stdint.h>

typedef struct ws2812b_ctx ws2812b_ctx;

/* enc: "n3" | "n6" | "n8"。max_led 用于预分配帧缓冲。
 * 内部完成：LUT 建表、open、SPI_IOC_WR_{MODE,BITS_PER_WORD,LSB_FIRST,MAX_SPEED_HZ}。
 * 失败返回 NULL（已 perror）。 */
ws2812b_ctx *ws2812b_open(const char *dev, const char *enc, size_t max_led);

/* rgb 长度必须是 n_led*3，顺序 R,G,B —— G→R→B 换序在内部做，调用方不管。
 * 组帧 [前置RESET][数据][后置RESET] 并一次 ioctl 送完。成功 0，失败 -1。 */
int ws2812b_show(ws2812b_ctx *c, const uint8_t *rgb, size_t n_led);

/* 整帧字节数（含两段 RESET）。ledd 启动时用它对比 bufsiz，超了立刻报错退出。 */
size_t ws2812b_frame_bytes(const ws2812b_ctx *c, size_t n_led);

/* 实际 SCLK 与编码名，给 QUERY 应答和启动日志用。 */
const char *ws2812b_enc_name(const ws2812b_ctx *c);
double      ws2812b_sclk_hz(const ws2812b_ctx *c);

void ws2812b_close(ws2812b_ctx *c);
#endif
