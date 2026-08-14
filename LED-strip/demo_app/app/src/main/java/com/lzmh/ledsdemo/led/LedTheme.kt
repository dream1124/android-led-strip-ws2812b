/*
 * LedTheme.kt · 唯一的调参落点 + 夜间压暗规则（纯函数，可单测）
 *
 * S9 · 2026-08-11。正本规格：Implementation plan/07 §4.5。
 *
 * ⚠ **本文件是刻意从原 T8b 挪到 S9 的**（10-步骤卡 S9）：它是纯函数、单测断言 #9–11 只碰它,
 *   捆在 LedTransport 那步（S10）会被 Transport 的编译错误连坐。**别又挪回去。**
 *
 * ⚠ 下面的颜色/周期/param 原是**起点值**，**S14 · 2026-08-12 已在真板上定案**（带 `// 定案 20…`
 *   的行就是定案值，改动前先看 ../../../../../../../../DECISIONS.md「S14」的原始编号记录）。
 *   `#FFFFFF` 在 WS2812B 上会偏绿偏冷，所以暖白要写成 0xFFB060 这种看着很夸张的值才对。
 *
 * ⚠ **BREATHE 的 param（谷值下限）不是口味，是有闸门的**：daemon 起在 `--gamma 2.6`
 *   （定案值，落点在 scripts/run_demo.sh 的启动行，不在本文件——32 字节协议里没有这个字段）。
 *   A-8 之后低端不再时域抖动 ⇒ 波谷要么亮要么是**真黑**，闸门是 `param × bri / 255 ≥ 24`。
 *   现值 `param=60 · bri=255` ⇒ v=60，落在输出档 5，远高于闸门。
 *   **把 param 调到 40 以下、或把 bri 压到 170 以下，呼吸波谷就会变成真黑**（负责人实测：
 *   档 2 与档 0 看得出，档 1 与档 0 看不出）。夜间规则把 bri 钳到 20 时波谷必黑，那是设计如此。
 */
package com.lzmh.ledsdemo.led

enum class DemoEffect(val label: String) {
    SOLID("常亮灯"), BREATHE("呼吸灯"), MARQUEE("跑马灯")
}

object LedTheme {
    // 亮度上限由 daemon 的 pixel_cap 统一执行（默认 255 = pat 图案最亮像素，见 07 §3.5 ③），
    // 所以这里一律给 255，不在 App 侧另设一套上限 —— 两处都限会很难对账。
    private const val SOLID_BRI = 255   // 定案 2026-08-12 · solid #3 就是在满亮下看的

    // ---- 夜间压暗（08 §6 决定要做）----
    const val NIGHT_BRI   = 20      // 夜间全局亮度上限
    const val NIGHT_START = 22      // 22:00 起
    const val NIGHT_END   = 7       // 07:00 止

    /** 纯函数，可单测。nightMode 是界面上的手动开关，与时间规则走同一条压制路径。 */
    fun globalBrightness(hour: Int, userBri: Int, nightMode: Boolean): Int =
        if (nightMode || hour >= NIGHT_START || hour < NIGHT_END) minOf(userBri, NIGHT_BRI)
        else userBri

    // S14 · 2026-08-12 定案：负责人在真板上逐组报编号，原始记录在 DECISIONS.md（solid #3 /
    // breathe #3 / comet #1）。⚠ breathe 那一组的候选表当轮换过一次，编号 #3 指的是**新表**。
    fun scene(e: DemoEffect): LedScene = when (e) {
        DemoEffect.SOLID   -> LedScene(LedEffect.SOLID,  color = 0xFFB060, bri = SOLID_BRI)   // 定案 2026-08-12 · solid #3
        DemoEffect.BREATHE -> LedScene(LedEffect.BREATHE, color = 0xFFB060, bri = 255,        // 定案 2026-08-12 · breathe #3
                                       periodMs = 4000, param = 60)                          // 定案 2026-08-12 · 谷值下限 60，见文件头闸门
        DemoEffect.MARQUEE -> LedScene(LedEffect.COMET,  color = 0x00D0FF, color2 = 0x000000, // 定案 2026-08-12 · comet #1
                                       bri = 200, periodMs = 1200, param = 4)                // 定案 2026-08-12 · 尾长 4
    }
}
