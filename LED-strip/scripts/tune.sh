#!/usr/bin/env bash
# scripts/tune.sh · T11 定色定参：候选逐个点亮，负责人只需报编号，当场落盘
# S8 · 2026-08-11 · 骨架出处 ../Implementation plan/05-工程结构与任务分解.md §7
#
# 用法：tune.sh solid | breathe | comet | gamma     （先跑过 run_demo.sh，daemon 要在跑）
#   HOLD=3   每个候选停几秒（verify/S14.sh 用 HOLD=3）
#   DRY=1    干跑：只打编号与将要发的 ledcli 参数；不调 adb、不 sleep、不问编号、不发 off
#
# ⚠ gamma 的落点是 run_demo.sh 那条 ledd 启动行上的 gamma 选项，**不是 LedTheme.kt**
#   —— 32 字节协议里没有这个字段（05 §7 末尾 / 07 §3.6）。本脚本的 gamma 支只印做法，
#   不发任何帧：要试它必须重起 daemon。
#
# 相对 05 §7 骨架有三处改动，记在 ../DECISIONS.md「S8-4」：
#   ① 骨架的 `DEV=${DEV:-<写死的 IP>}` 删掉，改 `. "$ROOT/scripts/env.sh"`。
#      守卫是 verify/S8.sh 的 hardcoded_ip=0，**纯文本匹配、连注释都算**，
#      所以本文件里一律写「<写死的 IP>」。见 ../DECISIONS.md「S0-3」「S0-13」。
#   ② 加 DRY=1 分支。**必须连 sleep 一起跳过**：骨架的 show() 是 `adb …; sleep "$HOLD"`,
#      只跳 adb 不跳 sleep 的话 verify/S8.sh 那行 `DRY=1 tune.sh solid` 要白等 5×HOLD 秒。
#      漏掉这个分支 S14 直接停摆 —— 它本来是纯板子脚本，set -e 会在板子离线时于 [1/5] 就退出。
#   ③ 加 pick()：read 接负责人报的编号，当场追加进 DECISIONS.md
#      （S14 的 decisions_tune≥3 数的就是那些 `tune … 选中` 行，与 LedTheme.kt 里的
#      抄写值互为交叉校验）。**read 必须兜 EOF**：S14 是在脚本里调本脚本，stdin 可能
#      不是终端，裸 read 遇 EOF 返回非 0，set -e 会把整个 S14 一起带走。
#
#   ④ S14 · 2026-08-12 · **breathe 支的候选表整组换掉**（开放项③ 的那条路：负责人对
#      一组候选全不满意时，改候选表重跑那一组，**不许跳过** —— 跳过会让 decisions_tune
#      达不到 3）。原表是 `3000/20 · 2200/20 · 3000/40 · 4000/10`，都用 --color 255,150,64
#      且不带 --bri（吃 ledcli 默认 255）。负责人在原表上选了 #3，但定案复看（按 LedTheme
#      的 bri=200 放）当场说「效果不够明显，周期可以稍微拉长，波峰可以再亮一点」——
#      **根因是「看的」和「将来发的」不是同一个东西**：候选组在 bri=255 下看，
#      LedTheme 的 BREATHE 写的是 bri=200。新表三处对齐：
#        · 周期拉长成 4000/5000/6000（原表最长 4000 且只有下限 10 那一档）
#        · 显式 `--bri 255`，不再吃默认值 —— 峰值即 SOLID 的满亮，也让判据可读
#        · 颜色换成 255,176,96（= 负责人当轮选定的 #FFB060），**看到的就是将来发的**
#      下限一律 ≥40 是有依据的、不是口味：γ=2.6 下 v=40 才落到输出档 2，
#      v=30 只有档 1、v=24 贴闸门 —— 而负责人实测「档 2 与档 0 看得出、档 1 与档 0 看不出」。
#      ⚠ **solid 支一个字没动**：verify/S8.sh 的 tune_dry_lines 只数 solid 的 `^\[[1-5]/5\]`，
#      改它会当场破判据。breathe/comet 的条数不受守卫约束。→ ../DECISIONS.md「S14」
#
# ⚠ `[$n]` 那个格式是 verify/S8.sh 的判据：tune_dry_lines 数 `^\[[1-5]/5\]`，
#   solid 支正好 5 条。别改编号格式，也别让 DRY 的附加行顶到行首。

