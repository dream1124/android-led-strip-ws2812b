/*
 * MainActivity.kt · 进程级单例 `Led` + Compose 界面五件套
 *
 * S11 · 2026-08-12。正本规格：Implementation plan/07 §4.7（含界面示意图）+ 04 D3 + 05 §3.1。
 * 本文件替换了 2026-08-06 的 T7 骨架（三行占位 Text，`Skeleton()` 已删净）。
 *
 * ── 两个当场落盘的决定（来历见仓库根 DECISIONS.md「S11」）──
 *
 * ① **`object Led` 就放在本文件，照 07 §4.7 原样。** 它必须是**进程级**的，不绑 Activity
 *    生命周期 —— 否则转屏就重连一次 socket，还会和 daemon 的看门狗打架（07 §4.7 首句）。
 *    `by lazy` 里那句 `.also { it.start() }` 是唯一的启动点；`onCreate` 里那行
 *    `Led.controller` 只是触发 lazy，不是第二个启动点（`LedTransport.start()` 幂等）。
 *    ⚠ **本轮起，`LedSocketController` 第一次被真引用了** —— 在此之前 S10 那条
 *    `ledsocketcontroller=1` 只有行首锚兜着（删掉类照样 BUILD SUCCESSFUL，见 DECISIONS S10-⑦）。
 *    从现在起 `BUILD SUCCESSFUL` 才真的兜住「那个类得存在」。
 *
 * ② **界面只用 `collectAsState()`，不引 `lifecycle-runtime-compose`**（07 §4.7 明写）。
 *    代价是后台时 Flow 仍在收集 —— Demo 只有一个 Activity、一个 ViewModel，
 *    `conn` 是 CONFLATED 语义的 StateFlow，收集它近乎零成本，不值得为此加一个依赖。
 *
 * ⚠ 三灯效在 `on = false` 时置灰（07 §4.7 示意图那句「on=false 时置灰」），
 *   但**连接指示器任何时候都显示** —— 它是功能件不是装饰（04 D3 / 05 §3.1）。
 *
 * ⚠ 本文件里不许留 TODO 哨兵（`TODO` 紧跟左括号那种写法）—— `verify/S11.sh` 的 `todo=0`
 *   扫的是整个 `app/src/main/java/com/lzmh/ledsdemo/`，**纯文本、注释也算命中**,
 *   所以这条警告本身也得绕开那个词组（2026-08-12 实测踩过，`todo` 当场变 2）。
 */
package com.lzmh.ledsdemo

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.lzmh.ledsdemo.led.ConnState
import com.lzmh.ledsdemo.led.DemoEffect
import com.lzmh.ledsdemo.led.LedController
import com.lzmh.ledsdemo.led.LedSocketController
import kotlin.math.roundToInt

/** 进程级单例（07 §4.7 决定 ①）：不绑 Activity 生命周期，转屏不重连。 */
object Led {
    val controller: LedController by lazy {
        LedSocketController(name = "ledd", abstract = true).also { it.start() }
    }
}

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        Led.controller          // 触发 lazy 初始化 + start()
        setContent { MaterialTheme { LedDemoScreen(viewModel()) } }
    }
}

@Composable
fun LedDemoScreen(vm: LedViewModel) {
    val ui by vm.ui.collectAsState()
    Surface(modifier = Modifier.fillMaxSize()) {
        Column(
            modifier = Modifier.padding(24.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            // ── 总开关 ──────────────────────────────────────────────
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text("灯带", style = MaterialTheme.typography.titleMedium)
                Spacer(Modifier.weight(1f))
                Switch(checked = ui.on, onCheckedChange = vm::setOn)
            }
            HorizontalDivider()

            // ── 三选一（on=false 时置灰）────────────────────────────
            DemoEffect.entries.forEach { e ->
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .selectable(
                            selected = ui.effect == e,
                            enabled = ui.on,
                            onClick = { vm.setEffect(e) },
                        ),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    RadioButton(
                        selected = ui.effect == e,
                        enabled = ui.on,
                        onClick = { vm.setEffect(e) },
                    )
                    Text(e.label, style = MaterialTheme.typography.bodyLarge)
                }
            }
            HorizontalDivider()

            // ── 亮度（全局调光器，走 CMD_BRIGHTNESS）────────────────
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text("亮度", style = MaterialTheme.typography.bodyLarge)
                Slider(
                    value = ui.brightness.toFloat(),
                    onValueChange = { vm.setBrightness(it.roundToInt()) },
                    valueRange = 0f..255f,
                    modifier = Modifier
                        .weight(1f)
                        .padding(horizontal = 12.dp),
                )
                Text(
                    ui.brightness.toString(),
                    modifier = Modifier.width(40.dp),
                    style = MaterialTheme.typography.bodyLarge,
                )
            }
            HorizontalDivider()

            // ── 夜间模式（08 §6）────────────────────────────────────
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text("夜间模式", style = MaterialTheme.typography.bodyLarge)
                Spacer(Modifier.weight(1f))
                Switch(checked = ui.nightMode, onCheckedChange = vm::setNightMode)
            }
            HorizontalDivider()

            // ── 连接指示器：功能件，不是装饰 ────────────────────────
            Row(verticalAlignment = Alignment.CenterVertically) {
                Spacer(
                    Modifier
                        .size(10.dp)
                        .clip(CircleShape)
                        .background(
                            if (ui.conn.state == ConnState.CONNECTED) Color(0xFF2E7D32)
                            else Color(0xFF9E9E9E)
                        )
                )
                Spacer(Modifier.width(8.dp))
                Text(ui.conn.label, style = MaterialTheme.typography.bodyMedium)
            }
        }
    }
}
