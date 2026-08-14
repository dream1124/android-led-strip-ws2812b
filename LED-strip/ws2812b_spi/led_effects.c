/* led_effects.c · 效果引擎：渲染层（OFF/SOLID/BREATHE/COMET）+ 后处理链
 *
 * 正本规格：Implementation plan/07-实现规格.md §3.2（接口）/ §3.4（效果数学）/ §3.5（后处理链）。
 * 自检见 led_fx_test.c（断言表 07 §6，共 23 条；S3 交付 18 条，#16–20 归 S4）。
 *
 * ── S3 · 2026-08-10 当场落盘的三个决定（同步在 ../DECISIONS.md S3-1/2/3）──
 *
 * ① **自检那条编译命令里不许出现 led_effects.c** —— led_fx_test.c 要打 static 函数
 *    （render_fx / postprocess / 三个 helper），只能 `#include "led_effects.c"`
 *    （和 enc_test.c 一个路子）。2026-08-10 实跑：
 *      cc … led_fx_test.c led_effects.c  → duplicate symbol '_led_engine_init'
 *      去掉 include 又必 symbol not found —— 两个方向都复现过。
 *    **05 §7 build_ledd.sh 骨架第 250 行原样抄下来就是坏的，S8 落脚本时去掉那个 led_effects.c。**
 *    骨架里 ledd 那条（`ledd.c led_effects.c ws2812b.c`）是**对的**：ledd.c 只用公共接口，
 *    正常分开编译即可，不要跟着 include —— 实跑验证过（scratchpad 的 mini_ledd）。
 *
 * ② **render_fx()（gamma 前）与 postprocess() 必须是两个可分别调用的 static 函数**，
 *    且 BREATHE 的系数 a、COMET 的 head / d 必须从循环内局部变量抽成
 *    breathe_a() / comet_head() / comet_dist() 三个 static helper。
 *    理由不是审美：断言 #2/#3/#5/#7/#9/#10 量的就是这几个中间量，
 *    留在循环里测不到（只能从最终像素倒推，而 gamma+cap 之后已经不可逆）。
 *
 * ③ gamma16 的上界是 **65280 = 255<<8**，不是 65535。低 8 位是留给抖动的小数位；
 *    写 65535 会让静态支路的 (g+128)>>8 溢出到 256，动画支路的 acc>>8 同理。
 *
 * ④（S3 补记）STRIP 的「尾巴不绕回」在本实现里落成 comet_dist() 返回负距离、
 *    render_fx 见负数即取 a=0 —— 与 07 §3.4 伪码里的 `if (d<0) {像素=color2; continue;}`
 *    等价（mix8(bg,fg,0.0) 逐字节等于 bg），但把「距离」这个可测量的量留在了 helper 里，
 *    否则断言 #8 只能去数像素、分不清「尾巴不绕回」和「刚好衰减到 0」。
 *
 * ── A-8 · 2026-08-13：低亮度闪烁三连修（负责人报的缺陷，改动全在本文件）──────
 *   起因是「BOOT 场景整条都在闪、还闪出不同颜色」。查下来是**三个独立缺陷**：
 *   ⑴ **色调乱跳** —— 后处理 ② 原本每通道各自一条 sigma-delta，三条累加器互不同步。
 *      改成三通道**共用**每像素阈值的有序抖动。不变量：gamma16 大的通道输出不更小。
 *   ⑵ **整条真的灭** —— 与抖动无关：BREATHE 波谷 × brightness 20 × γ 被压成 0，
 *      3 秒周期里 1.56 秒是全黑，**违反 07 §3.3「BOOT 不是黑帧」**。
 *      改 led_engine_boot_scene() 的 bri 20→60、param 30→135（闸门推导在那个函数头上）。
 *   ⑶ **亮度闪烁** —— 抖动的明灭频率 = 占空 × 帧率，低端只有 2 Hz，人眼当闪烁。
 *      相位怎么排都救不了（同相位 → 整条同开同关；铺开 → 各颗灯颜色不一样，
 *      两版都被负责人当场否掉）。改成 **整数位 < LED_DITHER_MIN 就不抖**。
 *   代价：低端只剩约 9 个亮度档，呼吸有台阶感（负责人原话）。档数是 bri/γ 的函数，
 *   加档要抬亮度或降 γ —— 那是 S14「定色定参」的活，数据表在 09 施工日志同日条目。
 *   → ../DECISIONS.md「A-8」、07 §3.3 与 §3.5 的 `⚠ 实现偏离` 标记
 */
