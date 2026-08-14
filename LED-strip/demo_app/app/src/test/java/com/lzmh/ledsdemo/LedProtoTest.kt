/*
 * LedProtoTest.kt · 07 §6「App 侧单测」那 11 条断言，一条不少
 *
 * S9 · 2026-08-11。正本规格：Implementation plan/07 行 1080–1096。
 *
 * ⚠ **11 条断言必须全在这一个测试类里。** verify/S9.sh 的判据是
 *   `grep -h -o 'tests="[0-9]*"' …/*.xml`，**它不跨 XML 求和** —— 拆成两个测试类会打出
 *   两行 `tests="6"` `tests="5"`，`^tests="11"$` 一条都不中。
 *
 * ⚠ **不要为了"多验一件事"加第 12 个 @Test。** `tests="11"` 的分母写死在判据里,
 *   加一条就要改已入库的 `# EXPECT`（那是放宽/连带，要停下报人）。
 *   真需要多验，就塞进现有 11 条里的某一条 —— 本文件已经这么做了三处：
 *   #4 顺带覆盖 level/bri（encodeScene 碰不到的两个偏移）、#8 顺带覆盖 decodeInfo 的
 *   四个 null 分支与 n_led 的无符号上半区、#9 顺带覆盖夜窗四个边界的两侧。
 *
 * ⚠ 断言 #4 **不许写 `assertEquals(1, seq)`** —— JUnit4 的方法执行序不是声明序,
 *   而 seq 是进程内自增的。改成连续 encode 两次、断言偏移 4/5 的 u16LE 差值 == 1。
 *   （10-步骤卡 S9 决定 ②，同一句也写在 LedProto.kt 文件头。）
 *
 * ⚠ 偏移常量一律引用 LedProto.O_*/I_*（它们逐行抄自机器真值表 led_proto_offsets.txt）,
 *   **本文件不再手写第二份偏移数字** —— 手抄表和头文件是两份真相，必然漂（S1-2）。
 *   例外是每条断言里那个「期望落在第几字节」的字面量，那正是被测的东西。
 */
package com.lzmh.ledsdemo

