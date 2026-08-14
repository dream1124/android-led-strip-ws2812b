/* led_effects.h · 效果引擎的公共接口
 *
 * 正本规格：Implementation plan/07-实现规格.md §3.2（本文件与该节代码块逐行一致，
 * 只多了这段文件头注释）。效果数学见 07 §3.4，后处理链见 07 §3.5。
 *
 * 实现分两步落地：
 *   S3（本轮）：led_engine_init + 渲染层（OFF/SOLID/BREATHE/COMET）+ postprocess
 *   S4：       led_engine_apply / tick / is_animated / watchdog / boot_scene（07 §3.3）
 * 所以本头文件里有几个函数**当前还没有定义**，见 led_effects.c 末尾那段说明。
 *
 * 编译必须带 -std=c11（led_proto.h 里的 _Static_assert 要 C11）。
 */
#ifndef LED_EFFECTS_H
#define LED_EFFECTS_H
#include <stddef.h>
#include <stdint.h>
#include "led_proto.h"

#define LED_MAX_LED      256

/* 动画态时域抖动的**下限**（A-8 · 2026-08-13）：gamma 之后的整数位低于这个值就不抖，
 * 直接四舍五入。理由与实测在 led_effects.c 的 postprocess() ② 里，一句话是
 * 「抖动的明灭频率 = 占空 × 帧率，低端只有 2 Hz，人眼当成闪烁」。
 * 取 16 ⇒ 抖动只发生在 ±1 LSB 相对变化 <6% 的地方。 */
#define LED_DITHER_MIN   16
#define LED_WATCHDOG_MS  3000

typedef enum { LED_LAYOUT_STRIP = 0, LED_LAYOUT_RING = 1 } led_layout;

typedef struct {
    size_t     n_led;
    led_layout layout;
    double     gamma;
    uint32_t   budget_mA;        /* 整条电流预算 mA，0 = 不限 */
    uint16_t   pixel_cap;        /* 每像素输出上限 sum(r+g+b)，0 = 不限。默认 255 */
} led_config;

typedef struct {
    led_config cfg;              /* 启动后不变 */

    /* 两层场景 */
    struct led_msg base;
    struct led_msg overlay;
    uint32_t base_t0_ms;         /* overlay 期间继续走，保证回落无跳变 */
    uint32_t overlay_t0_ms;
    int      overlay_active;

    /* 全局与参数流 */
    uint8_t  global_brightness;  /* 默认 255 */
    uint8_t  level_target;
    float    level_smooth;

    /* 内部 */
    uint16_t gamma16[256];
    /* 动画态抖动的**每像素**相位（三通道共用一个 → 色调不跑偏，A-8 · 07 §3.5 ②）。
     * 只在整数位 ≥ LED_DITHER_MIN 时用得上（低端不抖，理由在 postprocess ② 里）。
     * 原来是 uint16_t derr[LED_MAX_LED*3]（每通道一条 sigma-delta 残差），
     * 三条累加器互不同步正是「低亮度闪彩色」的根因。→ ../DECISIONS.md「A-8」 */
    uint8_t  dphase[LED_MAX_LED];
    uint32_t last_cmd_ms;
    int      client_owns_base;   /* 0 = 当前是 BOOT 场景 */
    int      dirty;
} led_engine;

void led_engine_init(led_engine *e, const led_config *cfg, uint32_t now_ms);

/* 命令 → 状态。返回 enum led_err。失败时保证不改变任何状态。 */
int  led_engine_apply(led_engine *e, const struct led_msg *m, uint32_t now_ms);

/* 状态 → 像素（含后处理）。rgb 长度 n_led*3。 */
void led_engine_tick(led_engine *e, uint32_t now_ms, uint8_t *rgb);

/* 当前是否需要 50 FPS（否则主循环降到 1 Hz） */
int  led_engine_is_animated(const led_engine *e);

/* 看门狗。回落发生返回 1。 */
int  led_engine_watchdog(led_engine *e, uint32_t now_ms);

/* 极暗暖白呼吸：开机态 + 看门狗回落态 */
void led_engine_boot_scene(led_engine *e, uint32_t now_ms);
#endif