#include "led_effects.h"

#include <math.h>
#include <string.h>

#define LED_PI 3.14159265358979323846   /* 自己定义，别依赖 M_PI 的平台差异 */

/* ── 相位与效果系数（全是纯函数，断言 #1/#2/#3/#7/#9/#11 直接打它们）────────── */

static double phase(uint32_t t_ms, uint16_t period_ms)
{
    if (period_ms == 0) return 0.0;
    return (double)(t_ms % period_ms) / (double)period_ms;
}

/* BREATHE 的亮度系数。param 是呼吸下限（0..255 → 0..1）。
 * p=0 → fl（谷）；p=0.5 → 1.0（峰）；p→1 → fl，首尾连续（#4）。 */
static double breathe_a(uint8_t param, double p)
{
    double fl = (double)param / 255.0;
    return fl + (1.0 - fl) * (1.0 - cos(2.0 * LED_PI * p)) / 2.0;
}

/* COMET 头位，取值 [0,n)。dir=1 反向推进（#11）。 */
static double comet_head(const struct led_msg *m, double p, size_t n)
{
    return (m->dir ? (1.0 - p) : p) * (double)n;
}

/* 像素 i 到头位的距离。
 * RING：尾巴绕回，恒 ≥ 0（head=0 时 i=n-1 距离为 1，断言 #9）。
 * STRIP：**可能为负** —— 头位还没走到这颗，调用方按背景色处理（断言 #8）。 */
static double comet_dist(led_layout layout, double head, size_t i, size_t n)
{
    if (layout == LED_LAYOUT_RING)
        return fmod(head - (double)i + (double)n, (double)n);
    return head - (double)i;
}

/* 07 §3.4 COMET 里的 lerp：a=1 取头部主色，a=0 **逐字节**取背景色 color2。
 * a=0 时必须精确等于 bg（#10 断言的是相等，不是接近）：bg 是整数，+0.5 后截断仍是 bg。 */
static uint8_t mix8(uint8_t bg, uint8_t fg, double a)
{
    double v = (double)bg + ((double)fg - (double)bg) * a;
    if (v < 0.0)   v = 0.0;
    if (v > 255.0) v = 255.0;
    return (uint8_t)(v + 0.5);
}

/* ── 渲染层：输出是**感知域 0..255**（gamma 之前），后处理再统一转占空 ──────── */

static void render_fx(led_engine *e, const struct led_msg *m, uint32_t dt_ms, uint8_t *rgb)
{
    size_t n = e->cfg.n_led;
    double p = phase(dt_ms, m->period_ms);

    switch (m->effect) {

    case LED_FX_OFF:
        memset(rgb, 0, n * 3);
        break;

    case LED_FX_SOLID:
        for (size_t i = 0; i < n; i++) {
            rgb[3*i + 0] = m->r;
            rgb[3*i + 1] = m->g;
            rgb[3*i + 2] = m->b;
        }
        break;

    case LED_FX_BREATHE: {
        double a = breathe_a(m->param, p);
        uint8_t r = (uint8_t)((double)m->r * a + 0.5);
        uint8_t g = (uint8_t)((double)m->g * a + 0.5);
        uint8_t b = (uint8_t)((double)m->b * a + 0.5);
        for (size_t i = 0; i < n; i++) {
            rgb[3*i + 0] = r;
            rgb[3*i + 1] = g;
            rgb[3*i + 2] = b;
        }
        break;
    }

    case LED_FX_COMET: {
        int    L     = m->param ? m->param : 1;              /* 尾长，像素 */
        double head  = comet_head(m, p, n);                  /* 头位 [0,n) */
        double decay = pow(0.05, 1.0 / (double)L);           /* d=L 时衰到 5%；L=4 → ≈0.473 */

        for (size_t i = 0; i < n; i++) {
            double d = comet_dist(e->cfg.layout, head, i, n);
            double a;
            if (d < 0.0)                a = 0.0;             /* STRIP：尾巴不绕回 */
            else if (d > (double)L)     a = 0.0;
            else                        a = pow(decay, d);
            rgb[3*i + 0] = mix8(m->r2, m->r, a);
            rgb[3*i + 1] = mix8(m->g2, m->g, a);
            rgb[3*i + 2] = mix8(m->b2, m->b, a);
        }
        break;
    }

    default:
        /* 走不到：合法性由 led_engine_apply 的 fx_implemented 挡在门外（S4，07 §3.3）。
         * 真走到了也别送残帧 —— 黑帧至少是个能一眼看出来的现象。 */
        memset(rgb, 0, n * 3);
        break;
    }
}

