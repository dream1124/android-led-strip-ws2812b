/* spi_probe.c — 测量 RK3576 SPI 的真实行为
 *   ① 扫描 speed_hz, 用有效吞吐反推实际 SCLK, 验证 BAUDR 偶数量化
 *   ② 对比 8 位字 vs 16 位字, 判定字间是否插入空闲周期
 * 数据全 0x00 -> 传输期间 MOSI 为低。但该引脚 bias disabled(实测), 传输之间浮空飘高,
 * 传输起始的下降沿会被 WS2812B 当成杂散 '1' 位 —— 实测发全零帧会点亮第一颗为绿。
 * 因此探测前建议先断开灯带。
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
#include <math.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>

#define PARENT_HZ 198000000.0

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

/* 驱动的取整: BAUDR = DIV_ROUND_UP(parent, req), 奇数则 +1 */
static unsigned expect_baudr(unsigned req)
{
    unsigned d = (unsigned)((PARENT_HZ + req - 1) / req);
    if (d < 2) d = 2;
    if (d & 1) d++;
    return d;
}

static int xfer_n(int fd, const uint8_t *buf, size_t len, uint32_t hz,
                  uint8_t bpw, int reps, double *out_per_xfer)
{
    struct spi_ioc_transfer tr;
    double t0, t1;
    memset(&tr, 0, sizeof tr);
    tr.tx_buf        = (unsigned long)buf;
    tr.len           = (uint32_t)len;
    tr.speed_hz      = hz;
    tr.bits_per_word = bpw;

    /* 预热一次 */
    if (ioctl(fd, SPI_IOC_MESSAGE(1), &tr) < 0) return -1;

    t0 = now_s();
    for (int i = 0; i < reps; i++)
        if (ioctl(fd, SPI_IOC_MESSAGE(1), &tr) < 0) return -1;
    t1 = now_s();
    *out_per_xfer = (t1 - t0) / reps;
    return 0;
}

int main(int argc, char **argv)
{
    const char *dev = (argc > 1) ? argv[1] : "/dev/spidev1.0";
    int fd = open(dev, O_RDWR);
    if (fd < 0) { perror(dev); return 1; }

    /* 先设一次基本参数 */
    uint8_t mode = SPI_MODE_0, lsb = 0, bits = 8;
    if (ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0)          { perror("WR_MODE"); return 1; }
    if (ioctl(fd, SPI_IOC_WR_LSB_FIRST, &lsb) < 0)      { perror("WR_LSB"); return 1; }
    if (ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0) { perror("WR_BPW"); return 1; }

    const size_t BIG = 4096, SMALL = 512;
    uint8_t *b = calloc(BIG, 1);
    if (!b) { fprintf(stderr, "oom\n"); return 1; }

    printf("设备 %s   父时钟实测 %.0f Hz (gpll 1188MHz / clk_gpll_div6)\n\n", dev, PARENT_HZ);

    /* ---------- ① speed_hz 扫描 ---------- */
    printf("① BAUDR 量化验证 (bpw=8, 用 4096B/512B 两点消去固定开销)\n");
    printf("   注: 字间空隙由②判定(实测已排除); 高频处的亏空是未解释的残余项, 不影响波形\n");
    printf("%-10s %-8s %-12s %-12s %-10s %s\n",
           "请求Hz", "预期BAUDR", "预期SCLK", "实测有效", "比值", "判定");
    const unsigned reqs[] = { 2414634, 2750000, 3193548, 4950000, 6600000,
                              8000000, 12000000, 19800000, 24000000 };
    for (unsigned i = 0; i < sizeof reqs / sizeof reqs[0]; i++) {
        unsigned req = reqs[i];
        double tb, ts;
        int reps = 300;
        if (xfer_n(fd, b, BIG,   req, 8, reps, &tb) < 0) { perror("xfer big"); break; }
        if (xfer_n(fd, b, SMALL, req, 8, reps, &ts) < 0) { perror("xfer small"); break; }
        double per_byte = (tb - ts) / (double)(BIG - SMALL);
        double eff = 8.0 / per_byte;                     /* bit/s */
        unsigned bd = expect_baudr(req);
        double nom = PARENT_HZ / bd;
        printf("%-10u %-8u %-12.4f %-12.4f %-10.3f %s\n",
               req, bd, nom / 1e6, eff / 1e6, eff / nom,
               (eff / nom > 0.95) ? "接近标称" : "低于标称(残余亏空)");
    }

    /* ---------- ② 8 位字 vs 16 位字 ---------- */
    printf("\n② 字间空隙判定: 同一 speed_hz 下比较 bpw=8 与 bpw=16\n");
    printf("   若字间有 g 个空闲周期, 8位字每字节开销是16位字的2倍, 吞吐应明显上升\n");
    printf("%-10s %-14s %-14s %s\n", "请求Hz", "bpw=8 有效", "bpw=16 有效", "16/8 比值");
    const unsigned reqs2[] = { 2414634, 6600000, 19800000 };
    for (unsigned i = 0; i < sizeof reqs2 / sizeof reqs2[0]; i++) {
        unsigned req = reqs2[i];
        double e[2];
        for (int k = 0; k < 2; k++) {
            uint8_t bpw = k ? 16 : 8;
            double tb, ts;
            if (xfer_n(fd, b, BIG, req, bpw, 300, &tb) < 0) { e[k] = NAN; continue; }
            if (xfer_n(fd, b, SMALL, req, bpw, 300, &ts) < 0) { e[k] = NAN; continue; }
            e[k] = 8.0 / ((tb - ts) / (double)(BIG - SMALL));
        }
        printf("%-10u %-14.4f %-14.4f %.4f\n", req, e[0] / 1e6, e[1] / 1e6, e[1] / e[0]);
    }

    /* ---------- ③ 固定开销 ---------- */
    printf("\n③ 每次传输固定开销 (speed_hz=6600000, bpw=8)\n");
    {
        double tb, ts;
        if (xfer_n(fd, b, BIG, 6600000, 8, 500, &tb) == 0 &&
            xfer_n(fd, b, SMALL, 6600000, 8, 500, &ts) == 0) {
            double per_byte = (tb - ts) / (double)(BIG - SMALL);
            double ovh = tb - per_byte * BIG;
            printf("   每字节 %.1f ns, 固定开销 %.1f us\n", per_byte * 1e9, ovh * 1e6);
            printf("   4096B 单次传输 %.3f ms\n", tb * 1e3);
        }
    }

    free(b);
    close(fd);
    return 0;
}
