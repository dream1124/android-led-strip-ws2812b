/*
 * LedTransport.kt · App ↔ ledd 的 unix socket 传输层（连接、重连、发送、drain 应答）
 *
 * S10 · 2026-08-12。正本规格：Implementation plan/07 §4.3 + 03 §3（唯一一份完整骨架）+ 04 §2.2。
 *
 * ── 四个当场落盘的决定（来历见仓库根 DECISIONS.md「S10」）──
 *
 * ① 地址是**抽象命名空间**里的 "ledd"，不是文件路径。03 §3 那行注释写的
 *    「开发: /data/local/tmp/ledd.sock」对本项目是错的：落地的 daemon 走
 *    `sun_path[0]='\0'`（ledd.c:243-246），默认名就是 "ledd"（ledd.c:436），
 *    板子上实际起的是 `ledd --abstract ledd`（scripts/run_demo.sh:47）——
 *    **那个 .sock 文件根本不存在**。照文件路径写的话 verify/S10.sh 四条判据**全部照绿**
 *    （弱验收只编译 + 结构 grep，一个 socket 都不连），一直到 S13 上板才炸，
 *    表现是 06 §8 那条「App 点按钮没反应，也不报错」—— 最难查的那类。
 *    正本三处：07 §4.3 差异表右列 / 04 §2.2 末段 / 10-步骤卡 S10 决定 ②。
 *
 * ② `ConnState.CONNECTED` **只在 QUERY 的 32 字节 led_info 解出来之后**才发布，
 *    socket 连上不算。07 §4.3 末句原话是「连上以后立刻发一条 CMD_QUERY，用应答填 ConnInfo」,
 *    这是它的字面读法。反过来做（连上就置 CONNECTED、nLed 先填 0）会让界面先闪一下
 *    「已连接 · 0 颗 · 」—— 正是 S9 决定 ① 要防的「可信的假数字」。
 *    代价：万一 info 一直不来，界面停在「未连接」。那是**响亮**的失败，比假数字好查。
 *    socket 本身的活/死另用私有 `socketUp` 记，只服务于「日志只在状态翻转时打一次」（07 §4.4）。
 *
 * ③ reader 必须按 `read()` 的**实际返回长度**切片，再交给 `decodeInfo`。
 *    `led_ack.n_led` 的偏移恰好也是 6（led_proto_offsets.txt:34），前两字节同样是
 *    magic/ver（ledd.c:394-395）—— 把整个缓冲区原样传进去，一条 8 字节 ack 会通过
 *    magic/ver 闸、从偏移 6 读出一个碰巧正确的 nLed、enc/layout 从零填充解成空串，
 *    界面就显示「已连接 · 10 颗 · 」。`decodeInfo` 的长度闸（LedProto.kt:103）只有拿到
 *    真长度才有意义。而 ack 是**必然**会来的：S9 的 encodeScene/encodeSimple 默认
 *    wantAck=true（LedProto.kt:68/:80），daemon 对除 LEVEL 外的每条都回 8 字节 ack
 *    （ledd.c:387-393）。
 *
 * ④ `select` 里 cmdCh 写在前面**不等于它优先**：kotlinx.coroutines 1.7.0 重写过 select 的
 *    实现，「书写顺序靠前的 clause 优先」不是文档保证的性质（03:120 那句注释是断言，不是依据）。
 *    Demo 根本不发 level（07 §4.4 明写 pushLevel 是「Demo 不用，接口留着」），
 *    所以这一轮不构成实际风险，照 03 §3 原样写。
 *    **产品化要真的强序，得改成先 `cmdCh.tryReceive()`、空了才 `select`。**
 *
 * ⚠ 绝不套缓冲流（java.io 里 Buffered… 那一族）—— SEQPACKET 一次 `write()` = 一条消息，
 *   套上去会合包；而 daemon 把一次 `recv` 的结果**按 32 字节整块切、不做跨 recv 重组**
 *   （DECISIONS.md S7-1），收到 40 字节就是「处理 1 条 + 丢掉 8 字节零头」。
 *   出处 01:140-144 / 03:145 / 03:373 / 06:374 / 07:862。
 *   守它的是 verify/S10.sh 的 `buffered_io=0`，而那条 grep 是**纯文本、注释也算命中** ——
 *   所以本文件通篇不写那两个类名的全称。
 *
 * ⚠ 03 §3 写的 `Channel.CONFLATE` 没有这个常量，真名是 `Channel.CONFLATED`
 *   （kotlinx.coroutines 1.7.3 的 Channel.Factory）。文档笔误，不算实现偏离。
 */
package com.lzmh.ledsdemo.led

import android.net.LocalSocket
import android.net.LocalSocketAddress
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.selects.select
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream

/** 重连补发时这条命令占哪一格（07 §4.3 第 4 点 / 03:113-114：先亮度后场景）。 */
internal enum class Slot { NONE, SCENE, BRIGHTNESS }