/* 抖动相位的**空间**初值：把 n 颗灯的相位在 0..255 上均匀铺开（A-8 · 2026-08-13）。
 *
 * 为什么不是全 0：全 0 时每颗灯的相位恒等（增量对所有像素相同），
 * 于是**整条灯带同开同关** —— 整条的总光通量在相邻两帧之间成倍跳。
 * 实测（BOOT 场景，γ=2.4，10 颗）：总输出逐帧 40 20 30 10 30 10 …，
 * 帧间跳变 RMS 达均值的 **26%**，负责人 2026-08-13 的原话是
 * 「呼吸灯效过程中还是会闪烁，虽然颜色不乱跳了」—— 指的就是这个。
 *
 * 铺开之后，任一帧点亮的灯数恒为 n×小数位/256 ±1，总光通量几乎不动；
 * 单颗灯仍在开关，但人眼在灯带尺度上做的是**空间平均**。
 * 这是有序抖动的标准做法（空间 × 时间两维），只是本项目原来只有时间那一维。
 *
 * ⚠ 相位增量对所有像素相同 ⇒ 相对偏移恒定 ⇒ 这套铺开**不会随时间退化**。
 * ⚠ 每颗灯仍然遍历全部 256 个相位（增量 149 与 256 互质），所以
 *    「亮的帧数 = 小数位」对**每一颗**仍是恒等式 —— 断言 #14 逐颗量均值，不受影响。 */
static void dither_seed(led_engine *e)
{
    size_t n = e->cfg.n_led ? e->cfg.n_led : 1;
    for (size_t p = 0; p < n; p++)
        e->dphase[p] = (uint8_t)(p * 256u / n);
}

/* ── 后处理链：**顺序不能改**，每一步的理由都在注释里（07 §3.5）────────────── */

