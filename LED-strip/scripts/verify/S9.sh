#!/usr/bin/env bash
# SLOW
# verify/S9.sh · Kotlin 协议层 + 主题：LedScene/LedProto/LedTheme + LedProtoTest 全 11 条断言
#
# ⚠ **test-results/ 目录不存在 = NO-SOURCE 空跑 = 没做完**。
#   2026-08-06 被这个骗过一次（见 08 §9 #7）：gradle 打 BUILD SUCCESSFUL，
#   但根本没有测试源码，什么都没跑。所以 EXPECT 里必须有 tests="11"，光有 BUILD SUCCESSFUL 不算。
# ⚠ 11 条断言必须全在**一个** LedProtoTest.kt 里 —— grep -h -o 'tests="N"' 不跨 XML 求和。
# ⚠ 不要动 gradle.properties 的 JDK 钉子，不要点 Studio 升级助手。
#
# 未做时应有的失败（2026-08-10 实跑）：
#   BUILD SUCCESSFUL 照打（T7 骨架能构建），但下一行是
#   grep: app/build/test-results/testDebugUnitTest/*.xml: No such file or directory
#   —— 这正是 08 §9 #7 那次假绿的原貌。
#
# EXPECT: ^BUILD SUCCESSFUL
# EXPECT: ^tests="11"$

set -u
cd "$(dirname "$0")/../../demo_app" || exit 1

# 防假绿：不删的话，构建失败会让上一轮的 XML 继续打 tests="11"
rm -rf app/build/test-results/testDebugUnitTest

./gradlew :app:testDebugUnitTest --console=plain || exit 1
grep -h -o 'tests="[0-9]*"' app/build/test-results/testDebugUnitTest/*.xml
