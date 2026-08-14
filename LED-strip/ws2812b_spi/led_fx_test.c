/* led_fx_test.c · 效果引擎自检（纯主机，不需要板子）
 *
 * 断言表正本：Implementation plan/07-实现规格.md §6，共 **23** 条。
 *   S3：#1–15、#21–23 共 18 条（渲染层 + 后处理链）
 *   S4：#16–20（两层状态机 / 看门狗）
 * 输出**末两行**（两行都是验收判据，格式一个字节都别改）：
 *   S3SUBSET ok=<n>/18                                  ← verify/S3.sh
 *   SELFTEST led_fx_test PASS <n>/23 FAIL <k> SKIP <m>  ← verify/S4.sh，09「输出约定」
 *   FAIL==0 时退出码 0。
 *
 * ⑤（S4补 · 2026-08-10）**S3SUBSET 那行为什么存在**：S3.sh 和 S4.sh 跑的是同一个
 *    二进制，S4 的交付物就是把 SKIP 5 变成 SKIP 0 —— S3.sh 原来那条
 *    `PASS 18/23 … SKIP 5` 从 S4 翻牌那一刻起永远达不成。现在 S3 量自己的子集，
 *    与 S4 做没做无关。归类在 is_s3_assert() 一处，逐条打印行**不是**判据
 *    （别把它变成判据：它的格式随时会为了可读性调整）。→ ../DECISIONS.md「S4补-1」
 *
 * 编译运行（⚠ 命令行里**没有** led_effects.c —— 本文件 include 它，同 enc_test.c 风格）：
 *   cc -std=c11 -Wall -Wextra -O2 -o /tmp/fx led_fx_test.c -lm && /tmp/fx
 *
 * 写断言时踩到的两个坑，别再踩回去：
 *  ① **COMET 的相位要挑二进制精确点**。`p=0.3` 在 double 里是 0.2999…，`head=p*n`
 *     就成了 2.9999…，「头位那颗」整整错开一格（a 从 1.0 掉到 0.05），#12 会莫名其妙红。
 *     本文件只用 p=0（head=0）和 p=0.5（head=n/2）—— 这两个乘 10 之后仍然精确。
 *  ② **#14 必须显式 pixel_cap=0 / budget_mA=0**。否则每像素上限把满白压到 85，
 *     而 want 是拿 gamma16 算的，均值断言恒假。
 */
#include "led_effects.c"

#include <stdio.h>

#define LED_FX_TEST_TOTAL 23      /* 分母写死总条数：漏写了几条一眼可见（09 输出约定） */
#define LED_FX_S3_SUBSET  18      /* 其中归 S3 的条数：#1–15 + #21–23（#16–20 归 S4） */

static int n_pass, n_fail, n_skip;
static int s3_ok;                 /* S3 子集里判成 OK 的条数 —— verify/S3.sh 的判据 */

/* S4补 · 断言号→步号的归类只在这一处，别在别处再抄一份区间。 */
static int is_s3_assert(int id)
{
    return (id >= 1 && id <= 15) || (id >= 21 && id <= 23);
}

static void chk(int id, const char *what, int ok)
{
    printf("  #%-2d %-4s %s\n", id, ok ? "OK" : "FAIL", what);
    if (ok) n_pass++; else n_fail++;
    if (ok && is_s3_assert(id)) s3_ok++;
}

/* S4 起 23 条全部实现，skip() 已删（留着就是 -Wunused-function）。
 * n_skip 保留：末行格式固定，SKIP 那一格现在恒为 0。 */

static led_engine E, E2, BAK;
static uint8_t A[LED_MAX_LED * 3], B[LED_MAX_LED * 3];

static void setup(led_engine *e, size_t n, led_layout layout, uint16_t cap, uint32_t budget)
{
    led_config cfg = { .n_led = n, .layout = layout, .gamma = 2.2,
                       .budget_mA = budget, .pixel_cap = cap };
    led_engine_init(e, &cfg, 0);
}

static struct led_msg mk(uint8_t fx)
{
    struct led_msg m;
    memset(&m, 0, sizeof m);
    m.magic = LED_MAGIC; m.ver = LED_VER; m.cmd = LED_CMD_SCENE;
    m.effect = fx; m.brightness = 255;
    return m;
}

static int idiff(uint8_t x, uint8_t y) { return x > y ? (int)x - (int)y : (int)y - (int)x; }

/* #17/#18 的「状态不变」= 除看门狗计时器 last_cmd_ms 外**逐字节**不变。
 * 为什么单独放过它：见 led_effects.c 里 S4-1 那段（magic 对但参数错的客户端是活着的，
 * 该喂狗）。放过不等于不管 —— 两条断言里都另有一条 `last_cmd_ms == <当时>` 把它钉死。
 * ⚠ 一律 memcpy/memcmp：led_engine 里有填充字节，结构体赋值不保证复制填充。 */
static int state_same_except_wdt(const led_engine *want, const led_engine *got)
{
    static led_engine t;
    memcpy(&t, got, sizeof t);
    t.last_cmd_ms = want->last_cmd_ms;
    return memcmp(want, &t, sizeof t) == 0;
}

