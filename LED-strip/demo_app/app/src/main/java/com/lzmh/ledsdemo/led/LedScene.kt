/*
 * LedScene.kt · App 侧的场景数据模型（纯数据，无 I/O、无 Android 依赖）
 *
 * S9 · 2026-08-11。正本规格：Implementation plan/07 §4.1。
 *
 * `LedEffect.wire` / `Layer.wire` 必须与 led_proto.h 的 enum led_fx / LED_LAYER_* 一致
 * （07 §2.1）。这两个 wire 值是唯一会上线的东西，改动等于改协议 —— 先问人。
 */
package com.lzmh.ledsdemo.led

enum class Layer(val wire: Int) { BASE(0), OVERLAY(1) }

/** wire 值必须与 led_proto.h 的 enum led_fx 一致 */
enum class LedEffect(val wire: Int) { OFF(0), SOLID(1), BREATHE(2), COMET(3) }

data class LedScene(
    val effect: LedEffect,
    val layer: Layer = Layer.BASE,
    val color: Int = 0,            // 0xRRGGBB
    val color2: Int = 0,
    val bri: Int = 255,
    val periodMs: Int = 0,
    val durationMs: Int = 0,       // OVERLAY 必须 > 0
    val repeat: Int = 0,
    val param: Int = 0,
    val dir: Int = 0,
    val ease: Int = 0,
)

enum class ConnState { DISCONNECTED, CONNECTED }

data class ConnInfo(
    val state: ConnState = ConnState.DISCONNECTED,
    val nLed: Int = 0,
    val enc: String = "",
    val layout: String = "",
) {
    /** 界面上那行字 */
    val label: String get() = when (state) {
        ConnState.DISCONNECTED -> "未连接"
        ConnState.CONNECTED    -> "已连接 · $nLed 颗 · $enc"
    }
}