import com.lzmh.ledsdemo.led.ConnState
import com.lzmh.ledsdemo.led.DemoEffect
import com.lzmh.ledsdemo.led.Layer
import com.lzmh.ledsdemo.led.LedEffect
import com.lzmh.ledsdemo.led.LedProto
import com.lzmh.ledsdemo.led.LedScene
import com.lzmh.ledsdemo.led.LedTheme
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class LedProtoTest {

    // ---- 取值助手：C 侧是 uint8_t / uint16_t，Kotlin 的 Byte 是有符号的 ----
    private fun u8(b: ByteArray, off: Int) = b[off].toInt() and 0xFF
    private fun u16(b: ByteArray, off: Int) = u8(b, off) or (u8(b, off + 1) shl 8)

    /**
     * 逐字段哨兵值：偏移 8..24 上每个字节的期望值**互不相同**，
     * 所以任意两个字段写串（哪怕只是相邻的 r/g 对调）都会被 #4 抓住。
     * 唯一的 0 是 level@21 —— encodeScene 本来就不该碰它，那也是一条断言。
     */
    private val sentinel = LedScene(
        effect = LedEffect.COMET,   // wire 3
        layer = Layer.BASE,
        color = 0x112233,
        color2 = 0x445566,
        bri = 0x77,
        periodMs = 0x0902,          // 2306：高低字节不同，能看出字节序
        durationMs = 0x0A0B,        // 2571：同上，且与 period 的两个字节都不撞
        repeat = 0x5A,
        param = 0x4C,
        dir = 0x2A,
        ease = 0x3B,
    )

    /** #1 · encodeScene() 输出长度恒为 32 */
    @Test
    fun assertion01_encodeScene_length_is_always_32() {
        assertEquals(32, LedProto.encodeScene(sentinel).size)
        assertEquals(32, LedProto.encodeScene(sentinel.copy(layer = Layer.OVERLAY)).size)
        assertEquals(32, LedProto.encodeScene(sentinel, wantAck = false).size)
        assertEquals(32, LedProto.encodeSimple(LedProto.CMD_OFF).size)
        assertEquals(LedProto.MSG_SZ, LedProto.encodeScene(sentinel).size)
    }

    /** #2 · pad[7]（偏移 25..31）全为 0 */
    @Test
    fun assertion02_pad_bytes_25_through_31_are_zero() {
        for (b in listOf(
            LedProto.encodeScene(sentinel),
            LedProto.encodeSimple(LedProto.CMD_LEVEL, level = 0xFF),
        )) {
            for (off in LedProto.O_PAD..31) {
                assertEquals("pad 偏移 $off 必须是 0", 0, u8(b, off))
            }
        }
    }

    /** #3 · 偏移 0/1 == 0xA5 / 1 */
    @Test
    fun assertion03_magic_and_ver_at_offsets_0_and_1() {
        val b = LedProto.encodeScene(sentinel)
        assertEquals(0xA5, u8(b, LedProto.O_MAGIC))
        assertEquals(0xA5, u8(b, 0))
        assertEquals(1, u8(b, LedProto.O_VER))
        assertEquals(1, u8(b, 1))
        // 每一种编码路径都得带上 magic/ver，不能只有 scene 那条带
        val s = LedProto.encodeSimple(LedProto.CMD_PING)
        assertEquals(0xA5, u8(s, 0)); assertEquals(1, u8(s, 1))
    }

    /**
     * #4 · 各字段落在 07 §2.2 / led_proto_offsets.txt 的偏移上（逐字段断言）
     *      —— 防协议漂移的主要手段。
     * seq 走差值：JUnit4 的方法序不是声明序，绝对值断言会飘（决定 ②）。
     */
    @Test
    fun assertion04_every_field_lands_on_its_documented_offset() {
        val b = LedProto.encodeScene(sentinel)

        assertEquals(0xA5, u8(b, 2 - 2))                           // magic @0
        assertEquals(1, u8(b, LedProto.O_VER))                     // ver @1
        assertEquals(LedProto.CMD_SCENE, u8(b, LedProto.O_CMD))    // cmd @2
        assertEquals(Layer.BASE.wire, u8(b, LedProto.O_LAYER))     // layer @3
        assertEquals(LedProto.FLAG_ACK, u16(b, LedProto.O_FLAGS))  // flags @6 (u16LE)
        assertEquals(LedEffect.COMET.wire, u8(b, LedProto.O_FX))   // effect @8
        assertEquals(0x11, u8(b, LedProto.O_R))                    // r  @9
        assertEquals(0x22, u8(b, LedProto.O_G))                    // g  @10
        assertEquals(0x33, u8(b, LedProto.O_B))                    // b  @11
        assertEquals(0x44, u8(b, LedProto.O_R2))                   // r2 @12
        assertEquals(0x55, u8(b, LedProto.O_G2))                   // g2 @13
        assertEquals(0x66, u8(b, LedProto.O_B2))                   // b2 @14
        assertEquals(0x77, u8(b, LedProto.O_BRI))                  // brightness @15
        assertEquals(0x0902, u16(b, LedProto.O_PERIOD))            // period_ms   @16
        assertEquals(0x0A0B, u16(b, LedProto.O_DURATION))          // duration_ms @18
        assertEquals(0x5A, u8(b, LedProto.O_REPEAT))               // repeat @20
        assertEquals(0, u8(b, LedProto.O_LEVEL))                   // level  @21 —— scene 不该碰
        assertEquals(0x2A, u8(b, LedProto.O_DIR))                  // dir   @22
        assertEquals(0x3B, u8(b, LedProto.O_EASE))                 // ease  @23
        assertEquals(0x4C, u8(b, LedProto.O_PARAM))                // param @24

        // 偏移常量本身必须与机器真值表 led_proto_offsets.txt 的 led_msg.* 一致
        assertEquals(0, LedProto.O_MAGIC); assertEquals(1, LedProto.O_VER)
        assertEquals(2, LedProto.O_CMD);   assertEquals(3, LedProto.O_LAYER)
        assertEquals(4, LedProto.O_SEQ);   assertEquals(6, LedProto.O_FLAGS)
        assertEquals(8, LedProto.O_FX)
        assertEquals(9, LedProto.O_R);     assertEquals(10, LedProto.O_G)
        assertEquals(11, LedProto.O_B);    assertEquals(12, LedProto.O_R2)
        assertEquals(13, LedProto.O_G2);   assertEquals(14, LedProto.O_B2)
        assertEquals(15, LedProto.O_BRI);  assertEquals(16, LedProto.O_PERIOD)
        assertEquals(18, LedProto.O_DURATION); assertEquals(20, LedProto.O_REPEAT)
        assertEquals(21, LedProto.O_LEVEL);    assertEquals(22, LedProto.O_DIR)
        assertEquals(23, LedProto.O_EASE);     assertEquals(24, LedProto.O_PARAM)
        assertEquals(25, LedProto.O_PAD)

        // seq @4/5：连续两次 encode 的 u16LE 差值 == 1（不断言绝对值 —— 决定 ②）
        val s1 = u16(LedProto.encodeScene(sentinel), LedProto.O_SEQ)
        val s2 = u16(LedProto.encodeScene(sentinel), LedProto.O_SEQ)
        assertEquals(1, (s2 - s1) and 0xFFFF)

        // encodeScene 碰不到的两个偏移由 encodeSimple 覆盖（level @21 / brightness @15）
        val lv = LedProto.encodeSimple(LedProto.CMD_LEVEL, level = 0x66)
        assertEquals(LedProto.CMD_LEVEL, u8(lv, LedProto.O_CMD))
        assertEquals(0x66, u8(lv, LedProto.O_LEVEL))
        val br = LedProto.encodeSimple(LedProto.CMD_BRIGHTNESS, bri = 0x39)
        assertEquals(LedProto.CMD_BRIGHTNESS, u8(br, LedProto.O_CMD))
        assertEquals(0x39, u8(br, LedProto.O_BRI))

        // flags：不要应答时 bit0 必须是 0（否则 daemon 会白回一堆 ack）
        assertEquals(0, u16(LedProto.encodeScene(sentinel, wantAck = false), LedProto.O_FLAGS))
    }

    /**
     * #5 · periodMs = 3000 时偏移 16/17 == 0xB8 / 0x0B（**小端**验证）
     *      07 §6 原话：最有价值的一条 —— 漏写 ByteOrder.LITTLE_ENDIAN 只会被这条抓住。
     */
    @Test
    fun assertion05_period_3000_is_little_endian_at_offsets_16_and_17() {
        val b = LedProto.encodeScene(sentinel.copy(periodMs = 3000))
        assertEquals(0xB8, u8(b, 16))
        assertEquals(0x0B, u8(b, 17))
        assertEquals(3000, u16(b, LedProto.O_PERIOD))
        // duration_ms 是同一条字节序线上的第二个 u16，一起钉住
        val d = LedProto.encodeScene(sentinel.copy(durationMs = 3000))
        assertEquals(0xB8, u8(d, 18))
        assertEquals(0x0B, u8(d, 19))
    }

    /** #6 · color = 0xFF9640 → 偏移 9/10/11 == 0xFF / 0x96 / 0x40 */
    @Test
    fun assertion06_color_ff9640_splits_into_offsets_9_10_11() {
        val b = LedProto.encodeScene(sentinel.copy(color = 0xFF9640, color2 = 0x00D0FF))
        assertEquals(0xFF, u8(b, 9))
        assertEquals(0x96, u8(b, 10))
        assertEquals(0x40, u8(b, 11))
        // 副色走同一条 putRgb，顺序也必须是 R,G,B（不是 B,G,R）
        assertEquals(0x00, u8(b, 12))
        assertEquals(0xD0, u8(b, 13))
        assertEquals(0xFF, u8(b, 14))
    }

    /** #7 · Layer.OVERLAY → cmd == CMD_OVERLAY 且偏移 3 == 1 */
    @Test
    fun assertion07_overlay_layer_maps_to_cmd_overlay_and_layer_byte_1() {
        val o = LedProto.encodeScene(sentinel.copy(layer = Layer.OVERLAY, durationMs = 500))
        assertEquals(LedProto.CMD_OVERLAY, u8(o, LedProto.O_CMD))
        assertEquals(2, u8(o, 2))
        assertEquals(1, u8(o, 3))
        assertEquals(Layer.OVERLAY.wire, u8(o, LedProto.O_LAYER))
        assertEquals(500, u16(o, LedProto.O_DURATION))
        // 对照：BASE 层必须是 cmd=1 / layer=0，否则上面那两个 1 可能是恒真
        val b = LedProto.encodeScene(sentinel.copy(layer = Layer.BASE))
        assertEquals(LedProto.CMD_SCENE, u8(b, 2))
        assertEquals(0, u8(b, 3))
    }

    /** #8 · decodeInfo() 从手工构造的 32 字节 led_info 里正确取出 n_led / enc / layout */
    @Test
    fun assertion08_decodeInfo_extracts_nled_enc_and_layout() {
        val info = infoBytes(nLed = 300, enc = "n8", layout = "strip")
        val ci = LedProto.decodeInfo(info)
        assertNotNull(ci)
        assertEquals(300, ci!!.nLed)          // 0x012C：大端解会得到 0x2C01 = 11265
        assertEquals("n8", ci.enc)            // char[4]，按 NUL 截断，不带尾部填充
        assertEquals("strip", ci.layout)      // char[8]，同上
        assertEquals(ConnState.CONNECTED, ci.state)
        assertEquals("已连接 · 300 颗 · n8", ci.label)

        // n_led 是 uint16_t：上半区不能被 Kotlin 的有符号 Short 解成负数
        assertEquals(40000, LedProto.decodeInfo(infoBytes(40000, "n8", "strip"))!!.nLed)

        // 决定 ①：长度 ≠ 32 或 magic/ver 不对，一律 null（不做尽力解析）
        assertNull(LedProto.decodeInfo(ByteArray(LedProto.ACK_SZ)))     // 8 字节 = ack，不是 info
        assertNull(LedProto.decodeInfo(info.copyOf(31)))                // 短一字节
        assertNull(LedProto.decodeInfo(info.copyOf(33)))                // 长一字节
        assertNull(LedProto.decodeInfo(info.clone().also { it[0] = 0x5A }))  // magic 坏
        assertNull(LedProto.decodeInfo(info.clone().also { it[1] = 9 }))     // ver 坏

        // decodeAckStatus 走偏移 2；短包不抛，回 STATUS_UNKNOWN
        val ack = ByteArray(LedProto.ACK_SZ).also {
            it[0] = LedProto.MAGIC; it[1] = LedProto.VER; it[LedProto.A_STATUS] = 3
        }
        assertEquals(3, LedProto.decodeAckStatus(ack))
        assertEquals(LedProto.STATUS_UNKNOWN, LedProto.decodeAckStatus(ByteArray(2)))
    }

    /** #9 · globalBrightness()：21 点不压、22 点压到 NIGHT_BRI、次日 6 点压、7 点不压 */
    @Test
    fun assertion09_globalBrightness_night_window_boundaries() {
        val bri = 200
        assertEquals(bri, LedTheme.globalBrightness(21, bri, false))              // 窗口前一小时
        assertEquals(LedTheme.NIGHT_BRI, LedTheme.globalBrightness(22, bri, false))
        assertEquals(LedTheme.NIGHT_BRI, LedTheme.globalBrightness(6, bri, false))
        assertEquals(bri, LedTheme.globalBrightness(7, bri, false))               // 窗口后第一小时
        // 窗口内部（跨零点）也得压，否则上面四条只证明了边界那两格
        assertEquals(LedTheme.NIGHT_BRI, LedTheme.globalBrightness(23, bri, false))
        assertEquals(LedTheme.NIGHT_BRI, LedTheme.globalBrightness(0, bri, false))
        // 白天不压 —— 这是那三个 NIGHT_BRI 的非零对照
        assertEquals(bri, LedTheme.globalBrightness(12, bri, false))
        assertEquals(20, LedTheme.NIGHT_BRI)
        assertEquals(22, LedTheme.NIGHT_START)
        assertEquals(7, LedTheme.NIGHT_END)
    }

    /** #10 · globalBrightness()：nightMode = true 在任意时刻都压（含正午 12 点） */
    @Test
    fun assertion10_globalBrightness_nightMode_clamps_at_every_hour() {
        for (h in 0..23) {
            assertEquals(
                "nightMode 在 $h 点必须压到 NIGHT_BRI",
                LedTheme.NIGHT_BRI,
                LedTheme.globalBrightness(h, 200, true),
            )
        }
        assertEquals(LedTheme.NIGHT_BRI, LedTheme.globalBrightness(12, 255, true))
    }

    /** #11 · globalBrightness()：userBri 已低于 NIGHT_BRI 时不被抬高（用的是 minOf） */
    @Test
    fun assertion11_globalBrightness_never_raises_a_low_userBri() {
        assertEquals(5, LedTheme.globalBrightness(12, 5, true))     // nightMode 压不上去
        assertEquals(5, LedTheme.globalBrightness(2, 5, false))     // 时间规则也压不上去
        assertEquals(0, LedTheme.globalBrightness(23, 0, true))     // 关灯不该被点亮
        assertEquals(LedTheme.NIGHT_BRI, LedTheme.globalBrightness(23, LedTheme.NIGHT_BRI, true))
        // LedTheme.scene() 的三个值：只钉 wire 与 periodMs，颜色/亮度/param 由 S14 现场定。
        // ⚠ 2026-08-12 · S14：BREATHE 的 periodMs 由 3000 改钉 **4000**（负责人在真板上选的
        //   新候选 #3）。**这不是放宽** —— 形式没动，仍是精确相等，只是钉到了定案值上。
        //   原钉子本身是错的：上一行注释写「颜色 S14 现场定」，却漏了**周期也是 S14 定的**，
        //   于是它钉死了一个本步必须改的量。负责人 2026-08-12 点头后改。→ ../../../../../../../DECISIONS.md「S14」
        //   MARQUEE 的 1200 未受影响（comet #1 就是 1200），一个字没动。
        assertEquals(LedEffect.SOLID, LedTheme.scene(DemoEffect.SOLID).effect)
        assertEquals(LedEffect.BREATHE, LedTheme.scene(DemoEffect.BREATHE).effect)
        assertEquals(LedEffect.COMET, LedTheme.scene(DemoEffect.MARQUEE).effect)
        assertEquals(4000, LedTheme.scene(DemoEffect.BREATHE).periodMs)
        assertEquals(1200, LedTheme.scene(DemoEffect.MARQUEE).periodMs)
    }

    /** 手工构造一个合法的 32 字节 led_info（偏移全部引用 LedProto.I_*）。 */
    private fun infoBytes(nLed: Int, enc: String, layout: String): ByteArray {
        val b = ByteArray(LedProto.INFO_SZ)
        b[LedProto.I_MAGIC] = LedProto.MAGIC
        b[LedProto.I_VER] = LedProto.VER
        b[LedProto.I_STATUS] = 0
        b[LedProto.I_FX] = LedEffect.SOLID.wire.toByte()
        b[LedProto.I_SEQ] = 7; b[LedProto.I_SEQ + 1] = 0
        b[LedProto.I_N_LED] = (nLed and 0xFF).toByte()
        b[LedProto.I_N_LED + 1] = ((nLed ushr 8) and 0xFF).toByte()
        enc.forEachIndexed { i, c -> b[LedProto.I_ENC + i] = c.code.toByte() }
        layout.forEachIndexed { i, c -> b[LedProto.I_LAYOUT + i] = c.code.toByte() }
        b[LedProto.I_FPS] = 50
        b[LedProto.I_GLOBAL_BRI] = 255.toByte()
        b[LedProto.I_LAYER] = 0
        b[LedProto.I_PIXEL_CAP] = 255.toByte(); b[LedProto.I_PIXEL_CAP + 1] = 0
        return b
    }
}
