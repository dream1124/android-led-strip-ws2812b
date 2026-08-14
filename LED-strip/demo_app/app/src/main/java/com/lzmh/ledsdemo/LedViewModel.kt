/*
 * LedViewModel.kt · UiState ←→ LedController（开关 / 三选一 / 亮度 / 夜间模式 / 连接状态）
 *
 * S11 · 2026-08-12。正本规格：Implementation plan/07 §4.6 + 05 §3.1。
 *
 * ── 三个当场落盘的决定（来历见仓库根 DECISIONS.md「S11」）──
 *
 * ① **本文件在根包 `com.lzmh.ledsdemo`，不在 `led/` 子包。** 10-步骤卡 S11 写的是
 *    `led/LedViewModel.kt`，与 05 §3 的文件清单打架 —— 后者把它列在根、且「产品复用」列
 *    写的是**否（Demo 专有）**，那句「`led/` 包共约 445 行，**全部是产品代码**」的行数
 *    也不含这 90 行。`led/` = 产品可原样搬走的部分，是个有内容的边界，照 05 §3。
 *    （卡里那一行已同步改正，注明日期。）
 *
 * ② **`setBrightness` 加了一道「值没变就不发」的闸。** Slider 拖动一次会触发几十上百次
 *    `onValueChange`，而 07 §4.6 的原写法是每次都 `pushBrightness()`。整数值没变时那条
 *    `CMD_BRIGHTNESS` 是纯冗余 —— `cmdCh` 只有 64 深度（03:95），拖满一屏就能把它挤爆、
 *    连带把 PING 挤掉。**这是收窄不是改语义**：值真变了照发，夜间开关/每分钟 tick 那条
 *    路径一个字没动（它们必须无条件发，因为 22:00 一过同一个 userBri 要压到 20）。
 *
 * ③ **每分钟 tick 与 conn 订阅各起一个 `viewModelScope.launch`。** 07 §4.6 把它们写成了
 *    两个 `init {}` 块（Kotlin 合法，按声明序合并），这里合成一个 init 两条 launch，
 *    行为一致、少一处让人以为「后面那个 init 覆盖了前面那个」的误读。
 *
 * ⚠ 关灯发 `CMD_OFF`，**不是把亮度调到 0**（07 §4.6 末段 / 05 §3.1 第一条）：
 *   OFF 才真的清两层并停在黑帧，亮度归零仍在按 1 Hz 刷帧，语义也不对。
 *
 * ⚠ 本文件里不许留 TODO 哨兵（`TODO` 紧跟左括号那种写法）—— `verify/S11.sh` 的 `todo=0`
 *   扫的是整个 `app/src/main/java/com/lzmh/ledsdemo/`，**纯文本、注释也算命中**,
 *   所以这条警告本身也得绕开那个词组（2026-08-12 实测踩过，`todo` 当场变 2）。
 */
package com.lzmh.ledsdemo

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.lzmh.ledsdemo.led.ConnInfo
import com.lzmh.ledsdemo.led.DemoEffect
import com.lzmh.ledsdemo.led.LedTheme
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.time.LocalTime

/** 05 §3.1 / 07 §4.6 逐字（`nightMode` 来自 08 §6）。 */
data class UiState(
    val on: Boolean = false,
    val effect: DemoEffect = DemoEffect.BREATHE,
    val brightness: Int = 255,           // 用户滑块值
    val nightMode: Boolean = false,      // 手动夜间开关（08 §6）
    val conn: ConnInfo = ConnInfo(),
)

class LedViewModel : ViewModel() {          // 无参构造，用默认工厂
    private val led = Led.controller        // §4.7 的进程级单例；取它就触发 lazy + start()
    private val _ui = MutableStateFlow(UiState())
    val ui: StateFlow<UiState> = _ui.asStateFlow()

    init {
        // 连接状态是功能件不是装饰（05 §3.1 / 07 §4.7）：daemon 没起来时所有操作静默丢弃,
        // 界面不显示的话会被误判成灯效写错了。
        viewModelScope.launch { led.conn.collect { c -> _ui.update { it.copy(conn = c) } } }
        // 自动规则的每分钟 tick —— 跨过 22:00 时用户没操作也得压暗（07 §4.6）。
        viewModelScope.launch {
            while (isActive) {
                pushBrightness()
                delay(TICK_MS)
            }
        }
    }

    fun setOn(on: Boolean) {
        _ui.update { it.copy(on = on) }
        pushScene()
    }

    fun setEffect(e: DemoEffect) {
        _ui.update { it.copy(effect = e) }
        pushScene()
    }

    fun setBrightness(v: Int) {
        val clamped = v.coerceIn(0, 255)
        if (clamped == _ui.value.brightness) return    // 决定 ②：值没变就不发
        _ui.update { it.copy(brightness = clamped) }
        pushBrightness()
    }

    fun setNightMode(v: Boolean) {
        _ui.update { it.copy(nightMode = v) }
        pushBrightness()
    }

    private fun pushScene() {
        val s = _ui.value
        if (s.on) led.setScene(LedTheme.scene(s.effect)) else led.off()
    }

    /** 滑块、夜间开关、每分钟 tick 都走这里 —— 手动开关与时间规则用同一条压制路径。 */
    private fun pushBrightness() {
        val s = _ui.value
        led.setBrightness(
            LedTheme.globalBrightness(LocalTime.now().hour, s.brightness, s.nightMode)
        )
    }

    private companion object {
        const val TICK_MS = 60_000L     // 07 §4.6：每分钟一次
    }
}
