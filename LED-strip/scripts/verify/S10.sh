#!/usr/bin/env bash
# SLOW
# verify/S10.sh · LedTransport + LedController：一条单测都覆盖不到的 260 行 I/O
#
# 这是**弱验收**：编译过 + S9 无回归 + 两条结构断言。真正的验证在 S13（上板端到端）。
#   buffered_io=0            → 协议是定长二进制帧，套缓冲流会把帧攒住不发
#   ledsocketcontroller=1    → 类名对得上 S11/S13 的引用
#
# 未做时应有的失败（2026-08-10 实跑，led/ 目录尚不存在的年代）：
#   BUILD SUCCESSFUL 照打，然后
#   grep: app/build/test-results/testDebugUnitTest/*.xml: No such file or directory
#   buffered_io=0 / ledsocketcontroller=（空，目录还不存在）
#   ⚠ 上面那行 grep 报错自 S9 起不会再出现（testDebugUnitTest 有产物了）。
#
# 未做时应有的失败（2026-08-12 · S10 开工前实跑，这是现在的真实形态）：
#   BUILD SUCCESSFUL in 8s
#   tests="11"
#   buffered_io=0
#   ledsocketcontroller=            ← 只有这一条是空的，rc 仍是 0
#   ⚠ 四条判据里三条在 S10 开工前就已经绿：^BUILD SUCCESSFUL 与 ^tests="11"$ 是 S9 的
#     无回归网，buffered_io=0 是哨兵（未做时 led/ 目录没有那两个类名，天然成立）。
#     **S10 唯一挣来的是 ledsocketcontroller=1。**
#   ⚠ 脚本 rc **不是判据**：开工前实测 EXIT=0 而一条判据是红的。判定权在 check.sh。
#
# 定向负例（2026-08-12 实跑，每个都 backup→mutate→verify→restore，输出复制粘贴）：
#   M1 类改名 LedSocketController→LedSockController
#      → ledsocketcontroller=0，另三条全绿；check.sh：未命中：^ledsocketcontroller=1$
#   M2 `val out: OutputStream = java.io.BufferedOutputStream(sock.outputStream)`（可编译）
#      （写全名在本文件里是安全的：buffered_io 那条 grep 只扫 led/ 目录，不扫 scripts/）
#      → buffered_io=1，另三条全绿；check.sh：未命中：^buffered_io=0$
#      （这是本项目第一次证明 buffered_io 这条 grep 真的会动 —— 等于零的判据必须配非零对照）
#   M3 真类改名 + 注释里留一行同词组 → **四条判据全绿，而那个类根本不存在**。
#      根因：S11 之前模块里没有任何东西引用它，删掉它照样 BUILD SUCCESSFUL；
#      而 ledsocketcontroller 那条 grep 是纯文本、注释也算。**「真活由 BUILD SUCCESSFUL 兜着」不成立。**
#      → 2026-08-12 就此把 ledsocketcontroller 那条 grep 锚到行首（见文件末尾），M3 复跑后 ledsocketcontroller=0，
#        判据当场红。**这是收紧，不是放宽：# EXPECT 四行一个字没动，真声明照旧命中。**
#        S11 落 07 §4.7 那个 object Led 之后，BUILD SUCCESSFUL 才会真正开始兜这件事。
#
# EXPECT: ^BUILD SUCCESSFUL
# EXPECT: ^tests="11"$
# EXPECT: ^buffered_io=0$
# EXPECT: ^ledsocketcontroller=1$

set -u
cd "$(dirname "$0")/../../demo_app" || exit 1

rm -rf app/build/test-results/testDebugUnitTest    # 防假绿：见 S9.sh

./gradlew :app:assembleDebug :app:testDebugUnitTest --console=plain || exit 1
grep -h -o 'tests="[0-9]*"' app/build/test-results/testDebugUnitTest/*.xml
echo "buffered_io=$(grep -rc 'BufferedOutputStream\|BufferedWriter' app/src/main/java/com/lzmh/ledsdemo/led/ 2>/dev/null | awk -F: '{s+=$NF} END{print s+0}')"
# 行首锚（2026-08-12 收紧，M3 的直接产物）：`^[[:alnum:] ]*` 只放行修饰符 + 空格，
# 所以 `//`、` * ` 开头的注释再也匹配不上，真声明 `internal class …` 照旧命中。
echo "ledsocketcontroller=$(grep -cE '^[[:alnum:] ]*class LedSocketController' app/src/main/java/com/lzmh/ledsdemo/led/LedController.kt 2>/dev/null | tr -d ' ')"
