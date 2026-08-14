# 03 · Android 侧接入、测试与风险

协议 → [01 §2](01-daemon-与协议.md)。效果与配色 → [02](02-灯效与场景映射.md)。

代码落点：`app/src/main/java/<包名>/led/`

```
LedSemantic.kt        语义枚举（场景代码只认这个）
LedScene.kt           效果 + 参数的数据类
LedTheme.kt           唯一配色/调参落点（内容见 02 §5）
LedProto.kt           32 字节编码，与 led_proto.h 逐字段对齐
LedTransport.kt        LocalSocket SEQPACKET + 重连 + 单写者
LedController.kt      语义级 API + NoopLedController
LedSceneCoordinator.kt 状态流 → 语义（含纯函数 resolveBase）
AppLedState.kt        ★ App 侧要实现的状态契约（见 §4.1）
LedModule.kt          Hilt 提供
```

**这一整包只依赖 `AppLedState` 一个接口**，不依赖 App 的任何具体模块。
换 App、换框架、换语音 SDK 都只需重新实现那个接口。

---

## 1. 分层职责

| 层 | 知道什么 | **不**知道什么 |
|---|---|---|
| 业务代码（ViewModel / Service） | 只负责把自己的状态写进 `AppLedState` | 灯效存在这件事 |
| `LedSceneCoordinator` | `AppLedState` 的流、优先级 | 颜色、字节、socket、业务模块 |
| `LedTheme` | 颜色、周期、亮度 | 状态、字节、socket |
| `LedController` | 语义 → `LedScene` → 协议调用 | 优先级、颜色 |
| `LedTransport` | 字节、socket、重连 | 语义、颜色 |

业务代码不出现 `led.` 调用是刻意的：灯效是**状态的投影**，不是动作。
在 `takePicture()` 里写一句"顺便点个灯"，第二个入口忘了写就出 bug；
让 Coordinator 订阅状态，则任何路径进入同一状态都必然有同一灯效。

---

## 2. 协议编码

```kotlin
// LedProto.kt —— 必须与 led_proto.h 逐字段对齐（01 §2.1）
internal object LedProto {
    const val MAGIC = 0xA5.toByte()
    const val VER   = 1.toByte()
    const val MSG_SZ = 32

    const val CMD_SCENE = 1; const val CMD_OVERLAY = 2; const val CMD_LEVEL = 3
    const val CMD_FRAME = 4; const val CMD_BRIGHTNESS = 5; const val CMD_OFF = 6
    const val CMD_PING  = 7; const val CMD_QUERY = 8

    private val seq = java.util.concurrent.atomic.AtomicInteger(0)

    fun encode(cmd: Int, s: LedScene?, level: Int = 0, wantAck: Boolean = false): ByteArray {
        val b = java.nio.ByteBuffer.allocate(MSG_SZ).order(java.nio.ByteOrder.LITTLE_ENDIAN)
        b.put(MAGIC); b.put(VER); b.put(cmd.toByte())
        b.put((if (s?.layer == Layer.OVERLAY) 1 else 0).toByte())
        b.putShort(seq.incrementAndGet().toShort())
        b.putShort((if (wantAck) 1 else 0).toShort())
        b.put((s?.effect?.id ?: 0).toByte())
        putRgb(b, s?.color ?: 0)          // r,g,b
        putRgb(b, s?.color2 ?: 0)         // r2,g2,b2
        b.put((s?.bri ?: 255).toByte())
        b.putShort((s?.periodMs ?: 0).toShort())
        b.putShort((s?.durationMs ?: 0).toShort())
        b.put((s?.repeat ?: 0).toByte())
        b.put(level.toByte())
        b.put((s?.dir ?: 0).toByte())
        b.put((s?.ease ?: 0).toByte())
        b.put((s?.param ?: 0).toByte())
        return b.array()                  // 剩余 7 字节 pad 天然为 0
    }

    private fun putRgb(b: java.nio.ByteBuffer, c: Int) {
        b.put((c ushr 16 and 0xFF).toByte()); b.put((c ushr 8 and 0xFF).toByte()); b.put((c and 0xFF).toByte())
    }
}
```

小端 + 定长，`ByteBuffer.allocate` 已经全零，所以 `pad` 不用显式写。

---

## 3. 传输层