static void postprocess(led_engine *e, uint8_t *rgb, uint8_t scene_bri, int animated)
{
    size_t m = e->cfg.n_led * 3;

    /* ① 亮度：场景亮度 × 全局上限，都在感知域做
     *    → 所以「50% 亮度」看起来真的是一半，而不是「几乎一样亮」 */
    unsigned k = (unsigned)scene_bri * (unsigned)e->global_brightness;   /* 0..65025 */
    for (size_t i = 0; i < m; i++)
        rgb[i] = (uint8_t)((unsigned)rgb[i] * k / 65025u);

    /* ② gamma（→ PWM 占空），动画态叠时域抖动
     *    WS2812B 的 PWM 是线性的，直接送感知值会「一半亮度看起来还是很亮」。
     *    gamma 后低端量化很凶（感知 10 → 占空 0），所以动画态把 16 位占空的低 8 位
     *    摊到后续帧，等效多 8 位分辨率。 */
    if (animated) {
        /* ⚠⚠ **三通道共用同一个阈值** —— A-8（2026-08-13）改掉的就是这里。
         *
         *  原来是每通道各自一条一阶 sigma-delta。时间平均是对的，但三条累加器
         *  **互不同步**，所以任一瞬间三通道的开/关是随机组合 —— 低亮度下人眼看到的
         *  不是那个橙色，而是品红/绿/蓝乱跳（负责人 2026-08-13 报的「低亮度闪彩色」）。
         *  实测 BOOT 场景 (255,150,64)@bri=20、γ=2.4：三通道占空 56.5%/13.7%/1.8%，
         *  600 帧里 **38 帧**的通道序是翻转的（某通道亮而 gamma16 更大的通道灭）。
         *
         *  改成有序抖动、三通道比**同一个**每像素阈值 t 之后，有一条可证的不变量：
         *      gamma16[a] ≥ gamma16[b]  ⟹  out_a ≥ out_b，**逐帧恒成立**
         *  （整数位不等时显然；整数位相等时小数位大的那个先过阈值）。于是瞬时色只会
         *  落在「朝目标色走」的那条斜坡上，永远跑不到别的色相。同样条件实测 inv=0。
         *
         *  相位增量 **149 与 256 互质** ⇒ 256 帧正好遍历全部 256 个相位 ⇒
         *  「亮的帧数 = 小数位」是恒等式，时间均值与原 sigma-delta 逐位相同
         *  （断言 #14 两种算法实测误差都是 0.0000）。**别换成偶数增量**（如 128）：
         *  那会让 #14 当场变红。
         *  → ../DECISIONS.md「A-8」、07 §3.5 ② 的 `⚠ 实现偏离` 标记 */
        for (size_t i = 0; i < m; i += 3) {
            uint8_t  t   = e->dphase[i / 3];
            uint16_t v[3];
            uint16_t hi  = 0;
            for (size_t c = 0; c < 3; c++) {
                v[c] = e->gamma16[rgb[i + c]];                    /* ≤65280 = 255<<8 */
                if (v[c] > hi) hi = v[c];
            }
            /* ⚠⚠ **低端不抖**（A-8 第二刀，2026-08-13 负责人看完实物后定）——
             *  抖动的闪烁频率是 `占空 × 帧率`。BOOT 场景每通道只有 1..12 LSB，
             *  占空 4% ⇒ 50 FPS 下每秒才亮 2 次，**这是 2 Hz 的明灭，不是抖动噪声**；
             *  要把它推过闪烁融合阈值需要约 1500 FPS，不现实。
             *  相位怎么排都救不了，两个方向都实测过、都被负责人当场否掉：
             *    · 全部像素同相位 → 整条同开同关，「呼吸过程中还是会闪烁」（原话）
             *    · 相位按像素铺开 → 整条总光通量稳了，但同一帧里各颗灯落在斜坡的
             *      不同点上 ⇒ **各颗灯颜色不一样**（视频 IMG_6038 抽帧实见
             *      粉/红/橙/奶白同时出现），「还是明显在闪」（原话）。
             *  根因是量化台阶（1 LSB）相对信号（1..12 LSB）太大，不是相位排布问题。
             *  所以整数位低于 LED_DITHER_MIN 时**不抖，直接四舍五入**（= 静态支路那套）：
             *  输出对恒定输入恒定 ⇒ 零闪烁；代价是低端有可见台阶（γ=2.4 下红通道
             *  整个呼吸周期 7 档），台阶是慢变化，比 2 Hz 明灭好得多。
             *  高端仍然抖：那里 ±1 LSB 只是 <6% 的相对变化，人眼看不出，
             *  而抖动能消掉渐变断层（COMET 尾巴、正常亮度的呼吸）——
             *  这正是抖动当初被引入的理由，别一并删掉。
             *
             *  ⚠ 分支按**像素**选（拿三通道的最大值判），不是按通道选：
             *    同像素三通道走同一个映射，才能保住「gamma16 大的通道输出不更小」
             *    这条不变量（#14 的色调子句量的就是它）。 */
            if ((hi >> 8) >= LED_DITHER_MIN) {
                for (size_t c = 0; c < 3; c++)
                    /* v16 最大时低 8 位为 0 ⇒ 加不上那个 1 ⇒ 不会溢出 255（文件头 ③） */
                    rgb[i + c] = (uint8_t)((v[c] >> 8) + ((v[c] & 0xFFu) > t ? 1u : 0u));
                e->dphase[i / 3] = (uint8_t)(t + 149u);
            } else {
                for (size_t c = 0; c < 3; c++)
                    rgb[i + c] = (uint8_t)((v[c] + 128u) >> 8);
            }
        }
    } else {
        /* ⚠ 静态态必须关抖动。主循环在静态场景降到 1 Hz，
         *    抖动相位每秒才走一步 → 变成肉眼可见的 1 Hz 闪烁，比不抖动更糟。
         *    静态色差 1/255 是看不出来的（抖动本来是为了消除渐变过程的断层）。 */
        for (size_t i = 0; i < m; i++)
            rgb[i] = (uint8_t)((e->gamma16[rgb[i]] + 128u) >> 8);       /* 四舍五入 */
        /* 清相位，下次进动画不带旧偏移。
         * ⚠ 这一句是 A-8 的一个已知「判据抓不到的改坏方式」：继续清那个已经没人写的
         *   derr 时，#15（静态态逐帧相同）仍然全绿，语义却已经错了。
         *   处置是**把 derr 字段整个删掉**（而不是留着不用）—— 于是漏改这一句直接是
         *   编译错误，比任何断言都硬。2026-08-13 变异实跑确认：
         *     ./led_effects.c:193: error: no member named 'derr' in 'led_engine'
         *   → 留着不用的字段就没有这道保护，别为了「省事」把 derr 加回来。
         * ⚠ 这里是 **dither_seed 而不是清零** —— 清零会让静态场景之后
         *   整条灯带的相位重新对齐，一进动画就又是「整条同开同关」。 */
        dither_seed(e);
    }

    /* ③ 每像素输出上限 —— 「不要比 pat 图案更亮」这条要求的唯一落点
     *    pat 的最亮像素是单通道满值（纯红 255,0,0 等），gamma 后占空和 = 255；
     *    那颗白的只有 64,64,64（占空和约 27）。所以上限取 sum(r+g+b) ≤ 255。
     *    三通道等比缩放 → 色调不变，只是整体压暗。
     *    放 gamma 之后，因为约束的是实际发光量而不是感知值。 */
    if (e->cfg.pixel_cap) {
        for (size_t i = 0; i < m; i += 3) {
            uint32_t s = (uint32_t)rgb[i] + rgb[i+1] + rgb[i+2];
            if (s > e->cfg.pixel_cap) {
                rgb[i]   = (uint8_t)((uint32_t)rgb[i]   * e->cfg.pixel_cap / s);
                rgb[i+1] = (uint8_t)((uint32_t)rgb[i+1] * e->cfg.pixel_cap / s);
                rgb[i+2] = (uint8_t)((uint32_t)rgb[i+2] * e->cfg.pixel_cap / s);
            }
        }
    }

    /* ④ 整条电流预算：供电保险，与 ③ 是两件事
     *    ③ 管「刺不刺眼」（每颗），④ 管「拉不拉垮 5V 轨」（整条）。
     *    满白每颗 60 mA = 每通道 20 mA。
     *    注意：③ 生效后 10 颗最坏也只有 10×20 = 200 mA，所以 ④ 在本 Demo 里永不触发，
     *    它是留给灯珠数增加的（60 颗 1.2 A、151 颗 3 A）。 */
    if (e->cfg.budget_mA) {
        uint32_t sum = 0;
        for (size_t i = 0; i < m; i++) sum += rgb[i];
        uint32_t mA = sum * 20u / 255u;
        if (mA > e->cfg.budget_mA)
            for (size_t i = 0; i < m; i++)
                rgb[i] = (uint8_t)((uint32_t)rgb[i] * e->cfg.budget_mA / mA);
    }
}

