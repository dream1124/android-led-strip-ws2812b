#!/usr/bin/env bash
# verify/S14.sh · 定色定参：tune.sh 三组候选逐个点亮，负责人报编号，当场落盘
#
# NEEDS-BOARD
# DESTRUCTIVE
# NEEDS-HUMAN
#
# ⚠⚠ 本脚本 2026-08-10 **未实跑**（当天板子其实在线，但 tune.sh 还不存在）。同 S12.sh 的告示。
#
# 这一步的产出是**三处一致的记录**，缺一不算：
#   theme_locked   ≥4  LedTheme.kt 里带 `// 定案 20` 的常量行
#   decisions_tune ≥3  DECISIONS.md 里 `tune … 选中` 的原始记录条数
#                      —— 与 LedTheme 里的抄写值互为交叉校验，抄错查得出来
#   run_demo_gamma =1  gamma 落点在 run_demo.sh 的 --gamma 启动参数，
#                      **不在 LedTheme.kt**（32 字节协议里没有这个字段，见 05 §7 末尾）
#
# 跑之前 daemon 要在跑（先跑过 run_demo.sh）。HOLD=3 是每个候选停 3 秒。
#
# EXPECT: ^theme_locked=([4-9]|[1-9][0-9]+)$
# EXPECT: ^decisions_tune=([3-9]|[1-9][0-9]+)$
# EXPECT: ^run_demo_gamma=1$

set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 1
# shellcheck source=../env.sh
. "$ROOT/scripts/env.sh"
cd "$ROOT" || exit 1

HOLD=3 ./scripts/tune.sh solid   || exit 1
HOLD=3 ./scripts/tune.sh breathe || exit 1
HOLD=3 ./scripts/tune.sh comet   || exit 1

THEME=demo_app/app/src/main/java/com/lzmh/ledsdemo/led/LedTheme.kt
echo "theme_locked=$(grep -c '// 定案 20' "$THEME" 2>/dev/null | tr -d ' ')"
echo "decisions_tune=$(grep -c 'tune .* 选中' DECISIONS.md 2>/dev/null | tr -d ' ')"
echo "run_demo_gamma=$(grep -c -- '--gamma' scripts/run_demo.sh 2>/dev/null | tr -d ' ')"