```kotlin
// LedTransport.kt
internal class LedTransport(
    private val name: String,                 // 产品: "ledd"；开发: "/data/local/tmp/ledd.sock"
    private val namespace: LocalSocketAddress.Namespace,
    private val scope: CoroutineScope,
) {
    // 两条队列：命令绝不丢，音量只保留最新
    private val cmdCh   = Channel<ByteArray>(capacity = 64)
    private val levelCh = Channel<ByteArray>(Channel.CONFLATE)

    private var lastScene: ByteArray? = null      // 重连后要补发，见下
    private var lastOverlayFreeBrightness: ByteArray? = null
    @Volatile var connected = false; private set

    fun start() = scope.launch(Dispatchers.IO) {
        var backoffMs = 200L
        while (isActive) {
            try {
                LocalSocket(LocalSocket.SOCKET_SEQPACKET).use { sock ->
                    sock.connect(LocalSocketAddress(name, namespace))
                    connected = true; backoffMs = 200L
                    Log.i(TAG, "ledd connected")

                    // 关键：重连后补发当前状态。daemon 重启过的话它正显示 BOOT 呼吸，
                    // 而 App 以为还在 LISTENING —— 不补发就一直对不上。
                    lastOverlayFreeBrightness?.let { sock.outputStream.write(it) }
                    lastScene?.let { sock.outputStream.write(it) }

                    val reader = launch { drainAcks(sock) }   // 不读会把对端发送缓冲填满
                    val pinger = launch { while (isActive) { delay(1000); send(PING) } }
                    try {
                        while (isActive) {
                            val msg = select<ByteArray> {      // cmdCh 优先
                                cmdCh.onReceive { it }
                                levelCh.onReceive { it }
                            }
                            sock.outputStream.write(msg)       // 一次 write = 一个 SEQPACKET 包
                        }
                    } finally { reader.cancel(); pinger.cancel() }
                }
            } catch (e: IOException) {
                if (connected) Log.w(TAG, "ledd lost: ${e.message}")   // 只在状态翻转时打，不刷屏
            } finally { connected = false }
            delay(backoffMs); backoffMs = (backoffMs * 2).coerceAtMost(5_000L)
        }
    }

    fun sendCommand(bytes: ByteArray, remember: Boolean = false) {
        if (remember) lastScene = bytes
        cmdCh.trySend(bytes)          // 满了就丢；64 深度在正常场景下永远到不了
    }
    fun sendLevel(bytes: ByteArray) = levelCh.trySend(bytes)   // CONFLATE：只留最新
}
```

四个必须做对的点：

1. **一次 `write()` 写整条 32 字节，绝不套 `BufferedOutputStream`** ——
   它会把多条命令攒成一个包，对端一次 `recv()` 只拿到头 32 字节，其余静默消失。
2. **必须有 reader 协程 drain ack**，否则 daemon 的发送缓冲满了会阻塞它的 `poll` 循环。
3. **`levelCh` 用 `CONFLATE`**：音量是"当前值"语义，补发 200 ms 前的旧值只会让灯条看着有延迟。
4. **重连后补发 `lastScene` 和全局亮度**。daemon 崩溃重启或 OTA 后这是唯一的对齐手段。

### 3.1 降级：没有灯的设备不能崩

```kotlin
object NoopLedController : LedController {
    override fun apply(s: LedSemantic) = Unit
    override fun playOverlay(s: LedSemantic) = Unit
    override fun pushLevel(v: Float) = Unit
    override fun setGlobalBrightness(v: Int) = Unit
}
```

Hilt 里按 `BuildConfig.LED_ENABLED` 选实现；即使选了真实现，socket 连不上时
所有调用也只是 `trySend` 失败后丢弃 —— **不抛异常、不阻塞、不刷日志**。
在模拟器和普通手机上跑同一个 APK 必须完全正常。

`build.gradle.kts` 加：

```kotlin
buildConfigField("boolean", "LED_ENABLED", "true")
buildConfigField("String", "LED_SOCK", "\"/data/local/tmp/ledd.sock\"")  // 产品化后改 "ledd" + RESERVED
```

---

## 4. 优先级仲裁：唯一的纯函数

**整个方案里唯一需要"判断"的地方**。做成纯函数，优先级矩阵就能纯 JVM 单测，不用真机：

