/* enc_test.c — ws2812b.c 的编码器/帧结构/时序自检 (不需要板子)
 *
 * 与 selftest.c 的分工:
 *   selftest.c  测 WS2812B_SPI.md §5 那份**平台无关**的 N=3 参考实现 (LUT3 + 查表往返)
 *   enc_test.c  测 ws2812b.c 里**本项目实际用的**三种编码: LUT、帧结构、
 *               BAUDR 落点、双规时序余量
 *
 * 编译运行:
 *   cc -Wall -Wextra -O2 -Istub -o enc_test enc_test.c -lm && ./enc_test
 *   (-lm 是因为用了 ceil(); macOS 上 libm 在 libSystem 里可省, Linux 上不可省)
 */
#include "ws2812b.c"
#include <math.h>

/* S2：lut 从文件级 static 挪进了 ws2812b_ctx（见 ws2812b.c 头部注释），
 * 所以自检要自己拿一个 ctx。这里**不经过 ws2812b_open**：那会去 open(dev)，
 * 而本自检的全部意义就是不需要板子。lut_init 只填表，不碰 fd。 */
static ws2812b_ctx tc;
static ws2812b_ctx *const c = &tc;

static int fail = 0;
static void chk(const char *what, int ok) {
    printf("  %-58s %s\n", what, ok ? "OK" : "FAIL");
    if (!ok) fail = 1;
}

static const struct scheme *find(const char *name) {
    for (unsigned i = 0; i < sizeof SCHEMES / sizeof SCHEMES[0]; i++)
        if (!strcmp(SCHEMES[i].name, name)) return &SCHEMES[i];
    return NULL;
}

/* 双规兼容包络 (经典 ∩ V5), 单位 ns */
struct win { double lo, hi; };
static const struct win DUAL[4] = {
    { 250.0, 380.0 },   /* T0H: 经典 250-550 ∩ V5 220-380  */
    { 700.0, 1000.0 },  /* T0L: 经典 700-1000 ∩ V5 580-1000 */
    { 650.0,  950.0 },  /* T1H: 经典 650-950 ∩ V5 580-1000 */
    { 300.0,  600.0 },  /* T1L: 经典 300-600 (V5 手册那行自相矛盾, 见 research §1.1) */
};

/* 返回该方案在实际 SCLK 下的双规最小余量(ns); 负值表示越界 */
static double margin(const struct scheme *s, double *t_out)
{
    unsigned baudr = expect_baudr(s->hz);
    double   sclk  = (double)PARENT_HZ / baudr;
    double   t     = 1e9 / sclk;                       /* 一个 SPI bit 的 ns */
    double   w[4]  = { s->p0 * t, (s->n - s->p0) * t,  /* T0H, T0L */
                       s->p1 * t, (s->n - s->p1) * t };/* T1H, T1L */
    double   m     = 1e9;
    for (int i = 0; i < 4; i++) {
        double a = w[i] - DUAL[i].lo, b = DUAL[i].hi - w[i];
        if (a < m) m = a;
        if (b < m) m = b;
    }
    if (t_out) *t_out = t;
    return m;
}

