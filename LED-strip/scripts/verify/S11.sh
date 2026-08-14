#!/usr/bin/env bash
# SLOW
# verify/S11.sh · MainActivity 真实界面 + LedViewModel（编译级验收，看灯留到上板日）
#
#   todo=0        → 无 TODO 哨兵残留
#   stale_kt=0    → 没有任何 .kt 比 APK 新。这条是防「把 2026-08-06 的 T7 骨架 APK
#                   当成品装上板」：只要有源码比 APK 新，就说明这次没真构建。
#   ledviewmodel=1→ S11 的新类真的存在（2026-08-12 新增，见下）
#   skeleton=0    → T7 骨架那三行占位 Text 已删净（2026-08-12 新增，见下）
#
# 未做时应有的失败（2026-08-10 实跑）：
#   BUILD SUCCESSFUL 照打，然后
#   grep: app/build/test-results/testDebugUnitTest/*.xml: No such file or directory
#   ⚠ 实跑发现 **todo=0 和 stale_kt=0 在未做时就已经成立**（T7 骨架里没有 TODO，
#     骨架 APK 又比骨架源码新）。所以这一步真正的判据只有 tests="11"，
#     那两个 0 是「别退步」的哨兵，不是「已完成」的证据。
#   ⚠ stale_kt 只抓「改了源码没重建」，抓不到「APK 是 08-06 的骨架但源码也没动」。
#     上板前防装错 APK 的正本判据在 S13 的 :app:installDebug（见 S13.sh）。
#
# 未做时应有的失败（2026-08-12 · S11 开工前实跑，这是当时的真实形态）：
#   BUILD SUCCESSFUL in 1s / tests="11" / todo=0 / stale_kt=0，EXIT=0，check.sh 报 PASS。
#   ⚠⚠ **原来那四条判据在 S11 开工前就已经全绿** —— 前两条是 S9 的无回归网，
#     后两条是上面自己承认的哨兵。**这一步原本一条活判据都没有**，
#     所以 2026-08-12 补了 ledviewmodel / skeleton 两条（**新增 = 收紧；
#     原四行 # EXPECT 一个字没动**）。补完开工前的形态才变成：
#     ledviewmodel=0 / skeleton=1（T7 骨架的占位 Text 还在）。
#
# 定向负例（2026-08-12 实跑，每条都 backup→mutate→verify→restore，输出复制粘贴）：
#   N1 两个文件里一起把 LedViewModel 改名成 LedVm（仍可编译）
#      → ledviewmodel=0，另五条全绿；check.sh：未命中：^ledviewmodel=1$
#   N2 把 T7 骨架那行 Text("T7 骨架：构建链已通。") 加回 MainActivity（可编译）
#      → skeleton=1，另五条全绿；check.sh：未命中：^skeleton=0$
#   M1 塞一个真 TODO 哨兵 `TODO("S11: 夜间开关未接")`（撤离清单用的那种，可编译）
#      → todo=1，另五条全绿；**BUILD SUCCESSFUL 照打** —— 证实卡里那句
#        「哨兵运行期抛、但编译过、单测仍绿」成立。
#   M2 纯 touch 一个 .kt（内容一字不改）→ gradle 全 UP-TO-DATE、APK 不重打包，
#      → stale_kt=1，另五条全绿。**所以 stale_kt 不是空判据**，它真的会红；
#        但也会为「只动了 mtime」这种无害情形误红，复原办法是删掉 APK 再跑一次
#        （强制重打包，别去 touch APK 糊弄）。
#   M3 只在 LedController.kt 里把 LedSocketController 改名（S10 的老洞）
#      → 现在 MainActivity.kt:64 `Unresolved reference 'LedSocketController'`，
#        **编译直接失败、六条判据全红**。**S10 那个「删掉类照样 BUILD SUCCESSFUL」的洞
#        自 S11 落 object Led 起已经关上**（见 ../../DECISIONS.md S10-⑦ 末段的预言，已兑现）。
#
# EXPECT: ^BUILD SUCCESSFUL
# EXPECT: ^tests="11"$
# EXPECT: ^todo=0$
# EXPECT: ^stale_kt=0$
# EXPECT: ^ledviewmodel=1$
# EXPECT: ^skeleton=0$

set -u
cd "$(dirname "$0")/../../demo_app" || exit 1

rm -rf app/build/test-results/testDebugUnitTest    # 防假绿：见 S9.sh

./gradlew :app:assembleDebug :app:testDebugUnitTest --console=plain || exit 1
grep -h -o 'tests="[0-9]*"' app/build/test-results/testDebugUnitTest/*.xml
echo "todo=$(grep -rn 'TODO(' app/src/main/java/com/lzmh/ledsdemo/ 2>/dev/null | wc -l | tr -d ' ')"
echo "stale_kt=$(find app/src/main -name '*.kt' -newer app/build/outputs/apk/debug/app-debug.apk 2>/dev/null | wc -l | tr -d ' ')"
# 下面两条 2026-08-12 新增（S11 原本一条活判据都没有）。行首锚是 S10 的教训：
# 这类 grep 是纯文本，注释也算命中，不锚行首的话一行注释就能把判据假绿。
echo "ledviewmodel=$(grep -cE '^[[:alnum:] ]*class LedViewModel' app/src/main/java/com/lzmh/ledsdemo/LedViewModel.kt 2>/dev/null | tr -d ' ')"
# T7 骨架那三行占位 Text 的字面量。挑「构建链已通」是因为它只可能出现在占位文案里，
# 不会出现在讲述性注释里（「T7 骨架」四个字反而会，别拿它当锚）。
echo "skeleton=$(grep -rc '构建链已通' app/src/main/java/com/lzmh/ledsdemo/ 2>/dev/null | awk -F: '{s+=$NF} END{print s+0}')"
