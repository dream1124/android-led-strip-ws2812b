/*
 * LedProto.kt · 线协议的 Kotlin 侧编解码（32 字节 led_msg / 8 字节 led_ack / 32 字节 led_info）
 *
 * S9 · 2026-08-11。正本规格：Implementation plan/07 §2 + §4.2。
 *
 * ── 三个当场落盘的决定（10-步骤卡 S9，别重新设计；来历见 ../../../../../../DECISIONS.md「S9」）──
 *
 * ① `decodeInfo` 按 led_info 的偏移解：n_led = u16LE @6、enc = char[4] @8（按 NUL 截断）、
 *    layout = char[8] @12（同样按 NUL 截断）。**长度 ≠ 32，或 magic/ver 不对，一律返回 null。**
 *    不做「尽力解析」—— 应答长度是客户端区分 ack(8) 与 info(32) 的唯一手段（07 §2.1 那条注），
 *    长度不对说明判别已经错了，这时候硬解出来的 n_led 会变成界面上一个可信的假数字。
 *
 * ② 单测断言 #4 **不许写 `assertEquals(1, seq)`** —— JUnit4 的方法执行序不是声明序，
 *    seq 是进程内自增的，任何绝对值断言都会随「这个方法第几个跑」而飘。
 *    改成连续 encode 两次、断言偏移 4/5 的 u16LE **差值 == 1**。
 *
 * ③ **偏移真值以 `ws2812b_spi/led_proto_offsets.txt` 为准，不抄 07 §2.2 的手写表。**
 *    那张 .txt 是 `led_proto_dump.c` 的机器产出（S1-2：Kotlin 侧不许手抄偏移），
 *    从 A-6 起由 `verify/S1.sh` 的 `offsets_sync=1` 守着它与 led_proto.h 的同步。
 *    下面 O_* / I_* 两组常量逐行对照该文件的 `led_msg.*` / `led_info.*` 抄写，没有手算。
 *
 * ⚠ `ByteOrder.LITTLE_ENDIAN` 不能漏 —— JVM 的 ByteBuffer 默认大端，漏了之后
 *   seq / flags / period_ms / duration_ms 四个字段全错，症状是「周期变成天文数字」。
 *   抓它的是单测第 5 条（07 §6 App 侧断言表原话：最有价值的一条）。
 */
package com.lzmh.ledsdemo.led

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.atomic.AtomicInteger

internal object LedProto {
    const val MAGIC = 0xA5.toByte()
    const val VER   = 1.toByte()
    const val MSG_SZ = 32
    const val ACK_SZ = 8
    const val INFO_SZ = 32

    const val CMD_SCENE = 1; const val CMD_OVERLAY = 2; const val CMD_LEVEL = 3
    const val CMD_BRIGHTNESS = 5; const val CMD_OFF = 6
    const val CMD_PING = 7; const val CMD_QUERY = 8

    const val FLAG_ACK = 0x0001

    // led_msg 偏移 —— 逐行抄自 led_proto_offsets.txt 的 led_msg.*（决定 ③）
    const val O_MAGIC = 0; const val O_VER = 1; const val O_CMD = 2; const val O_LAYER = 3
    const val O_SEQ = 4; const val O_FLAGS = 6; const val O_FX = 8
    const val O_R = 9; const val O_G = 10; const val O_B = 11
    const val O_R2 = 12; const val O_G2 = 13; const val O_B2 = 14
    const val O_BRI = 15; const val O_PERIOD = 16; const val O_DURATION = 18
    const val O_REPEAT = 20; const val O_LEVEL = 21; const val O_DIR = 22
    const val O_EASE = 23; const val O_PARAM = 24; const val O_PAD = 25