/* ── 初始化 ────────────────────────────────────────────────────────────────── */

void led_engine_init(led_engine *e, const led_config *cfg, uint32_t now_ms)
{
    memset(e, 0, sizeof *e);
    e->cfg = *cfg;

    /* dphase 是定长 LED_MAX_LED；n_led 超了就会越界写。夹住而不是静默截断渲染：
     * ledd 启动时另有一道 bufsiz 检查（07 §3.6），这里只保证引擎自己不炸。 */
    if (e->cfg.n_led > LED_MAX_LED) e->cfg.n_led = LED_MAX_LED;
    if (!(e->cfg.gamma > 0.0))      e->cfg.gamma = 2.2;   /* 0 / 负 / NaN 都走默认 */

    /* 上界 65280 = 255<<8，低 8 位留给抖动；写 65535 会让 acc>>8 溢出 255（本文件头 ③）。 */
    for (int i = 0; i < 256; i++)
        e->gamma16[i] = (uint16_t)(pow(i / 255.0, e->cfg.gamma) * 65280.0 + 0.5);

    dither_seed(e);              /* A-8：抖动相位按像素铺开，别让整条同开同关 */

    e->global_brightness = 255;

    /* 开机就是极暗暖白呼吸，**不是黑帧** —— 现场一眼能分清「App 没在管」和「板子挂了」
     * （07 §3.3 末尾）。base_t0_ms 由 boot_scene 设。 */
    led_engine_boot_scene(e, now_ms);

    e->overlay_t0_ms   = now_ms;
    e->last_cmd_ms     = now_ms;
    e->client_owns_base = 0;      /* 还没有客户端接管 */
    e->dirty            = 1;
}

