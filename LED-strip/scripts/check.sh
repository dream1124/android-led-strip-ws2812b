#!/usr/bin/env bash
# scripts/check.sh · 一次打印全表状态（S0 · 2026-08-10）
#
# 用法：
#   bash scripts/check.sh            # 跑全部（含 gradle，慢）
#   bash scripts/check.sh S1 S5      # 只跑点名的
#   FAST=1 bash scripts/check.sh     # 跳过 gradle 那三步（S9/S10/S11）
#
# 判据从哪来：**每个 verify/S*.sh 自己头上的 `# EXPECT: <ERE>` 注释行**。
# 全部 EXPECT 都在输出里命中 = PASS，否则 FAIL。判据只有一份正本，就在脚本里
# —— 在本文件里再抄一份期望值 = 在造第二个会漂的真相（08 §8 记过这个老毛病）。
#
# 板子不在线时，带 `# NEEDS-BOARD` 的行打 **SKIP 不打 FAIL**：
# 板子离线时让它天天红没有信息量。
#
# ⚠⚠ 带 `# DESTRUCTIVE` 或 `# NEEDS-HUMAN` 的步骤**不会被自动跑**，只有在命令行里
#    点名（`bash scripts/check.sh S13`）时才跑。
#    这条是 2026-08-10 实跑本文件时踩出来的：那次板子其实在线，check.sh 老老实实
#    跑了 S13.sh，而 S13.sh 第一行是 `adb reboot` —— **一条「打印全表状态」的命令
#    把板子重启了**。状态板不许有副作用；要跑上板步骤就点名跑。

set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd) || exit 1
# shellcheck source=env.sh
. "$ROOT/scripts/env.sh"

STEPS=("$@")
EXPLICIT=1
if [ ${#STEPS[@]} -eq 0 ]; then
  EXPLICIT=0
  STEPS=()
  for n in $(seq 1 16); do STEPS+=("S$n"); done
fi

BOARD=unknown
need_board_state() {
  [ "$BOARD" = unknown ] || return 0
  if led_dev_online; then BOARD=online; else BOARD=offline; fi
}

pass=0; fail=0; skip=0
printf '%-5s %-6s %s\n' 步 状态 说明
printf '%s\n' "----- ------ ------------------------------------------------------------"

for s in "${STEPS[@]}"; do
  f="$ROOT/scripts/verify/$s.sh"
  if [ ! -f "$f" ]; then
    printf '%-5s %-6s %s\n' "$s" SKIP "没有 verify/$s.sh（S0 和 T7 本来就没有，见 DECISIONS.md「S0-2」）"
    skip=$((skip+1)); continue
  fi

  # 有副作用的步骤：不点名不跑。理由见文件头那段 ⚠⚠。
  if [ "$EXPLICIT" = 0 ] && grep -qE '^# (DESTRUCTIVE|NEEDS-HUMAN)' "$f"; then
    why=$(grep -oE '^# (DESTRUCTIVE|NEEDS-HUMAN)' "$f" | sed 's/^# //' | tr '\n' '/' | sed 's|/$||')
    printf '%-5s %-6s %s\n' "$s" SKIP "有副作用（$why），要跑就点名：bash scripts/check.sh $s"
    skip=$((skip+1)); continue
  fi

  if grep -q '^# NEEDS-BOARD' "$f"; then
    need_board_state
    if [ "$BOARD" = offline ]; then
      printf '%-5s %-6s %s\n' "$s" SKIP "要板子，$DEV 不在线"
      skip=$((skip+1)); continue
    fi
  fi

  if [ "${FAST:-0}" = 1 ] && grep -q '^# SLOW' "$f"; then
    printf '%-5s %-6s %s\n' "$s" SKIP "FAST=1 跳过 gradle"
    skip=$((skip+1)); continue
  fi

  out=$(bash "$f" 2>&1)
  miss=""
  while IFS= read -r pat; do
    [ -n "$pat" ] || continue
    grep -Eq -- "$pat" <<<"$out" || miss="$miss$pat；"
  done < <(sed -n 's/^# EXPECT: //p' "$f")

  if [ -z "$miss" ]; then
    printf '%-5s %-6s %s\n' "$s" PASS ""
    pass=$((pass+1))
  else
    printf '%-5s %-6s %s\n' "$s" FAIL "未命中：${miss%；}"
    fail=$((fail+1))
  fi
done

printf '%s\n' "----- ------ ------------------------------------------------------------"
echo "SELFTEST check.sh PASS $pass/$((pass+fail+skip)) FAIL $fail SKIP $skip"
[ "$fail" -eq 0 ]
