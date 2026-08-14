/* mosi_probe.c — 用万用表在排针上找到某个 spidev 的 MOSI 引脚
 *
 * 原理: 连续背靠背地发送整帧 0xFF（MOSI 几乎一直为高）N 秒,
 *       再连续发送整帧 0x00（MOSI 一直为低）N 秒, 循环。
 *       万用表打直流档在排针上扫, 读数随相位在 ~Vio 和 ~0V 之间摆动的那一针就是 MOSI。
 *
 * 用法: mosi_probe /dev/spidev0.0 [每相位秒数=3] [循环次数=10]
 *
 * 注意: 只设置 SPI 传输参数(mode/bpw/lsb/speed_hz)并驱动 MOSI, 不改动 pinctrl/GPIO/设备树;
 *       相位切换时会打印, 对着读表即可。
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>

#define BUFLEN   4096u          /* spidev 默认 bufsiz 上限 */
#define SPEED_HZ 2750000u       /* -> BAUDR 72 -> 2.750000 MHz, 一帧约 11.9 ms
                                 * 与 ws2812b_rk3576.c 的 n3 落点保持一致。本工具只是
                                 * 拿万用表看直流电平摆动, 速率本身不影响功能。 */

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr,
            "用法: %s <spidev> [每相位秒数=3] [循环次数=10]\n"
            "  万用表直流档扫排针, 读数跟着相位在 ~Vio 和 ~0V 之间摆的那针就是 MOSI\n",
            argv[0]);
        return 2;
    }
    const char *dev = argv[1];
    double phase = (argc > 2) ? atof(argv[2]) : 3.0;
    int    loops = (argc > 3) ? atoi(argv[3]) : 10;
    if (phase < 0.2) phase = 0.2;
    if (loops < 1) loops = 1;

    int fd = open(dev, O_RDWR);
    if (fd < 0) { perror(dev); return 1; }

    uint8_t mode = SPI_MODE_0, bits = 8, lsb = 0;
    uint32_t hz = SPEED_HZ;
    if (ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0)          { perror("WR_MODE");  return 1; }
    if (ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0) { perror("WR_BPW");   return 1; }
    if (ioctl(fd, SPI_IOC_WR_LSB_FIRST, &lsb) < 0)      { perror("WR_LSB");   return 1; }
    if (ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &hz) < 0)    { perror("WR_SPEED"); return 1; }

    uint8_t *hi = malloc(BUFLEN), *lo = calloc(BUFLEN, 1);
    if (!hi || !lo) { fprintf(stderr, "内存不足\n"); return 1; }
    memset(hi, 0xFF, BUFLEN);

    printf("设备 %s   每相位 %.1f 秒   共 %d 轮\n", dev, phase, loops);
    printf("把万用表调直流电压档, 黑笔接 GND, 红笔逐针试探。\n");
    printf("读数在 [高] 相位接近该针的 IO 电压、[低] 相位接近 0V 的那一针 = MOSI\n"
           "本板 SPI1 MOSI = GPIO3_C6/gpio-118 实测为 1.8V IO, 高电平约 1.8V 而非 3.3V\n\n");
    fflush(stdout);

    struct spi_ioc_transfer tr;
    for (int k = 0; k < loops; k++) {
        for (int ph = 0; ph < 2; ph++) {
            const uint8_t *src = ph ? lo : hi;
            printf("第 %d/%d 轮  %s ...\n", k + 1, loops, ph ? "[低 0V]" : "[高 Vio]");
            fflush(stdout);
            double t0 = now_s();
            while (now_s() - t0 < phase) {
                memset(&tr, 0, sizeof tr);
                tr.tx_buf        = (unsigned long)src;
                tr.len           = BUFLEN;
                tr.speed_hz      = SPEED_HZ;
                tr.bits_per_word = 8;
                if (ioctl(fd, SPI_IOC_MESSAGE(1), &tr) < 0) {
                    perror("SPI_IOC_MESSAGE");
                    free(hi); free(lo); close(fd);
                    return 1;
                }
            }
        }
    }
    /* 收尾: 留在低电平, 免得悬着一个高 */
    memset(&tr, 0, sizeof tr);
    tr.tx_buf = (unsigned long)lo;
    tr.len = BUFLEN;
    tr.speed_hz = SPEED_HZ;
    tr.bits_per_word = 8;
    ioctl(fd, SPI_IOC_MESSAGE(1), &tr);

    printf("\n结束。注意: MOSI 实测 bias disabled, 末次传输后引脚浮空(会飘高), 并不保持低;\n"
           "要确定低电平需在数据线上加 10k 下拉到地。空闲电平尚未用示波器实测。\n");
    free(hi); free(lo); close(fd);
    return 0;
}