/* ── 两层状态机 · 看门狗 · BOOT 场景（S4，07 §3.3 原样落地）─────────────────
 *
 * 时间一律 uint32_t 毫秒（CLOCK_MONOTONIC）。**所有时间差都写成 `(now - t0)`**
 * —— 无符号减法在 49.7 天回绕时仍然正确（断言 #20 里有一组回绕用例专门钉这条）。
 *
 * ── S4 · 2026-08-10 落盘的一个决定（../DECISIONS.md S4-1）──
 * §3.2 的头注释说 apply「失败时保证不改变任何状态」，而 §3.3 的代码把
 * `last_cmd_ms = now_ms` 放在 magic 校验之后、参数校验之前。两处**是打架的**，
 * 本实现照 §3.3 的代码走，并把语义钉成两级：
 *   · magic/ver 错  → 不是我们的客户端，**逐字节什么都不动**（连狗都不喂）。
 *   · magic/ver 对、参数错 → 客户端活着，**喂狗但不改任何场景状态**。
 * 看门狗量的是「App 还在不在」，不是「命令对不对」；一个连不上参数校验的客户端
 * 也是活着的客户端，让它把灯打回 BOOT 场景是错的。
 * 断言 #17/#18 因此写成两条：场景状态逐字节不变 **且** last_cmd_ms 确实被更新
 * —— 后半句是把这个行为钉死，不是放过它。
 */

/* v0.1 只实现 0..3。编号合法但本版没实现的（RAINBOW 等）走 LED_E_UNSUPPORTED，
 * 编号越界的走 LED_E_PARAM —— 客户端据此能分清「打错了」和「板子太老」。 */
static int fx_implemented(uint8_t fx)
{
    switch (fx) {
    case LED_FX_OFF:
    case LED_FX_SOLID:
    case LED_FX_BREATHE:
    case LED_FX_COMET:
        return 1;
    default:
        return 0;
    }
}