```kotlin
// base 层：由「状态」决定
internal fun resolveBase(
    lampOff: Boolean,          // 用户显式关灯
    net: NetPhase,             // NONE / WAITING / CONNECTING
    cam: CamPhase,             // NONE / PREVIEW / COUNTDOWN
    voice: VoicePhase,         // IDLE / LISTENING / THINKING / SPEAKING
): LedSemantic = when {
    lampOff                       -> LedSemantic.OFF            // ① 用户意志最高
    net == NetPhase.WAITING       -> LedSemantic.NET_WAITING     // ② 没网什么都干不了
    net == NetPhase.CONNECTING    -> LedSemantic.NET_CONNECTING
    cam == CamPhase.COUNTDOWN     -> LedSemantic.CAM_COUNTDOWN   // ③ 倒计时有时间压力
    cam == CamPhase.PREVIEW       -> LedSemantic.CAM_PREVIEW
    voice == VoicePhase.LISTENING -> LedSemantic.LISTENING        // ④ 语音链路
    voice == VoicePhase.THINKING  -> LedSemantic.THINKING
    voice == VoicePhase.SPEAKING  -> LedSemantic.SPEAKING
    else                          -> LedSemantic.IDLE
}
```

**base 来自状态流的 `combine`，overlay 来自事件流的 `merge`** —— 两条独立管线。
这个区分很重要：`WAKE`/`CAM_SHUTTER`/`ERROR`/`NET_OK` 都是"发生了一件事"，
不是"处于某状态"，用 `distinctUntilChanged` 的状态管线表达不了（同一个事件连发两次会被吃掉）。

```kotlin
@Singleton
class LedSceneCoordinator @Inject constructor(
    private val led: LedController,
    private val state: AppLedState,           // ★ 唯一的外部依赖，见 §4.1
    @LedScope private val scope: CoroutineScope,
) {
    fun start() {
        // ① base：状态 → 语义
        scope.launch {
            combine(state.lampOff, state.net, state.cam, state.voice, ::resolveBase)
                .distinctUntilChanged()
                .collect { led.apply(it) }
        }
        // ② overlay：事件 → 一次性动效
        scope.launch {
            state.events.collect { e ->
                led.playOverlay(when (e) {
                    LedEvent.WAKE    -> LedSemantic.WAKE
                    LedEvent.SHUTTER -> LedSemantic.CAM_SHUTTER
                    LedEvent.CAM_OK  -> LedSemantic.CAM_OK
                    LedEvent.CAM_FAIL-> LedSemantic.CAM_FAIL
                    LedEvent.NET_OK  -> LedSemantic.NET_OK
                    LedEvent.NET_FAIL-> LedSemantic.NET_FAIL
                    LedEvent.ERROR   -> LedSemantic.ERROR
                })
            }
        }
        // ③ 参数流：降到 25 Hz
        scope.launch {
            state.level.sample(40).collect { led.pushLevel(it) }
        }
        // ④ 夜间压暗
        scope.launch {
            while (isActive) {
                led.setGlobalBrightness(LedTheme.globalBrightness(LocalTime.now().hour))
                delay(60_000)
            }
        }
    }
}
```

Coordinator 挂在**常驻前台 Service 或 `Application`** 上，**不要挂 ViewModel** ——
灯效必须在界面不在前台、甚至没有 Activity 时照常工作（配网和待机就是这种情况）。

### 4.1 App 侧唯一要实现的契约

```kotlin
// AppLedState.kt —— 灯效层与 App 之间的全部耦合就这一个接口
interface AppLedState {
    // 状态流 → 决定 base 层（combine + distinctUntilChanged）
    val lampOff: StateFlow<Boolean>       // 用户显式关灯
    val net:     StateFlow<NetPhase>      // NONE / WAITING / CONNECTING
    val cam:     StateFlow<CamPhase>      // NONE / PREVIEW / COUNTDOWN
    val voice:   StateFlow<VoicePhase>    // IDLE / LISTENING / THINKING / SPEAKING

    // 事件流 → 决定 overlay（一次性，不能用状态流表达）
    val events:  Flow<LedEvent>           // WAKE / SHUTTER / CAM_OK / CAM_FAIL / NET_OK / NET_FAIL / ERROR

    // 参数流 → 喂 LEVEL / PULSE_LEVEL，原始采样率即可，Coordinator 自己降频
    val level:   Flow<Float>              // 0f..1f
}
```

各个流从哪来，取决于 App 自己的实现，典型判据：