    // led_ack / led_info 偏移 —— 同样抄自 led_proto_offsets.txt
    const val A_STATUS = 2
    const val I_MAGIC = 0; const val I_VER = 1; const val I_STATUS = 2; const val I_FX = 3
    const val I_SEQ = 4; const val I_N_LED = 6
    const val I_ENC = 8; const val SZ_ENC = 4
    const val I_LAYOUT = 12; const val SZ_LAYOUT = 8
    const val I_FPS = 20; const val I_GLOBAL_BRI = 21; const val I_BUDGET_MA = 22
    const val I_LAYER = 24; const val I_PIXEL_CAP = 26

    /** 解不出状态码时的返回值（协议里 0..5 是 enum led_err，负数不可能是合法状态）。 */
    const val STATUS_UNKNOWN = -1

    private val seq = AtomicInteger(0)

    fun encodeScene(s: LedScene, wantAck: Boolean = true): ByteArray =
        buf(if (s.layer == Layer.OVERLAY) CMD_OVERLAY else CMD_SCENE, wantAck).apply {
            put(O_LAYER, s.layer.wire.toByte())
            put(O_FX, s.effect.wire.toByte())
            putRgb(O_R, s.color); putRgb(O_R2, s.color2)
            put(O_BRI, s.bri.toByte())
            putShort(O_PERIOD, s.periodMs.toShort())
            putShort(O_DURATION, s.durationMs.toShort())
            put(O_REPEAT, s.repeat.toByte()); put(O_DIR, s.dir.toByte())
            put(O_EASE, s.ease.toByte());     put(O_PARAM, s.param.toByte())
        }.array()

    fun encodeSimple(cmd: Int, level: Int = 0, bri: Int = 0, wantAck: Boolean = true): ByteArray =
        buf(cmd, wantAck).apply {
            put(O_LEVEL, level.toByte()); put(O_BRI, bri.toByte())
        }.array()

    private fun buf(cmd: Int, wantAck: Boolean): ByteBuffer =
        ByteBuffer.allocate(MSG_SZ).order(ByteOrder.LITTLE_ENDIAN).apply {
            put(O_MAGIC, MAGIC); put(O_VER, VER); put(O_CMD, cmd.toByte())
            putShort(O_SEQ, seq.incrementAndGet().toShort())
            putShort(O_FLAGS, (if (wantAck) FLAG_ACK else 0).toShort())
        }   // pad[7] 天然为 0

    private fun ByteBuffer.putRgb(off: Int, c: Int) {
        put(off,     ((c ushr 16) and 0xFF).toByte())
        put(off + 1, ((c ushr 8)  and 0xFF).toByte())
        put(off + 2, ( c          and 0xFF).toByte())
    }

    /**
     * 8 字节 = led_ack，32 字节 = led_info。按长度判别（SEQPACKET 保边界，07 §2.1）。
     * 决定 ①：长度 ≠ 32 或 magic/ver 不对 → null，不做尽力解析。
     */
    fun decodeInfo(b: ByteArray): ConnInfo? {
        if (b.size != INFO_SZ) return null
        if (b[I_MAGIC] != MAGIC || b[I_VER] != VER) return null
        val nLed = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN).getShort(I_N_LED).toInt() and 0xFFFF
        return ConnInfo(
            state = ConnState.CONNECTED,
            nLed = nLed,
            enc = cStr(b, I_ENC, SZ_ENC),
            layout = cStr(b, I_LAYOUT, SZ_LAYOUT),
        )
    }

    /** led_ack.status（偏移 2）。短于 8 字节说明这不是 ack，回 STATUS_UNKNOWN 而不是抛。 */
    fun decodeAckStatus(b: ByteArray): Int =
        if (b.size < ACK_SZ) STATUS_UNKNOWN else b[A_STATUS].toInt() and 0xFF

    /** C 的 char[n]：按第一个 NUL 截断，余下当填充丢掉。 */
    private fun cStr(b: ByteArray, off: Int, len: Int): String {
        var end = off
        while (end < off + len && b[end] != 0.toByte()) end++
        return String(b, off, end - off, Charsets.US_ASCII)
    }
}