int led_engine_apply(led_engine *e, const struct led_msg *m, uint32_t now_ms)
{
    if (m->magic != LED_MAGIC || m->ver != LED_VER) return LED_E_MAGIC;
    e->last_cmd_ms = now_ms;                    /* 任何合法命令都喂看门狗 */

    switch (m->cmd) {
    case LED_CMD_PING:
    case LED_CMD_QUERY:
        return LED_E_OK;                        /* 应答由 ledd.c 组装 */

    case LED_CMD_BRIGHTNESS:
        e->global_brightness = m->brightness;
        e->dirty = 1; return LED_E_OK;

    case LED_CMD_LEVEL:
        e->level_target = m->level;             /* 不置 dirty，下一帧自然生效 */
        return LED_E_OK;

    case LED_CMD_OFF:
        e->overlay_active = 0;
        memset(&e->base, 0, sizeof e->base);
        e->base.magic = LED_MAGIC; e->base.ver = LED_VER;
        e->base.cmd = LED_CMD_SCENE; e->base.effect = LED_FX_OFF;
        e->base_t0_ms = now_ms; e->client_owns_base = 1;
        e->dirty = 1; return LED_E_OK;

    case LED_CMD_SCENE:
        if (m->effect >= LED_FX__COUNT)  return LED_E_PARAM;
        if (!fx_implemented(m->effect))  return LED_E_UNSUPPORTED;
        e->base = *m; e->base_t0_ms = now_ms;
        e->client_owns_base = 1; e->dirty = 1; return LED_E_OK;

    case LED_CMD_OVERLAY:
        if (m->effect >= LED_FX__COUNT)  return LED_E_PARAM;
        if (!fx_implemented(m->effect))  return LED_E_UNSUPPORTED;
        if (m->duration_ms == 0)         return LED_E_PARAM;
        e->overlay = *m; e->overlay_t0_ms = now_ms;
        e->overlay_active = 1; e->dirty = 1; return LED_E_OK;

    default: return LED_E_CMD;
    }
}

void led_engine_tick(led_engine *e, uint32_t now_ms, uint8_t *rgb)
{
    if (e->overlay_active &&
        (now_ms - e->overlay_t0_ms) >= e->overlay.duration_ms)
        e->overlay_active = 0;                  /* 到期回落 */

    const struct led_msg *m = e->overlay_active ? &e->overlay : &e->base;
    uint32_t t0            = e->overlay_active ? e->overlay_t0_ms : e->base_t0_ms;

    /* ⚠ base_t0_ms 在 overlay 起止时都不重置 —— 这就是「回落时呼吸相位连续」的全部实现
     *   （断言 #16）。谁想在这儿「顺手」把 base_t0_ms 归零，先去读 07 §3.3 末尾。 */
    render_fx(e, m, now_ms - t0, rgb);          /* 感知域 0..255 */
    postprocess(e, rgb, m->brightness, led_engine_is_animated(e));
    e->dirty = 0;
}

int led_engine_is_animated(const led_engine *e)
{
    if (e->overlay_active) return 1;            /* 有 overlay 挂着就必须按帧跑，
                                                   否则到期最多晚 1 秒才被发现 */
    switch (e->base.effect) {
    case LED_FX_OFF: case LED_FX_SOLID: return 0;
    default:                            return 1;
    }
}

int led_engine_watchdog(led_engine *e, uint32_t now_ms)
{
    if (!e->client_owns_base) return 0;                     /* 已经是 BOOT 态 */
    if ((now_ms - e->last_cmd_ms) < LED_WATCHDOG_MS) return 0;
    led_engine_boot_scene(e, now_ms);
    e->client_owns_base = 0; e->overlay_active = 0; e->dirty = 1;
    return 1;
}