set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=env.sh
. "$ROOT/scripts/env.sh"

HOLD=${HOLD:-3}
DRY=${DRY:-0}
DEC="$ROOT/DECISIONS.md"

show() {                        # show <编号> <人读的说明> <ledcli 参数…>
    local n=$1 d=$2
    shift 2
    echo "[$n] $d"
    if [ "$DRY" = 1 ]; then
        echo "      DRY: ledcli $*"     # 故意缩进：不许顶到行首，否则会被判据数进去
        return 0
    fi
    adb -s "$DEV" shell /data/local/tmp/ledcli "$@"
    sleep "$HOLD"
}

pick() {                        # pick <组名> —— 负责人报编号，当场追加进 DECISIONS.md
    local group=$1 ans=""
    if [ "$DRY" = 1 ]; then
        return 0
    fi
    printf '%s 组看完了，报选中的编号（直接回车 = 先不定）：' "$group"
    read -r ans || ans=""       # 兜 EOF：非终端 stdin 下裸 read 会把 set -e 触发
    if [ -z "$ans" ]; then
        echo "（没报编号，没往 DECISIONS.md 写东西）"
        return 0
    fi
    printf -- '- %s · tune %s 选中 #%s\n' "$(date +%F)" "$group" "$ans" >> "$DEC"
    echo "已追加进 DECISIONS.md：tune $group 选中 #$ans"
}

case "${1:-}" in
  solid)                                    # 常亮的暖白色值
    show 1/5 "常亮暖白 #FF9640" scene solid --color 255,150,64
    show 2/5 "常亮暖白 #FF8020" scene solid --color 255,128,32
    show 3/5 "常亮暖白 #FFB060" scene solid --color 255,176,96
    show 4/5 "常亮暖白 #FF7828" scene solid --color 255,120,40
    show 5/5 "常亮暖白 #FFA050" scene solid --color 255,160,80
    pick solid ;;
  breathe)                                  # period + 谷值下限(--param)；④ 见文件头
    show 1/4 "呼吸 4000ms 下限 40 满亮" scene breathe --color 255,176,96 --bri 255 --period 4000 --param 40
    show 2/4 "呼吸 5000ms 下限 40 满亮" scene breathe --color 255,176,96 --bri 255 --period 5000 --param 40
    show 3/4 "呼吸 4000ms 下限 60 满亮" scene breathe --color 255,176,96 --bri 255 --period 4000 --param 60
    show 4/4 "呼吸 6000ms 下限 40 满亮" scene breathe --color 255,176,96 --bri 255 --period 6000 --param 40
    pick breathe ;;
  comet)                                    # period + 尾长(--param)，param=1 = 硬边跑马灯
    show 1/4 "跑马 1200ms 尾长 4" scene comet --color 0,208,255 --period 1200 --param 4
    show 2/4 "跑马 800ms  尾长 4" scene comet --color 0,208,255 --period 800  --param 4
    show 3/4 "跑马 1200ms 尾长 2" scene comet --color 0,208,255 --period 1200 --param 2
    show 4/4 "跑马 1200ms 硬边"   scene comet --color 0,208,255 --period 1200 --param 1
    pick comet ;;
  gamma)                                    # gamma 不是 ledcli 参数，要重起 daemon
    echo "gamma 只能在 ledd 启动时定：pkill ledd 后分别用 --gamma 2.2 / 2.4 / 2.6 各起一次，"
    echo "每次跑 'tune.sh breathe' 看低亮度段的过渡。定案后写进 run_demo.sh 的启动行。" ;;
  *)
    echo "用法：$0 solid|breathe|comet|gamma"
    exit 2 ;;
esac

if [ "$DRY" = 1 ]; then
    echo "DRY=1：跳过收尾的 ledcli off"
else
    adb -s "$DEV" shell /data/local/tmp/ledcli off
fi