/* 逐像素比色：pix i 的三通道是否精确等于 (r,g,b) */
static int px_is(const uint8_t *rgb, size_t i, uint8_t r, uint8_t g, uint8_t b)
{
    return rgb[3*i] == r && rgb[3*i + 1] == g && rgb[3*i + 2] == b;
}

int main(void)
{
    printf("led_fx_test · 效果引擎自检（07 §6 断言表 23 条；#16-20 归 S4）\n\n");
    printf("[1] 相位与效果系数\n");

    /* #1 phase 回绕 */
    chk(1, "phase(t,0)=0；phase(period,period)=0（回绕）；phase(500,1000)=0.5",
        phase(1234, 0) == 0.0 && phase(1000, 1000) == 0.0 &&
        fabs(phase(500, 1000) - 0.5) < 1e-12 &&
        fabs(phase(2500, 1000) - 0.5) < 1e-12);

    /* #2 / #3 BREATHE 的谷与峰 */
    chk(2, "BREATHE p=0 的系数 == param/255（谷值）",
        fabs(breathe_a(30, 0.0) - 30.0 / 255.0) < 1e-12);
    chk(3, "BREATHE p=0.5 的系数 == 1.0（峰值）",
        fabs(breathe_a(30, 0.5) - 1.0) < 1e-9);

    /* #4 BREATHE 首尾连续 */
    {
        setup(&E, 10, LED_LAYOUT_STRIP, 0, 0);
        struct led_msg m = mk(LED_FX_BREATHE);
        m.r = 255; m.g = 200; m.b = 64; m.period_ms = 1000; m.param = 30;
        render_fx(&E, &m, 0,   A);          /* p = 0     */
        render_fx(&E, &m, 999, B);          /* p = 0.999 */
        int maxd = 0;
        for (size_t i = 0; i < 30; i++) {
            int d = idiff(A[i], B[i]);
            if (d > maxd) maxd = d;
        }
        chk(4, "BREATHE 首尾连续：p=0.999 与 p=0 逐通道差 < 2 LSB", maxd < 2);
    }

    printf("\n[2] 四个效果的渲染（gamma 前，感知域 0..255）\n");

    /* #5 SOLID */
    {
        setup(&E, 10, LED_LAYOUT_STRIP, 0, 0);
        struct led_msg m = mk(LED_FX_SOLID);
        m.r = 10; m.g = 20; m.b = 30;
        render_fx(&E, &m, 12345, A);
        int ok = 1;
        for (size_t i = 0; i < 10; i++) ok &= px_is(A, i, 10, 20, 30);
        chk(5, "SOLID 所有像素相同且等于 color（10,20,30）", ok);
    }

    /* #6 OFF */
    {
        memset(A, 0xAA, 30);                /* 先脏化，免得「没写」也是全 0 */
        struct led_msg m = mk(LED_FX_OFF);
        render_fx(&E, &m, 777, A);
        int ok = 1;
        for (size_t i = 0; i < 30; i++) ok &= (A[i] == 0);
        chk(6, "OFF 所有像素为 0（先用 0xAA 脏化再渲染）", ok);
    }

    /* #7 COMET 头位单调推进 */
    {
        struct led_msg m = mk(LED_FX_COMET);
        m.dir = 0;
        int mono = 1;
        double prev = -1.0;
        for (int k = 0; k <= 99; k++) {
            double h = comet_head(&m, (double)k / 100.0, 10);
            if (h <= prev) mono = 0;
            prev = h;
        }
        chk(7, "COMET 头位随 p 单调推进；p=0→head=0；p→1⁻→head→n",
            mono && comet_head(&m, 0.0, 10) == 0.0 &&
            comet_head(&m, 0.999, 10) > 9.98 && comet_head(&m, 0.999, 10) < 10.0);
    }

    /* #8 COMET strip：尾巴不绕回 */
    {
        setup(&E, 10, LED_LAYOUT_STRIP, 0, 0);
        struct led_msg m = mk(LED_FX_COMET);
        m.r = 255; m.g = 255; m.b = 255;
        m.r2 = 8; m.g2 = 4; m.b2 = 2;       /* 背景色非黑：区分「等于 color2」和「等于 0」 */
        m.period_ms = 1000;
        /* ⚠ 尾长必须接近整条。原来写 param=4 时这条断言是**漏的**：把 comet_dist 的 STRIP
         * 分支改成绕回，i>head 那几颗的绕回距离（9.5、8.5…）仍然 > 4，照样输出 color2，
         * 断言全绿。2026-08-10 变异实测抓到，改 param=9 后同一变异被抓。→ ../DECISIONS.md S3-4 */
        m.param = 9;
        render_fx(&E, &m, 150, A);          /* p=0.15 → head=1.5 */
        double head = comet_head(&m, phase(150, 1000), 10);
        int ok = 1, checked = 0;
        for (size_t i = 0; i < 10; i++)
            if ((double)i > head) {
                checked++;
                ok &= px_is(A, i, 8, 4, 2);
                ok &= (comet_dist(LED_LAYOUT_STRIP, head, i, 10) < 0.0);  /* 距离必须是负的 */
            }
        ok &= !px_is(A, 1, 8, 4, 2);        /* 头位那侧不能也是背景色（防「整条都 color2」） */
        chk(8, "COMET strip：i > head 的 8 颗等于 color2 且距离为负（尾巴不绕回）",
            ok && checked == 8);
    }

    /* #9 COMET ring：绕回距离 */
    chk(9, "COMET ring：head=0 时 i=n-1 的距离 d == 1（绕回成立）",
        comet_dist(LED_LAYOUT_RING, 0.0, 9, 10) == 1.0 &&
        comet_dist(LED_LAYOUT_RING, 0.0, 0, 10) == 0.0);

    /* #10 COMET d > param 的像素等于 color2 */
    {
        setup(&E, 10, LED_LAYOUT_RING, 0, 0);
        struct led_msg m = mk(LED_FX_COMET);
        m.r = 255; m.g = 255; m.b = 255;
        m.r2 = 8; m.g2 = 4; m.b2 = 2;
        m.period_ms = 1000; m.param = 2;
        render_fx(&E, &m, 0, A);            /* p=0 → head=0（二进制精确） */
        int ok = 1, checked = 0;
        for (size_t i = 0; i < 10; i++) {
            double d = comet_dist(LED_LAYOUT_RING, 0.0, i, 10);
            if (d > 2.0) { checked++; ok &= px_is(A, i, 8, 4, 2); }
        }
        chk(10, "COMET 距离 d > param 的像素等于 color2（7 颗）", ok && checked == 7);
    }

    /* #11 dir=1 反向 */
    {
        struct led_msg m = mk(LED_FX_COMET);
        m.dir = 1;
        int mono = 1;
        double prev = 1e9;
        for (int k = 0; k <= 99; k++) {
            double h = comet_head(&m, (double)k / 100.0, 10);
            if (h >= prev) mono = 0;
            prev = h;
        }
        chk(11, "COMET dir=1 时头位反向推进（p=0→n，p→1⁻→0）",
            mono && comet_head(&m, 0.0, 10) == 10.0 && comet_head(&m, 0.999, 10) < 0.02);
    }

    /* #12 param=1 硬边退化 */
    {
        setup(&E, 10, LED_LAYOUT_RING, 0, 0);
        struct led_msg m = mk(LED_FX_COMET);
        m.r = 255; m.g = 255; m.b = 255;
        m.r2 = 0; m.g2 = 0; m.b2 = 0;
        m.period_ms = 1000; m.param = 1;
        render_fx(&E, &m, 500, A);          /* p=0.5 → head=5.0（二进制精确，见文件头 ①） */
        int near_fg = 0, near_bg = 0;
        for (size_t i = 0; i < 10; i++) {
            if (A[3*i] >= 128)     near_fg++;
            else if (A[3*i] <= 16) near_bg++;
        }
        chk(12, "COMET param=1：只有 1 颗接近 color，其余 9 颗接近 color2（硬边退化）",
            near_fg == 1 && near_bg == 9);
    }

    printf("\n[3] 后处理链：gamma / 抖动\n");

    /* #13 gamma 表 */
    {
        setup(&E, 10, LED_LAYOUT_STRIP, 0, 0);
        int ok = (E.gamma16[0] == 0) && ((E.gamma16[255] >> 8) == 255);
        for (int i = 1; i < 256; i++)
            if (E.gamma16[i] < E.gamma16[i-1]) ok = 0;
        /* 审查-4（2026-08-11，负责人点头）追加第四条：**逐点对着独立复算的
         * pow(i/255, γ) 比一遍。** 原来那三条（单调不减 + 两个端点）对 pow(x,γ) 和
         * pow(x,1/γ) 是**一样成立**的 —— 两条曲线都单调、都过 (0,0) 和 (255,65280)。
         * 审查因此查出「全项目 24 条判据没有一条守 gamma 曲线的形状」（09 · 08-10 · S3
         * 早记过这个洞，一直没补）。这一条就是补它：指数写反、换成别的曲线、上界乘错,
         * 都会在这里逐点炸。复算用的是 E.cfg.gamma（配置值），与 led_effects.c 里那个
         * 表达式无关，所以它是独立的第二份真相，不是自己对自己。
         * 容差 ±1 只留给 -O2 的 FP 收缩，不留给算错的（同一 libm 同一舍入，实测逐点相等）。
         * ⚠ 刻意**不新增第 24 条断言** —— 那会把总条数变成 24，连带要改
         *   verify/S3.sh 的 18/18、verify/S4.sh 与 verify/S8.sh 的 23/23，
         *   以及 S0 卡那条 grep -c '这 23 条'。加强既有断言是纯收紧，零连带。 */
        for (int i = 0; i < 256 && ok; i++) {
            int want = (int)(pow(i / 255.0, E.cfg.gamma) * 65280.0 + 0.5);
            int d    = (int)E.gamma16[i] - want;
            if (d < 0) d = -d;
            if (d > 1) ok = 0;
        }
        chk(13, "gamma 表单调不减、两端点对、且逐点等于独立复算的 pow(i/255,γ)（±1）", ok);
    }

    /* #14 抖动：256 帧均值 */
    {
        setup(&E, 4, LED_LAYOUT_STRIP, 0, 0);   /* cap/budget 必须为 0，见文件头 ② */
        const uint8_t v = 10;                   /* 感知 10 → 占空 <1，正是抖动要救的低端 */
        unsigned long acc[12] = { 0 };
        for (int f = 0; f < 256; f++) {
            for (size_t i = 0; i < 12; i++) A[i] = v;
            postprocess(&E, A, 255, 1);
            for (size_t i = 0; i < 12; i++) acc[i] += A[i];
        }
        double want = (double)E.gamma16[v] / 256.0;
        int ok = 1;
        for (size_t i = 0; i < 12; i++)
            if (fabs((double)acc[i] / 256.0 - want) >= 1.0) ok = 0;
        printf("      （gamma16[10]=%u → 期望均值 %.4f，实测 %.4f）\n",
               E.gamma16[v], want, (double)acc[0] / 256.0);

        /* ── 加强（A-8 · 2026-08-13）：均值对了**不代表每一帧的色调对** ──────────
         * 上面那段只喂三通道同值（10,10,10）—— 这种输入下三通道无论怎么各自乱跳，
         * 色调恒等于白，所以原判据对「三通道各自独立抖动」是**盲的**，
         * 而那正是负责人 2026-08-13 报的「低亮度闪出不同颜色」的根因。
         *
         * 补一个真彩低端输入：BOOT 场景色 0xFF9640 @ brightness=20，
         * 经后处理 ① 之后是 (20,11,5)，三通道 gamma16 差着数量级，正是出事的现场。
         * 逐帧核**通道序不翻转**：gamma16[a] ≥ gamma16[b] ⟹ out_a ≥ out_b。
         * 这是共用阈值有序抖动的可证不变量（整数位不等时显然；整数位相等时
         * 小数位大的先过阈值），也正是「瞬时色调只在朝目标色的斜坡上」的机器化。
         *
         * ⚠ 这条不是恒真的（方法论：等于零的判据必须配对照）——
         *   负例当轮实跑：副本 + trap 换回旧的每通道 sigma-delta，同样条件
         *   **256 帧翻转 12 次**，#14 当场 FAIL、S3SUBSET 17/18、PASS 22/23，
         *   `check.sh S3 S4` 两条一起红。
         *   （推演时预写的是 16 次，实跑是 12 —— 已按「预写的失败必须实跑改正」修正。
         *    本文件 γ=2.2、gamma16=(241,65,11)；09 记的 38/600 是 γ=2.4 口径，别混。）
         *
         * ⚠ 刻意**不新增第 24 条断言** —— 那会连带改 verify/S3.sh 的 18/18、
         *   verify/S4.sh 与 verify/S8.sh 的 23/23，以及 S0 卡那条 grep -c '这 23 条'。
         *   加强既有断言是纯收紧、零连带（先例：#13 的 gamma 曲线那条，审查-4）。
         *   → ../DECISIONS.md「A-8」 */
        {
            const uint8_t C[3]  = { 0xFF, 0x96, 0x40 };   /* BOOT 场景色，07 §3.3 末尾 */
            const uint8_t bri   = 20;                     /* BOOT 场景亮度 */
            setup(&E, 4, LED_LAYOUT_STRIP, 0, 0);         /* 重置相位；cap/budget 仍须为 0 */
            /* 复算后处理 ① 的亮度缩放，拿三通道 gamma16 的目标序（不依赖被测代码） */
            unsigned kk = (unsigned)bri * (unsigned)E.global_brightness;
            uint16_t g16[3];
            for (int c = 0; c < 3; c++)
                g16[c] = E.gamma16[(uint8_t)((unsigned)C[c] * kk / 65025u)];

            int inv = 0;
            for (int f = 0; f < 256; f++) {
                for (size_t i = 0; i < 12; i++) A[i] = C[i % 3];
                postprocess(&E, A, bri, 1);
                for (int a = 0; a < 3; a++)
                    for (int b = 0; b < 3; b++)
                        if (g16[a] > g16[b] && A[a] < A[b]) inv++;
            }
            printf("      （低端彩色 (%u,%u,%u)@bri=%u → gamma16=(%u,%u,%u)，"
                   "256 帧通道序翻转 %d 次）\n",
                   C[0], C[1], C[2], bri, g16[0], g16[1], g16[2], inv);
            if (inv) ok = 0;
        }

        /* ── 加强之二（A-8 · 2026-08-13，负责人看完实物后补）────────────────────
         * 色调锁住之后负责人仍报「呼吸灯效过程中还是会闪烁，虽然颜色不乱跳了」。
         * 根因是**空间**维：抖动相位原本对所有像素相同 ⇒ 整条灯带同开同关 ⇒
         * 整条的总光通量在相邻帧之间成倍跳（实测 BOOT 场景总输出逐帧
         * 40 20 30 10 30 10 …，帧间跳变 RMS 达均值的 26%）。
         * 处置是 dither_seed() 把相位按像素铺开；本条把它变成判据：
         *   **整条总输出的帧间跳变 RMS < 均值的 10%**
         *
         * 两个口径的实测数别混（都是当轮实跑）：
         *   · 本断言这个口径（**常数输入** bri=60、10 颗、256 帧）：
         *     铺开前 **16%**，铺开后 **1%**。10% 的界落在两者之间，
         *     合格侧余量 10 倍、不合格侧余量 1.6 倍。
         *   · 真 BOOT 场景口径（**带呼吸包络**、γ=2.4、600 帧，scratchpad 探针）：
         *     铺开前 26%（29/599 帧跳幅超过均值一半），铺开后 4%（0 帧）。
         *   包络会把慢变化也算进差分，所以带包络的数天然偏大 —— 断言取常数输入，
         *   量的才是抖动本身而不是呼吸。
         *
         * ⚠ 负例当轮实跑：把 dither_seed() 改回全 0（即整条同相位），本条当场 FAIL
         *   （16% ≥ 10%），S3SUBSET 17/18、PASS 22/23。
         * ⚠ 用 10 颗而不是 4 颗：10 是产品实配（run_demo.sh --leds 10），
         *   而这条量的恰恰是「多颗灯之间的相位是否铺开」，颗数少了区分度就低。 */
        /* (a) **低端不抖**：BOOT 场景那一档，动画态输出必须逐帧完全相同。
         *     这是「零闪烁」最直接的写法 —— 不给任何抖动留余地。 */
        {
            const uint8_t C[3] = { 0xFF, 0x96, 0x40 };
            /* ⚠ A-9 · 2026-08-12：这个 60 **故意没跟着 BOOT 亮度改到 87**，注意别"顺手对齐"。
             * 本子句量的是「整数位 < LED_DITHER_MIN 那一档不抖」这条分支，不是 BOOT 本身。
             * 本文件的 γ 是 2.2（setup() 里写死），而抖动闸在 γ=2.2 下大约落在 bri≈72 ——
             * **把它改成 87 会让抖动打开、本子句当场 FAIL**（那不是回归，是靶子选错）。
             * BOOT 现在是 bri=87 @ γ=2.6，在**那个 γ 下**同样落在闸门下面（探针实测抖动关），
             * 两边说的是同一条性质，只是各自 γ 不同、代表值不同。BOOT 的常数由 #20 钉。 */
            const uint8_t bri  = 60;                  /* 低端不抖那一档的代表值，见上 */
            setup(&E, 10, LED_LAYOUT_STRIP, 0, 0);
            for (size_t i = 0; i < 30; i++) A[i] = C[i % 3];
            postprocess(&E, A, bri, 1);
            memcpy(B, A, 30);
            int same = 1, lit = 0;
            for (size_t i = 0; i < 30; i++) if (B[i]) lit = 1;
            for (int f = 1; f < 256; f++) {
                for (size_t i = 0; i < 30; i++) A[i] = C[i % 3];
                postprocess(&E, A, bri, 1);
                if (memcmp(A, B, 30) != 0) same = 0;
            }
            printf("      （低端不抖：BOOT 档 (%u,%u,%u)@bri=%u → 每颗 (%u,%u,%u)，"
                   "256 帧逐帧相同=%d）\n", C[0], C[1], C[2], bri, B[0], B[1], B[2], same);
            /* lit 这道闸是防「全黑所以逐帧相同」这种假绿（本项目已中六次） */
            if (!same || !lit) ok = 0;
        }

        /* (b) **高端抖动要按像素铺开**：刚过 LED_DITHER_MIN 那一档是最坏情况 ——
         *     整数位约 16，±1 LSB 就是 6% 的相对变化；若所有像素同相位，
         *     整条灯带一起 6% 地跳，仍然看得见。铺开后降到 1% 以下。
         *     取输入 74：γ=2.2 下 gamma16[74]=4292 → 整数位 16（正好压在闸上）、小数位 196（抖得最凶）。
         *     实测：同相位 **4.1%**，铺开 **0.4%**。界取 3%，落在两者之间。
         *     ⚠ 负例当轮实跑：dither_seed() 改回全 0 → 4.1% ≥ 3% → 本条 FAIL、
         *       S3SUBSET 17/18、PASS 22/23。
         *     ⚠ 这一档**必须真的在抖**，否则本条恒绿 —— 下面 moved 就是那道闸，
         *       而且它当轮真的救过一次：原来取输入 72，γ=2.2 下整数位是 **15**，
         *       正好在 LED_DITHER_MIN=16 闸下面 ⇒ 根本没抖、RMS 恒 0 ⇒ 本条会恒绿。
         *       moved 把它变成 FAIL，才发现要换成 74。 */
        {
            setup(&E, 10, LED_LAYOUT_STRIP, 0, 0);
            double sum[256];
            int moved = 0;
            for (int f = 0; f < 256; f++) {
                for (size_t i = 0; i < 30; i++) A[i] = 74;
                postprocess(&E, A, 255, 1);
                if (f == 0) memcpy(B, A, 30);
                else if (memcmp(A, B, 30) != 0) moved = 1;   /* 确实在抖 */
                double t = 0;
                for (size_t i = 0; i < 30; i++) t += A[i];
                sum[f] = t;
            }
            double mean = 0;
            for (int f = 0; f < 256; f++) mean += sum[f];
            mean /= 256.0;
            double d2 = 0;
            for (int f = 1; f < 256; f++) d2 += (sum[f]-sum[f-1]) * (sum[f]-sum[f-1]);
            double rms = sqrt(d2 / 255.0);
            double pct = mean > 0.0 ? 100.0 * rms / mean : 0.0;
            printf("      （高端铺开：输入 74 整数位 %u，整条总输出均值 %.1f，"
                   "帧间跳变 RMS %.2f = %.1f%%，界 3%%，确实在抖=%d）\n",
                   (unsigned)(E.gamma16[74] >> 8), mean, rms, pct, moved);
            if (!(mean > 0.0) || !moved || pct >= 3.0) ok = 0;
        }

        chk(14, "抖动：256 帧均值误差 < 1 LSB；低端彩色逐帧通道序不翻转（色调不跑偏）；"
                "BOOT 档逐帧完全相同（低端不抖 = 不闪）；刚过闸那档整条跳变 < 3%（相位铺开）", ok);
    }

    /* #15 静态态不抖动 */
    {
        setup(&E, 4, LED_LAYOUT_STRIP, 0, 0);
        for (size_t i = 0; i < 12; i++) A[i] = 37;
        postprocess(&E, A, 255, 0);
        memcpy(B, A, 12);
        int ok = 1;
        for (int f = 1; f < 10; f++) {
            for (size_t i = 0; i < 12; i++) A[i] = 37;
            postprocess(&E, A, 255, 0);
            if (memcmp(A, B, 12) != 0) ok = 0;
        }
        chk(15, "静态态不抖动：同一输入连跑 10 帧，输出逐帧完全相同", ok);
    }

    printf("\n[4] 两层状态机与看门狗\n");

    /* #16 overlay 到期后 base 相位连续 */
    {
        struct led_msg s = mk(LED_FX_BREATHE);
        s.r = 255; s.g = 200; s.b = 64; s.period_ms = 1000; s.param = 0;
        struct led_msg ov = mk(LED_FX_SOLID);
        ov.cmd = LED_CMD_OVERLAY; ov.r = 0; ov.g = 255; ov.b = 0; ov.duration_ms = 100;

        /* ① 边界：`now - t0` 恰好等于 duration_ms 的那一刻就该回落（判据是 >=，不是 >） */
        setup(&BAK, 10, LED_LAYOUT_STRIP, 255, 0);
        led_engine_apply(&BAK, &s,  50);
        led_engine_apply(&BAK, &ov, 200);
        led_engine_tick(&BAK, 300, A);
        int edge = (BAK.overlay_active == 0);

        /* ② 相位：E 被盖住 200..300 ms，E2 从未被覆盖，t=500 的输出必须逐字节相同。
         *    相位应都是 (500-50)/1000 = 0.45。若实现把 base_t0_ms 重置成 overlay 结束时刻，
         *    E 的相位就成了 0.2，感知值从 249,195,62 掉到 88,69,22。
         *    **`base_t0_ms == 50` 那条单独钉住** —— 两个引擎一起错的话，比对法看不出来。 */
        setup(&E,  10, LED_LAYOUT_STRIP, 255, 0);
        setup(&E2, 10, LED_LAYOUT_STRIP, 255, 0);
        int rc1 = led_engine_apply(&E,  &s, 50);
        int rc2 = led_engine_apply(&E2, &s, 50);
        int rc3 = led_engine_apply(&E,  &ov, 200);

        led_engine_tick(&E,  500, A);               /* overlay 早已到期，回落 base */
        led_engine_tick(&E2, 500, B);               /* E2 从未被覆盖 */
        chk(16, "overlay 到期后 base 相位与「从未被覆盖」一致（base_t0_ms 没被重置）",
            edge && rc1 == LED_E_OK && rc2 == LED_E_OK && rc3 == LED_E_OK &&
            E.overlay_active == 0 && E.base_t0_ms == 50 && memcmp(A, B, 30) == 0);
    }

    /* #17 / #18 参数错：不改场景，但要喂狗 */
    {
        setup(&E, 10, LED_LAYOUT_STRIP, 255, 0);
        struct led_msg s = mk(LED_FX_BREATHE);
        s.r = 255; s.period_ms = 1000;
        led_engine_apply(&E, &s, 100);
        memcpy(&BAK, &E, sizeof BAK);

        struct led_msg ov = mk(LED_FX_SOLID);
        ov.cmd = LED_CMD_OVERLAY; ov.duration_ms = 0;          /* 非法 */
        int rc = led_engine_apply(&E, &ov, 777);
        chk(17, "duration_ms==0 的 OVERLAY → LED_E_PARAM；场景逐字节不变，看门狗照喂",
            rc == LED_E_PARAM && state_same_except_wdt(&BAK, &E) && E.last_cmd_ms == 777);

        struct led_msg un  = mk(LED_FX_RAINBOW);               /* 编号合法、本版没实现 */
        struct led_msg oob = mk(LED_FX__COUNT);                /* 编号越界 */
        int rc_un  = led_engine_apply(&E, &un,  888);
        int ok_un  = state_same_except_wdt(&BAK, &E) && E.last_cmd_ms == 888;
        int rc_oob = led_engine_apply(&E, &oob, 900);
        int ok_oob = state_same_except_wdt(&BAK, &E) && E.last_cmd_ms == 900;
        /* 越界走 PARAM、没实现走 UNSUPPORTED —— 客户端据此分清「打错了」和「板子太老」 */
        chk(18, "RAINBOW → LED_E_UNSUPPORTED、越界编号 → LED_E_PARAM；两者都不改场景",
            rc_un == LED_E_UNSUPPORTED && ok_un &&
            rc_oob == LED_E_PARAM && ok_oob);
    }

    /* #19 magic/ver 错：连狗都不喂 */
    {
        setup(&E, 10, LED_LAYOUT_STRIP, 255, 0);
        struct led_msg s = mk(LED_FX_BREATHE);
        s.r = 255; s.period_ms = 1000;
        led_engine_apply(&E, &s, 100);
        memcpy(&BAK, &E, sizeof BAK);

        struct led_msg m1 = mk(LED_FX_SOLID); m1.magic = (uint8_t)(LED_MAGIC ^ 0xFFu);
        struct led_msg m2 = mk(LED_FX_SOLID); m2.ver   = (uint8_t)(LED_VER + 1u);
        int rc1 = led_engine_apply(&E, &m1, 4444);
        int ok1 = memcmp(&BAK, &E, sizeof BAK) == 0;   /* 逐字节，last_cmd_ms 也算 */
        int rc2 = led_engine_apply(&E, &m2, 5555);
        int ok2 = memcmp(&BAK, &E, sizeof BAK) == 0;
        chk(19, "magic/ver 错 → LED_E_MAGIC；逐字节什么都不动（连看门狗都不喂）",
            rc1 == LED_E_MAGIC && rc2 == LED_E_MAGIC && ok1 && ok2);
    }

    /* #20 看门狗 */
    {
        struct led_msg s = mk(LED_FX_SOLID);
        s.r = 255;

        /* ① 开机就是 BOOT 态，看门狗不该做任何事 */
        setup(&E, 10, LED_LAYOUT_STRIP, 255, 0);
        int ok = (E.client_owns_base == 0) && (led_engine_watchdog(&E, 999999) == 0);

        /* ② 客户端接管后：差 1 ms 不回落，正好到点回落。
         *    ⚠ 这里必须先挂一个**不会自己到期**的 overlay（60 s），否则下面那条
         *    `overlay_active == 0` 是恒真的 —— 2026-08-10 变异实测：把 watchdog 里的
         *    `e->overlay_active = 0` 删掉，第一版 #20 照样全绿。→ ../DECISIONS.md S4-2 */
        led_engine_apply(&E, &s, 1000);
        struct led_msg ov = mk(LED_FX_BREATHE);
        ov.cmd = LED_CMD_OVERLAY; ov.period_ms = 1000; ov.duration_ms = 60000;
        led_engine_apply(&E, &ov, 1000);
        ok = ok && E.client_owns_base == 1 && E.overlay_active == 1;
        ok = ok && led_engine_watchdog(&E, 1000 + LED_WATCHDOG_MS - 1) == 0
                && E.client_owns_base == 1 && E.overlay_active == 1;
        ok = ok && led_engine_watchdog(&E, 1000 + LED_WATCHDOG_MS) == 1;

        /* ③ 回落后就是 BOOT 场景本身（0xFF9640 / bri 87 / 3000 ms / param 135），且不重复回落
         * ⚠ A-9 · 2026-08-12：bri 60→87。台阶感（A-8 的代价）只能拿亮度换，87 是
         *   **γ=2.6 下时域抖动仍关着的最高一档**（88 就开抖 = 把 A-8 修掉的机制放回来）。
         *   本条断言的形状仍是一个字没动（四个常数逐个相等），只跟着改了一个数值。
         * ⚠ A-8 · 2026-08-13：bri 20→60、param 30→135 —— 这两个数**不是随手调的观感值**，
         *   是「BREATHE 波谷不被 γ 压成全黑」那道闸算出来的（推导写在
         *   led_effects.c 的 led_engine_boot_scene() 头注释里，闸门是 param*bri >= 7905）。
         *   本条断言的形状一个字没动（仍是四个常数的逐个相等），只跟着改了数值；
         *   `# EXPECT` 四条（S3 的 18/18、S4 与 S8 的 23/23、两条 exit=0）一个字没动。
         *   **S14 要动这两个数，必须先过那道闸，并且回来改这里** —— 它是唯一钉住
         *   「回落回去的确实是 BOOT 场景那一组常数」的地方。 */
        ok = ok && E.client_owns_base == 0 && E.overlay_active == 0
                && E.base.effect == LED_FX_BREATHE
                && E.base.r == 0xFF && E.base.g == 0x96 && E.base.b == 0x40
                && E.base.brightness == 87 && E.base.period_ms == 3000
                && E.base.param == 135
                && led_engine_watchdog(&E, 999999) == 0;

        /* ④ 有命令就不回落 */
        setup(&E2, 10, LED_LAYOUT_STRIP, 255, 0);
        led_engine_apply(&E2, &s, 1000);
        led_engine_apply(&E2, &s, 3500);            /* 喂狗 */
        ok = ok && led_engine_watchdog(&E2, 4000) == 0 && E2.client_owns_base == 1;

        /* ⑤ 49.7 天回绕：时间差必须是 (now - t0) 的无符号减法，不是有符号比较 */
        setup(&E2, 10, LED_LAYOUT_STRIP, 255, 0);
        led_engine_apply(&E2, &s, 0xFFFFF000u);
        ok = ok && led_engine_watchdog(&E2, 0xFFFFF800u) == 0;   /* 差 2048 ms，不该回落 */
        ok = ok && led_engine_watchdog(&E2, 0x00000100u) == 1;   /* 差 4352 ms，已回绕 */

        chk(20, "看门狗：3000 ms 无命令→回落 BOOT；有命令不回落；回绕后仍正确", ok);
    }

    printf("\n[5] 后处理链：每像素输出上限\n");

    /* #21 满白被压到 sum ≤ 255 */
    {
        setup(&E, 2, LED_LAYOUT_STRIP, 255, 0);
        for (size_t i = 0; i < 6; i++) A[i] = 255;
        postprocess(&E, A, 255, 0);
        int ok = 1;
        for (size_t px = 0; px < 2; px++) {
            unsigned s = (unsigned)A[3*px] + A[3*px+1] + A[3*px+2];
            if (s > 255) ok = 0;
            if (!px_is(A, px, 85, 85, 85)) ok = 0;
        }
        printf("      （满白 255,255,255 → %u,%u,%u）\n", A[0], A[1], A[2]);
        chk(21, "每像素上限：pixel_cap=255 下满白 → 85,85,85（sum ≤ 255）", ok);
    }

    /* #22 保持色调 */
    {
        setup(&E2, 1, LED_LAYOUT_STRIP, 0,   0);   /* 无上限 → 拿到 pre-cap 真值 */
        setup(&E,  1, LED_LAYOUT_STRIP, 255, 0);
        A[0] = 255; A[1] = 150; A[2] = 64;
        B[0] = 255; B[1] = 150; B[2] = 64;
        postprocess(&E2, A, 255, 0);               /* A = 未限幅 */
        postprocess(&E,  B, 255, 0);               /* B = 限幅后 */
        unsigned s = (unsigned)B[0] + B[1] + B[2];
        int ok = (s <= 255) && (memcmp(A, B, 3) != 0) && A[0] > 0;   /* 上限确实生效了 */
        /* 拿 R 通道的实际缩放比去推 G/B 应有的值 —— 不引用限幅公式本身，
         * 所以这条断言测的是「色调没变」，不是「实现等于实现」。 */
        for (size_t ch = 0; ch < 3; ch++) {
            double ideal = (double)A[ch] * (double)B[0] / (double)A[0];
            if (fabs((double)B[ch] - ideal) > 1.0) ok = 0;
        }
        printf("      （%u,%u,%u → %u,%u,%u）\n", A[0], A[1], A[2], B[0], B[1], B[2]);
        chk(22, "每像素上限保持色调：255,150,64 缩放后各分量误差 ≤ 1 LSB", ok);
    }

    /* #23 已达标的像素原样输出 */
    {
        setup(&E, 1, LED_LAYOUT_STRIP, 255, 0);
        A[0] = 255; A[1] = 0; A[2] = 0;
        postprocess(&E, A, 255, 0);
        chk(23, "每像素上限不影响已达标的像素：纯红 255,0,0（sum=255）原样输出",
            px_is(A, 0, 255, 0, 0));
    }

    int total = n_pass + n_fail + n_skip;
    if (total != LED_FX_TEST_TOTAL) {
        fprintf(stderr, "\n自检自己写漏了：实际 %d 条 != 断言表的 %d 条\n",
                total, LED_FX_TEST_TOTAL);
        return 2;
    }
    /* 这一行在总条数闸**之后**才打：断言被删到不足 23 条时它连打都不打，
     * S3 也跟着红（见文件头 ⑤ 与 ../DECISIONS.md「S4补-1」）。 */
    printf("\nS3SUBSET ok=%d/%d\n", s3_ok, LED_FX_S3_SUBSET);
    printf("SELFTEST led_fx_test PASS %d/%d FAIL %d SKIP %d\n",
           n_pass, LED_FX_TEST_TOTAL, n_fail, n_skip);
    return n_fail ? 1 : 0;
}