/* BOOT 场景（开机 + 看门狗回落）：BREATHE / 0xFF9640 / brightness 60 /
 * period 3000 / param 135。**不是黑帧** —— 暗呼吸 = 板子活着但 App 没在管，
 * 现场一眼能分清是 App 挂了还是板子挂了（07 §3.3 末尾）。
 *
 * ── A-8 · 2026-08-13：brightness 20→60、param 30→135 ──────────────────────
 * 负责人报的「BOOT 场景整条都在闪」其实是**两个独立缺陷**，抖动只占一个：
 *   ① 色调乱跳  → 根因是三通道各自 sigma-delta，已在 postprocess ② 改掉。
 *   ② 整条真的灭 → 与抖动无关：BREATHE 波谷 × brightness 20 × γ 之后被压成 0。
 *      端到端实测（led_engine_tick，50 FPS，γ=2.4，4 个呼吸周期 600 帧）：
 *      **483 帧是全黑的，最长连黑 78 帧 = 1560 ms** —— 3 秒周期里有一半以上
 *      整条是真的灭着。这**直接违反本注释上一段**（「不是黑帧」是 07 §3.3 的语义），
 *      而且它在 A-8 之前就一直是这样，只是被当成「闪烁」报上来。
 *
 * 闸门（可推导，别靠试）：要让最暗的红通道**每帧**都至少 1 LSB，需要
 *      gamma16[param*bri/255] >= 256  ⟺  param*bri >= 255 * 255^(1-1/γ)
 *   γ=2.2 → 5355   γ=2.4 → 6630   γ=2.6 → 7905
 * ⚠ **只调 brightness 不可能达成**：param=30 时即使 bri=255 也只有 7650 < 7905，
 *   所以 param 必须一起动。取 60×135 = 8100 —— 三个 γ 全过（实测 0 黑帧 / 0 连黑），
 *   且是候选里**最暗**的一个，保住 07 §3.3「极暗」的原意。
 * ⚠ S14 调 γ 时若要改这两个常数，先过上面那道闸；γ=2.6 是最严的一档。
 *
 * ── A-9 · 2026-08-12：brightness 60→87（第二道闸，方向与上面那道相反）──────────
 * A-8 的代价是「低端只剩几个亮度档，呼吸有台阶感」。S14 把 γ 定到 2.6 之后实测
 * （探针直接跑 led_engine_tick，50 FPS，一个 3000 ms 周期 150 帧，数第 0 颗 R 通道的
 * 不同取值）：**bri=60 只有 6 档**。档数只能拿亮度换，没有别的杠杆。
 *
 * 第二道闸（上界，与 A-8 那道下界一起把 brightness 夹在中间）：
 *   **整数位 `gamma16[bri] >> 8` 一旦 ≥ LED_DITHER_MIN(16)，时域抖动就重新打开** ——
 *   那正是 A-8 ⑶ 修掉的机制。实测（param=135 固定）：
 *     γ=2.6： bri 60→6 档  70→8  80→12  **87→14（抖动仍关）**  88→15（抖动开）  100→20  120→30
 *     γ=2.4： bri 60→7 档  70→10 80→14  87→17（**抖动已开**）
 *   取 **87 = γ=2.6 下抖动仍关着的最高一档**，档数 6→14 翻一倍还多，且不把 A-8 修掉的
 *   抖动放回来。全部候选的黑帧数都是 0，A-8 那道下界不受影响（87×135=11745 ≫ 7905）。
 *
 * ⚠⚠ **87 与 γ=2.6 是绑死的，不是独立常数**：同样是 87，γ=2.4 就已经在抖了（实测），
 *   γ=2.2 更早（闸在 ~72）。**谁要把 run_demo.sh 的 gamma 调回 2.4 或更低，必须同时把
 *   这个 87 降回去**，否则 BOOT 会重新出现 A-8 报上来的那种低端闪烁。
 * ⚠ 亮度是负责人当场选的，而且他同时说了「不够暗」—— 这是**有意识地拿 07 §3.3 的
 *   「极暗」换台阶感**，不是没注意到。偏离标记已插在 07 §3.3。
 * → ../DECISIONS.md「A-8」「A-9」、07 §3.3 与 §3.5 的 `⚠ 实现偏离` 标记 */
void led_engine_boot_scene(led_engine *e, uint32_t now_ms)
{
    memset(&e->base, 0, sizeof e->base);
    e->base.magic  = LED_MAGIC;
    e->base.ver    = LED_VER;
    e->base.cmd    = LED_CMD_SCENE;
    e->base.effect = LED_FX_BREATHE;
    e->base.r = 0xFF; e->base.g = 0x96; e->base.b = 0x40;
    e->base.brightness = 87;      /* A-9：60 → 87（台阶感，见上面第二道闸）；A-8：20 → 60 */
    e->base.period_ms  = 3000;
    e->base.param      = 135;     /* A-8：30 → 135（呼吸下限，波谷不再被压成 0） */
    e->base_t0_ms      = now_ms;
}
