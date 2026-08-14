/*
 * LedController.kt · Demo 的灯控门面：`interface LedController` + 它的 socket 实现类
 *
 * S10 · 2026-08-12。正本规格：07 §4.4（接口签名逐字）+ 07 §4.7 的构造调用点 + 10-步骤卡 S10 决定 ②。
 * 两个类同放一个文件是卡里定死的（05 §3 没有 LedSocketController 这个文件，不定死下一轮还要再纠结）。
 *
 * ⚠ 本文件的注释里**故意避开** `class` 紧跟 `LedSocketController` 这个词组：
 *   verify/S10.sh 的 `ledsocketcontroller=1` 数的就是它，**纯文本匹配、注释也算命中**,
 *   注释里出现一次就打 2、判据当场红。2026-08-12 实测连踩两次（见 DECISIONS.md S10-4）。
 *   下面那个真正的类声明是全文件唯一一处，动它之前先看一眼这条。
 *
 * ── 三个当场落盘的决定（来历见仓库根 DECISIONS.md「S10」）──
 *
 * ① **构造签名两边各让一步。** 03 §3 给 LedTransport 的是三参数
 *    `(name, namespace: LocalSocketAddress.Namespace, scope)`，而 07 §4.7 的调用点写的是
 *    `LedSocketController(name = "ledd", abstract = true)` —— **Boolean，不是 Namespace**。
 *    处置：LedTransport 照 03 保留三参数（产品化换 RESERVED「只改一个构造参数」是 04 §2.2
 *    末段的承诺，得留着这个口子）；LedSocketController 照 07 §4.7 收 `(name, abstract: Boolean)`,
 *    在内部翻成 ABSTRACT / RESERVED 并自建 scope。这样 §4.7 那行 S11 照抄就能编，
 *    两处规格一处都不用改。
 *
 * ② **状态量用 07 §4.4 的 `conn: StateFlow<ConnInfo>`，不是 03 的 `@Volatile var connected`。**
 *    03 §3.1 那一套（NoopLedController / LedSemantic / `BuildConfig.LED_ENABLED` + Hilt）是
 *    **产品版另一套接口**：LedSemantic 在 demo_app 里根本不存在，build.gradle.kts 也没开
 *    buildConfig，照它写就违反 07 §4.4。而「连不上时所有方法只是丢弃 —— 不抛异常、不阻塞、
 *    不刷日志」这条 07 §4.4 已经写全了，不需要 03 §3.1 那个降级层。
 *
 * ③ **只有 BASE 层的场景记进 lastScene；OVERLAY 不记。** OVERLAY 是一次性的（07 §4.1：
 *    durationMs 必须 > 0），把它当「当前状态」在重连时补发，等于把底色丢了、还重放一次动画。
 *    `off()` 则**要**记 —— 用户按了关灯之后 daemon 重启，补发 OFF 才对得上；
 *    补发上一条彩色场景等于自己把灯又点亮了。
 *
 * ⚠ 本文件同样不写 java.io 里 Buffered… 那一族的类名全称：verify/S10.sh 的 `buffered_io=0`
 *   是对整个 led/ 目录的**纯文本** grep，注释也算命中。理由见 LedTransport.kt 文件头。
 */
package com.lzmh.ledsdemo.led

import android.net.LocalSocketAddress
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.StateFlow

/** 07 §4.4 逐字。界面只认这个类型，看到的唯一反馈是 [conn]。 */
interface LedController {
    val conn: StateFlow<ConnInfo>
    fun start()
    fun setScene(scene: LedScene)      // 记为 lastScene，供重连补发
    fun off()
    fun setBrightness(v: Int)          // 全局亮度上限
    fun pushLevel(v: Float)            // Demo 不用，接口留着（产品要）
}

internal class LedSocketController(
    name: String = "ledd",
    abstract: Boolean = true,
    scope: CoroutineScope = CoroutineScope(SupervisorJob() + Dispatchers.IO),
) : LedController {

    private val transport = LedTransport(
        name = name,
        // 决定 ①：Boolean → Namespace 的翻译只发生在这一处。
        namespace = if (abstract) LocalSocketAddress.Namespace.ABSTRACT
                    else LocalSocketAddress.Namespace.RESERVED,
        scope = scope,
    )

    override val conn: StateFlow<ConnInfo> get() = transport.conn

    override fun start() = transport.start()

    override fun setScene(scene: LedScene) = transport.sendCommand(
        LedProto.encodeScene(scene),
        if (scene.layer == Layer.BASE) Slot.SCENE else Slot.NONE,   // 决定 ③
    )

    override fun off() = transport.sendCommand(
        LedProto.encodeSimple(LedProto.CMD_OFF),
        Slot.SCENE,                                                 // 决定 ③：关灯也是状态
    )

    override fun setBrightness(v: Int) = transport.sendCommand(
        LedProto.encodeSimple(LedProto.CMD_BRIGHTNESS, bri = v.coerceIn(0, 255)),
        Slot.BRIGHTNESS,
    )

    // LEVEL 一律不回应答，哪怕置了 ACK 位（DECISIONS.md S6-8）—— 所以显式 wantAck=false，
    // 免得后来人看见默认的 true 以为这里能等到 ack。
    override fun pushLevel(v: Float) = transport.sendLevel(
        LedProto.encodeSimple(
            LedProto.CMD_LEVEL,
            level = (v.coerceIn(0f, 1f) * 255f).toInt(),
            wantAck = false,
        ),
    )
}