| 流 | 典型来源 | 判据 |
|---|---|---|
| `voice = LISTENING` | VAD / ASR 模块 | 检出人声、尚未提交给后端 |
| `voice = THINKING` | 会话状态机 | 已提交、TTS 首包未到 |
| `voice = SPEAKING` | 音频播放器 | 正在播放 TTS |
| `cam` | 相机模块 | 取景中 / 倒计时中 |
| `net` | 配网模块 | 等待凭据 / 正在连 |
| `events` | 各模块的一次性回调 | 唤醒命中、快门、保存成功/失败、连上/连不上、连接异常 |
| `level` | 麦克风 RMS（倾听时）/ 播放器 chunk 振幅（播报时） | 见下方换算 |

```kotlin
/** RMS(dB) → 0..1。人说话大致落在 -45..-8 dB，超出夹紧。 */
fun dbToUnit(db: Float): Float = ((db + 45f) / 37f).coerceIn(0f, 1f)
```

**两个让 P2/P3 不被 App 进度卡住的做法：**

1. 先写一个 `FakeAppLedState`，用几个 `MutableStateFlow` 手动推状态，配一个调试面板或
   `adb shell am broadcast` 触发 —— 灯效链路可以在业务模块之前就完整验收。
2. `PULSE_LEVEL` 需要播放器振幅，如果播放器一时拿不到，就把 `SPEAKING` 从
   `PULSE_LEVEL` 换成 `BREATHE`（暖橙、period 1600）。**只改 `LedTheme.kt` 一行**，
   等有振幅源了再换回来。这是分层带来的直接好处。

---

## 5. 测试方案

### 5.1 主机侧（不接板子）

沿用该项目已有的自检风格（`selftest.c` 7 项 / `enc_test.c` 50 项）：

```bash
cc -Wall -Wextra -O2 -Istub -o led_fx_test led_fx_test.c led_effects.c -lm && ./led_fx_test
```

必须断言的项（这些都是纯函数，值得写死）：

| # | 断言 |
|---|---|
| 1 | `BREATHE` 在 `p=0` 等于 `param`（下限），`p=0.5` 等于 `brightness`（峰值） |
| 2 | `BREATHE` 相位连续：`p=0.999` 与 `p=0` 的差 < 2 LSB（回落不跳） |
| 3 | `COMET` 头位随 `p` 单调推进，绕一圈回到起点；`ring` 下 `dist(0, n-1) == 1` |
| 4 | `WIPE` 在 `t=duration` 恰好点亮 `n` 颗，`t=0` 点亮 0 颗 |
| 5 | `FLASH` 亮度对 `t` 单调递减，`t=duration` 时 < 5 LSB |
| 6 | `LEVEL` 条长 = `round(level/255·n)`，边界 0 和 255 精确 |
| 7 | `BLINK` 在 `duration = repeat×period` 内恰好亮 `repeat` 次 |
| 8 | gamma 表单调，`gamma16[0]==0`、`gamma16[255]>>8 == 255` |
| 9 | **抖动正确性**：固定输入连跑 256 帧，输出均值与 16 位目标的误差 < 1 LSB |
| 10 | 电流限幅：全白 `n=60` + `budget_mA=1000` 时缩放后实际估算 ≤ 1000 |
| 11 | overlay 到期后 base 的相位与"从未被覆盖"一致（时间基准没被暂停） |
| 12 | 未知 `cmd` / `magic` 错 / `duration_ms=0` 的 overlay 都被拒且不改状态 |

`ledd --sim` 用来肉眼过一遍 12 个原语和三个场景的完整时序（含回落）。

### 5.2 App 侧单测

`resolveBase()` 和 `dbToUnit()` 是纯函数，直接测优先级矩阵：
关灯压一切、配网压拍照、倒计时压语音、以及 `IDLE` 兜底。
再加一条：`LedProto.encode()` 产出长度恒为 32 且 `pad` 全零。

### 5.3 真机验证清单