int main(void)
{
    const struct scheme *n3 = find("n3"), *n6 = find("n6"), *n8 = find("n8");
    if (!n3 || !n6 || !n8) { printf("SCHEMES 表缺项\n"); return 1; }

    printf("[1] BAUDR 落点 (父时钟 %u Hz, DIV_ROUND_UP 后偶数化)\n", PARENT_HZ);
    struct { const struct scheme *s; unsigned baudr; } B[] = {
        { n3, 72 }, { n6, 36 }, { n8, 30 },
    };
    for (int i = 0; i < 3; i++) {
        unsigned got = expect_baudr(B[i].s->hz);
        char msg[96];
        snprintf(msg, sizeof msg, "%s 请求 %u -> BAUDR %u (期望 %u), SCLK %.6f MHz",
                 B[i].s->name, B[i].s->hz, got, B[i].baudr,
                 (double)PARENT_HZ / got / 1e6);
        chk(msg, got == B[i].baudr);
        /* 请求值必须 >= 精确商; 整除时取等即可, 非整除必须 +1 */
        snprintf(msg, sizeof msg, "%s 请求值 >= 198e6/%u 的精确商",
                 B[i].s->name, B[i].baudr);
        chk(msg, (double)B[i].s->hz >= (double)PARENT_HZ / B[i].baudr);
    }

    printf("\n[2] 双规时序余量 (经典 ∩ V5)\n");
    struct { const struct scheme *s; double want; } M[] = {
        { n3, 16.36 }, { n6, 16.36 }, { n8, 53.03 },
    };
    for (int i = 0; i < 3; i++) {
        double t, m = margin(M[i].s, &t);
        char msg[128];
        snprintf(msg, sizeof msg,
                 "%s T0H=%.1f T0L=%.1f T1H=%.1f T1L=%.1f 余量 %.2f ns (期望 %.2f)",
                 M[i].s->name, M[i].s->p0 * t, (M[i].s->n - M[i].s->p0) * t,
                 M[i].s->p1 * t, (M[i].s->n - M[i].s->p1) * t, m, M[i].want);
        chk(msg, m > 0.0 && m > M[i].want - 0.05 && m < M[i].want + 0.05);
    }
    /* n3 与 n6 是同一个波形, n3 只是不再对半细分 —— 这是 n3 优于 n6 的全部理由 */
    {
        double t3, t6, m3 = margin(n3, &t3), m6 = margin(n6, &t6);
        chk("n3 与 n6 双规余量相同 (同波形)", m3 > m6 - 0.01 && m3 < m6 + 0.01);
        chk("n3 与 n6 的 T0H 相同", n3->p0 * t3 > n6->p0 * t6 - 0.01 &&
                                    n3->p0 * t3 < n6->p0 * t6 + 0.01);
        chk("n3 每像素字节数是 n6 的一半", n3->spb * 3u * 2u == n6->spb * 3u);
    }

    printf("\n[3] RESET 长度 (单侧, 按 V5 的 >=280us)\n");
    for (int i = 0; i < 3; i++) {
        const struct scheme *s = B[i].s;
        double   sclk = (double)PARENT_HZ / expect_baudr(s->hz);
        unsigned need = (unsigned)ceil(280e-6 * sclk / 8.0);
        char msg[96];
        snprintf(msg, sizeof msg, "%s reset=%u 字节 (280us @ %.6f MHz 需 %u)",
                 s->name, s->reset, sclk / 1e6, need);
        chk(msg, s->reset == need);
        /* 实际低电平时长必须真的 >= 280us */
        snprintf(msg, sizeof msg, "%s 前置低电平 %.1f us >= 280 us",
                 s->name, s->reset * 8.0 / sclk * 1e6);
        chk(msg, s->reset * 8.0 / sclk * 1e6 >= 280.0);
    }

    printf("\n[4] LUT 展开 (MSB first)\n");
    lut_init(c, n8);
    chk("n8 0x00 -> 8 个 0xC0", c->lut[0x00][0] == 0xC0 && c->lut[0x00][7] == 0xC0);
    chk("n8 0xFF -> 8 个 0xF8", c->lut[0xFF][0] == 0xF8 && c->lut[0xFF][7] == 0xF8);
    {   /* 0xA6 = 1010 0110 */
        const uint8_t exp[8] = { 0xF8,0xC0,0xF8,0xC0, 0xC0,0xF8,0xF8,0xC0 };
        int ok = memcmp(c->lut[0xA6], exp, 8) == 0;
        chk("n8 0xA6 -> F8 C0 F8 C0 C0 F8 F8 C0", ok);
        if (!ok) { printf("    实际:"); for (int i=0;i<8;i++) printf(" %02X", c->lut[0xA6][i]); printf("\n"); }
    }
    lut_init(c, n3);
    chk("n3 0x00 -> 92 49 24 (与板商 docx 逐字节一致)",
        c->lut[0x00][0]==0x92 && c->lut[0x00][1]==0x49 && c->lut[0x00][2]==0x24);
    chk("n3 0xFF -> DB 6D B6 (与板商 docx 逐字节一致)",
        c->lut[0xFF][0]==0xDB && c->lut[0xFF][1]==0x6D && c->lut[0xFF][2]==0xB6);
    chk("n3 0xA6 -> D3 49 B4",
        c->lut[0xA6][0]==0xD3 && c->lut[0xA6][1]==0x49 && c->lut[0xA6][2]==0xB4);
    lut_init(c, n6);
    chk("n6 0x00 -> C3 0C 30 C3 0C 30",
        c->lut[0x00][0]==0xC3 && c->lut[0x00][1]==0x0C && c->lut[0x00][2]==0x30 &&
        c->lut[0x00][3]==0xC3 && c->lut[0x00][4]==0x0C && c->lut[0x00][5]==0x30);
    chk("n6 0xFF -> F3 CF 3C F3 CF 3C",
        c->lut[0xFF][0]==0xF3 && c->lut[0xFF][1]==0xCF && c->lut[0xFF][2]==0x3C &&
        c->lut[0xFF][3]==0xF3 && c->lut[0xFF][4]==0xCF && c->lut[0xFF][5]==0x3C);

    printf("\n[5] 帧结构 [前置RESET][数据][后置RESET]\n");
    /* 像素0 纯红 R=0xFF, 像素1 纯蓝 B=0xFF */
    const uint8_t rgb[6] = { 0xFF,0x00,0x00,  0x00,0x00,0xFF };
    for (int i = 0; i < 3; i++) {
        const struct scheme *s = B[i].s;
        size_t   want = (size_t)s->reset*2u + (size_t)s->spb*3u*2u;
        uint8_t *buf  = malloc(want + 8);
        if (!buf) { printf("内存不足\n"); return 1; }
        lut_init(c, s);
        size_t n = build_frame(c, rgb, 2, buf);
        char msg[112];
        snprintf(msg, sizeof msg, "%s 2 像素整帧 = %u*2 + %u*6 = %zu 字节",
                 s->name, s->reset, s->spb, want);
        chk(msg, n == want);

        int pre = 1, post = 1;
        for (unsigned k = 0; k < s->reset; k++) if (buf[k]) pre = 0;
        for (size_t k = n - s->reset; k < n; k++) if (buf[k]) post = 0;
        snprintf(msg, sizeof msg, "%s 前置 %u 字节全 0x00 (缺它会错位一位)", s->name, s->reset);
        chk(msg, pre);
        snprintf(msg, sizeof msg, "%s 后置 %u 字节全 0x00", s->name, s->reset);
        chk(msg, post);

        /* 通道顺序 G->R->B: 像素0 是纯红, 故 G 段=0x00 的码, R 段=0xFF 的码 */
        lut_init(c, s);
        const uint8_t *px0 = buf + s->reset;
        snprintf(msg, sizeof msg, "%s 像素0 通道顺序 G->R->B (G 段 = 0x00 的码)", s->name);
        chk(msg, memcmp(px0, c->lut[0x00], s->spb) == 0);
        snprintf(msg, sizeof msg, "%s 像素0 R 段 = 0xFF 的码", s->name);
        chk(msg, memcmp(px0 + s->spb, c->lut[0xFF], s->spb) == 0);
        snprintf(msg, sizeof msg, "%s 像素0 B 段 = 0x00 的码", s->name);
        chk(msg, memcmp(px0 + 2u*s->spb, c->lut[0x00], s->spb) == 0);
        /* 像素1 是纯蓝 */
        const uint8_t *px1 = px0 + 3u*s->spb;
        snprintf(msg, sizeof msg, "%s 像素1 B 段 = 0xFF 的码", s->name);
        chk(msg, memcmp(px1 + 2u*s->spb, c->lut[0xFF], s->spb) == 0);
        free(buf);
    }

    printf("\n[6] spidev bufsiz 4096 下的灯数上限\n");
    struct { const struct scheme *s; unsigned lim; } L[] = {
        { n3, 433 }, { n6, 206 }, { n8, 151 },
    };
    for (int i = 0; i < 3; i++) {
        const struct scheme *s = L[i].s;
        unsigned lim = (4096u - 2u*s->reset) / (s->spb * 3u);
        char msg[96];
        snprintf(msg, sizeof msg, "%s (4096 - 2*%u) / %u = %u 颗 (期望 %u)",
                 s->name, s->reset, s->spb*3u, lim, L[i].lim);
        chk(msg, lim == L[i].lim);
    }

    printf("\n%s\n", fail ? "有断言失败" : "全部通过");
    return fail;
}
