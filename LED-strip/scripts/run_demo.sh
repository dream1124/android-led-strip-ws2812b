#!/usr/bin/env bash
# scripts/run_demo.sh · 从零到灯亮。系统重刷 / 板子重启后直接跑这个。
# S8 · 2026-08-11 · 骨架出处 ../Implementation plan/05-工程结构与任务分解.md §7
#
# 用法：
#   ./scripts/run_demo.sh              交叉编译 → push → 起 daemon → query → 装 App
#   SKIP_APP=1 ./scripts/run_demo.sh   只做到 query，不碰 Gradle（verify/S13.sh ① 走这条）
#
# 相对 05 §7 骨架有三处改动，记在 ../DECISIONS.md「S8-3」：
#   ① 骨架的 `DEV=${DEV:-<写死的 IP>}` 删掉，改 `. "$ROOT/scripts/env.sh"`。
#      地址的唯一落点是 env.sh；守卫是 verify/S8.sh 的 hardcoded_ip=0 ——
#      **纯文本匹配，连注释都算**，范围含 scripts/ 与 ws2812b_spi/，只豁免 ^scripts/env\.sh$。
#      所以本文件（含本注释）里一律写「<写死的 IP>」，不抄地址。见 DECISIONS「S0-3」「S0-13」。
#   ② 加 SKIP_APP 开关：C 侧「从零到灯亮」不该被无关的 Gradle 失败挡住（10-步骤卡 S8 交付物）。
#   ③ App 段从骨架的 `assembleDebug` + 手工 `adb install` 两段式改成 `installDebug`
#      （设备靠 ANDROID_SERIAL 指定，保住骨架的 -s "$DEV" 语义）。理由是 verify/S13.sh
#      头部那条已入库的告示：两段式在构建失败时会静默装上 2026-08-06 那个 T7 骨架 APK，
#      界面弹出来会被误判成 S11 已完成。
#
# ⚠ gamma 这个启动选项在本文件里**只许出现一次**（就是下面那条 ledd 启动行）：
#   verify/S14.sh 的判据是 `grep -c -- '<那个选项>' scripts/run_demo.sh` **等于 1**,
#   在注释里再抄一遍就变 2、当场变红。所以本注释块只写「gamma」两个字母，不带前缀横线。
#   gamma 的落点就在那条启动行，**不在 LedTheme.kt** —— 32 字节协议里没有这个字段
#   （05 §7 末尾 / 07 §3.6）。定案值由 S14 用 tune.sh 试完回填到那条行上。
#   ✅ S14 · 2026-08-12 定案 **2.6**（原 2.4）。依据是负责人在真板上把三档各看两遍后的排序：
#      开机场景的台阶感 `2.2 有点 → 2.4 更轻 → 2.6 最轻`。⚠ 这个方向**与 A-8 那轮按可用
#      亮度档数（13/9/7）推的相反** —— 档数没错，错的是把「档数多」直接当成「看着丝滑」：
#      gamma 越高低端压得越狠，台阶还在但暗到看不见。⚠ 另一条本以为能定 gamma 的依据
#      「App 呼吸波谷可不可见」在实物上**失效**：三档的波谷分别是红通道 1/255 与 0，
#      负责人三档都报「一直亮着」。它只在波谷明显高过闸门时才可用（负责人对 param=40
#      与 param=20 一眼看得出）。→ ../DECISIONS.md「S14」
#
# ⚠ setsid + 重定向让 daemon 活过 adb 断开；不加的话 shell 一退它就被带走。
# ⚠ 板子每次重启都要重跑：/data/local/tmp 会被清、daemon 不自启。
#   产品阶段由 01 文档 P4 的 init.rc 解决。

set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=env.sh
. "$ROOT/scripts/env.sh"

adb connect "$DEV" >/dev/null 2>&1 || true
adb -s "$DEV" wait-for-device
adb -s "$DEV" root >/dev/null 2>&1 || true
sleep 1
adb -s "$DEV" wait-for-device

"$ROOT/ws2812b_spi/build_ledd.sh"
adb -s "$DEV" push "$ROOT/ws2812b_spi/ledd" "$ROOT/ws2812b_spi/ledcli" /data/local/tmp/
adb -s "$DEV" shell chmod 755 /data/local/tmp/ledd /data/local/tmp/ledcli

# 杀旧实例。抽象命名空间 socket 随进程消失，没有残留文件要清。
# ⚠⚠ 2026-08-13 · S13 首次真板实跑当场发现并修复：本行原写作
#     `adb … shell 'pkill -f <那个路径> || true'`，**实测返回 143**（128+15，被 SIGTERM 打死）。
#     根因是 pkill 的模式匹到了**它自己那个远端 `sh -c` 的命令行** —— 带 `|| true` 时
#     远端 shell 不能走 exec 优化、必须留一个进程等着跑 true，**恰恰是这个 `|| true`
#     制造了自匹配**（实测：不带 `|| true` 时 rc=1，带上就变 143；远端匹配数为 2）。
#     本文件是 `set -euo pipefail`，143 一到就**静默退出、一个字不打**——
#     **这就是为什么板上的章一直没盖上：本脚本从来没有在板子上跑完过一次。**
#     修法是老办法：模式里用字符类，让「写下这个模式的那条命令行」不匹配它自己；
#     `|| true` 挪到主机侧（没有进程可杀时 pkill 返回 1，那是正常的）。
#     同一个形态本项目已经踩到第五次了（结构 grep / pkill 模式，都是「文本匹配到自己」）。
adb -s "$DEV" shell 'pkill -f "/data/local/tmp/led[d]"' || true
adb -s "$DEV" shell "setsid /data/local/tmp/ledd --abstract ledd --dev $SPIDEV \
    --leds 10 --enc n8 --layout strip --gamma 2.6 </dev/null >/data/local/tmp/ledd.log 2>&1 &"
sleep 1
adb -s "$DEV" shell '/data/local/tmp/ledcli query' || {
    echo "daemon 没起来，看日志："
    adb -s "$DEV" shell cat /data/local/tmp/ledd.log
    exit 1
}

# A-7 · 2026-08-12：bring-up 成功才盖章。scripts/preflight.sh 只读它，用来回答
# 「板子自上次 bring-up 以来被整机刷过没有」—— 整机固件升级会清 userdata，这个文件必然消失。
# **不能用 ro.build.fingerprint 判**：统一固件下每块板每次刷完指纹都一样（实测）。
# 内容三段：主机侧时刻 / 主机名 / 当前 commit，便于跨对话对账。放在 query 成功之后 ——
# 章盖在「灯真的能亮」这件事上，不是盖在「push 完了」上。
adb -s "$DEV" shell "echo '$(date +%s) $(hostname -s) $(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo nogit)' > /data/local/tmp/.led_stamp"

if [ "${SKIP_APP:-0}" = 1 ]; then
    echo "SKIP_APP=1：跳过 Gradle 与安装，C 侧已就绪。"
    exit 0
fi

cd "$ROOT/demo_app"
ANDROID_SERIAL="$DEV" ./gradlew :app:installDebug --console=plain
echo "完成。板子重启后重跑本脚本即可。"