| # | 步骤 | 预期 |
|---|---|---|
| 1 | 只起 `ledd`，不开 App | 暖白极暗呼吸（BOOT 态） |
| 2 | `ledcli` 逐个跑 12 原语 | 与 sim 一致；颜色在真板上定 |
| 3 | 开 App → 说唤醒词 | 白闪一下 → 转青色音量条，条长跟说话音量走 |
| 4 | 说完等回复 | 蓝紫彗尾持续转（**盯满 40 s 确认不卡不停**） |
| 5 | TTS 开始播 | 转暖橙 |
| 6 | 拔网线 / 停后端 | 红闪 2 次，之后回落 |
| 7 | `adb shell am force-stop <包名>` | **3 s 内回落到暖白暗呼吸**（看门狗） |
| 8 | `killall ledd` 再重开 | App 不崩；ledd 回来后**自动恢复到当前语义**（补发生效） |
| 9 | `ledcli bri 20` | 整体压暗，效果不变 |
| 10 | 快门白闪连按 10 次 | 板子不复位、灯带不闪断（电流余量） |
| 11 | 挂机 30 min | 无渐变漂移、无内存增长（`dumpsys meminfo` / `ps -o rss`） |
| 12 | 切 SELinux Enforcing | 全部重跑一遍；`dmesg | grep avc` 无 denied |

第 4、7、8、12 条是最容易漏也最容易出事的四条：**长时间思考态、App 死亡、daemon 死亡、
SELinux 转 Enforcing**。前三条决定现场能不能判断故障在哪，第四条决定产品镜像上灯效还在不在。

---

## 6. 风险清单

| 风险 | 影响 | 处置 |
|---|---|---|
| **SELinux 转 Enforcing 后 socket 连不上** | 灯效全失效，且现在 Permissive 完全掩盖 | 在 P3 跑通后立刻收集 AVC（[01 §3](01-daemon-与协议.md)），别留到最后 |
| 拍照白闪拉垮 5 V 轨 | 板子复位 | `budget_mA` 按实际供电设 + 头部 1000 µF；灯珠数变化要重算 |
| 10 颗做旋转/进度分辨率低 | 效果不好看，语义不清 | 优先用颜色和亮度表达状态，别依赖空间位置；`RAINBOW` hue 跨度收窄 |
| 灯带布局（环/条）未定 | 彗尾/擦除有接缝 | `--layout` 参数，先按 `strip` |
| App 被杀灯停在最后一帧 | 现场分不清是谁挂了 | 看门狗 3 s 回落暗呼吸（不是黑帧） |
| daemon 重启后与 App 状态不一致 | 灯效停在 BOOT | 重连补发 `lastScene`（[§3](#3-传输层) 第 4 点） |
| `ledcli` 和 App 同时写 | 互相覆盖 | 后到覆盖是设计如此；调参时先停 Coordinator |
| 灯珠数超 151（n8 / bufsiz 4096） | `-EMSGSIZE` | 换 n3（到 433 颗）或内核命令行 `spidev.bufsiz=65536` |
| gamma 低端量化断层 | 极暗呼吸一段段跳 | 时域抖动（[01 §1.2](01-daemon-与协议.md)）；主机测第 9 条守住 |
| 夜间刺眼 | 产品可用性问题 | `globalBrightness(hour)`；**压亮度不换效果** |
| MOSI 帧间浮空（已知未根治） | 偶发首颗错色 | 每帧前置 RESET 已兜底 + 静态场景保留 1 Hz 刷新自愈；硬件加 10 kΩ 下拉 |

---

## 7. 别这么做（照做会踩的坑）

- **不要在 App 里 50 FPS 发帧** —— Doze/GC/后台限流会让动画抽搐，App 一死灯就不灭。
- **不要用 `BufferedOutputStream` 包 SEQPACKET** —— 会合包，对端只收到第一条。
- **不要给 `untrusted_app` 开 `spidev_device` 权限** —— 等于任何装上来的 App 都能操灯。
- **不要把一帧拆成两次 `ioctl`** —— 间隔 135.9 µs 就超经典 RESET 门限，会被截断
  （[../rk3576_ws2812b.md §6](../rk3576_ws2812b.md)）。
- **不要去掉后置 RESET 省时间** —— 它负责本帧立即锁存（[README 时序预算](README.md#时序预算50-fps-有多余裕)）。
- **不要在 signal handler 里发黑帧** —— `ioctl` 不是异步信号安全的；置标志位回主循环发。
- **不要在 daemon 和 App 两边都做优先级仲裁** —— 两个状态机会打架，仲裁只留 `resolveBase()`。
- **不要在业务代码里直接调 `led.xxx`** —— 灯效是状态的投影；漏一个入口就出不一致。
- **不要为了 50 FPS 给 daemon 上 SCHED_FIFO** —— 帧内连续性由 DMA 保证，
  帧率抖动只影响动画平滑度，不会造成错位或闪烁。