internal class LedTransport(
    private val name: String,
    private val namespace: LocalSocketAddress.Namespace,
    private val scope: CoroutineScope,
) {
    // 两条队列：命令绝不丢，音量只保留最新（03:95-96）
    private val cmdCh = Channel<ByteArray>(capacity = CMD_DEPTH)
    private val levelCh = Channel<ByteArray>(Channel.CONFLATED)

    @Volatile private var lastScene: ByteArray? = null
    @Volatile private var lastBrightness: ByteArray? = null

    /** socket 层的活/死。只用来决定「日志打不打」，不是界面状态 —— 见决定 ②。 */
    @Volatile private var socketUp = false

    private val _conn = MutableStateFlow(ConnInfo())
    val conn: StateFlow<ConnInfo> = _conn.asStateFlow()

    private var loop: Job? = null

    /** 幂等：重复调用只起一个连接循环。 */
    fun start() {
        if (loop != null) return
        loop = scope.launch(Dispatchers.IO) { connectLoop() }
    }

    /**
     * 发一条 32 字节命令。[remember] 决定它是否被记下供重连补发。
     * 连不上时 [cmdCh] 会攒着，攒满 64 条就丢 —— 不抛、不阻塞、不刷日志（07 §4.4）。
     */
    fun sendCommand(bytes: ByteArray, remember: Slot = Slot.NONE) {
        when (remember) {
            Slot.SCENE -> lastScene = bytes
            Slot.BRIGHTNESS -> lastBrightness = bytes
            Slot.NONE -> Unit
        }
        cmdCh.trySend(bytes)
    }

    /** 音量是「当前值」语义：CONFLATED，只留最新（03 §3 第 3 点）。 */
    fun sendLevel(bytes: ByteArray) {
        levelCh.trySend(bytes)
    }

    private suspend fun CoroutineScope.connectLoop() {
        var backoffMs = BACKOFF_MIN_MS
        while (isActive) {
            try {
                LocalSocket(LocalSocket.SOCKET_SEQPACKET).use { sock ->
                    sock.connect(LocalSocketAddress(name, namespace))
                    socketUp = true
                    backoffMs = BACKOFF_MIN_MS          // 连上就清零（03:108）
                    Log.i(TAG, "ledd connected")        // 只在翻转时打（07 §4.4 / 03:129）

                    // 不读会把 daemon 的发送缓冲填满、阻塞它的 poll 循环（07 §4.3 第 2 点）,
                    // 所以 reader 要先于任何 write 起来。
                    val reader = launchReader(sock.inputStream)
                    val out: OutputStream = sock.outputStream   // 直接写，不包任何东西

                    // 补发：先亮度后场景（03:113-114）。daemon 重启过的话它正显示 BOOT 呼吸,
                    // App 却以为还在上一个场景，不补发就一直对不上（07 §4.3 第 4 点）。
                    lastBrightness?.let { out.write(it) }
                    lastScene?.let { out.write(it) }
                    // QUERY 放在补发之后：这样应答量到的是补发后的状态，而不是补发前的。
                    out.write(LedProto.encodeSimple(LedProto.CMD_QUERY))

                    val pinger = launch {
                        while (isActive) {
                            delay(PING_MS)
                            cmdCh.trySend(ping())       // 走同一条队列，不并发写同一个流
                        }
                    }
                    try {
                        while (isActive) {
                            val msg = select<ByteArray> {   // 决定 ④：书写顺序 ≠ 优先级
                                cmdCh.onReceive { it }
                                levelCh.onReceive { it }
                            }
                            out.write(msg)                 // 一次 write = 一个 SEQPACKET 包
                        }
                    } finally {
                        reader.cancel(); pinger.cancel()
                    }
                }
            } catch (e: IOException) {
                if (socketUp) Log.w(TAG, "ledd lost: ${e.message}")   // 只在翻转时打，不刷屏
            } finally {
                socketUp = false
                _conn.value = ConnInfo()    // 回 DISCONNECTED，nLed/enc/layout 一并清掉
            }
            delay(backoffMs)
            backoffMs = (backoffMs * 2).coerceAtMost(BACKOFF_MAX_MS)   // 200ms 起翻倍，上限 5s
        }
    }

    /**
     * drain 应答。SEQPACKET 保消息边界（01:140），一次 `read()` 就是一条完整应答 ——
     * 不需要 C 侧客户端那个 `recv_exact()`，那是给 macOS 主机自验回落 STREAM 兜的
     * （DECISIONS.md S6-7），Android 上不存在这条路径。
     */
    private fun CoroutineScope.launchReader(ins: InputStream): Job = launch {
        val buf = ByteArray(LedProto.MSG_SZ)
        try {
            while (isActive) {
                val n = ins.read(buf)
                if (n <= 0) break                    // EOF：对端关了，交给外层重连
                // 决定 ③：**必须**按实际长度切片，整块传进去 8 字节 ack 会被当成合法 info。
                LedProto.decodeInfo(buf.copyOf(n))?.let { _conn.value = it }
            }
        } catch (e: IOException) {
            // 外层 use{} 关 socket 时这里必然抛一次，是正常收尾路径，不打日志
        }
    }

    private fun ping(): ByteArray = LedProto.encodeSimple(LedProto.CMD_PING)

    private companion object {
        const val TAG = "LedTransport"
        const val CMD_DEPTH = 64            // 03:95，正常场景永远到不了
        const val BACKOFF_MIN_MS = 200L     // 03:103
        const val BACKOFF_MAX_MS = 5_000L   // 03:131，无限重试
        const val PING_MS = 1_000L          // 03:117
    }
}
