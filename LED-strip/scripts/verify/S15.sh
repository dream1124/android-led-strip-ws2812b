#!/usr/bin/env bash
# verify/S15.sh · 挂机读数：30 秒收尾，不占窗口
#
# NEEDS-BOARD
#
# ⚠⚠ 本脚本 2026-08-10 **未实跑**（当天板子其实在线，但 soak.log 还不存在）。同 S12.sh 的告示。
#
# ⚠⚠ **本步之前绝对不许跑 09 §R1 上板清场。** R1 的处置动作里有
#    `pkill -f /data/local/tmp/ledd`，而下面读的 soak.log 正是 S13 ⑤ 起的那个 daemon 在写 ——
#    清场 = 亲手杀掉被测对象，30 分钟数据当场归零且不可恢复（只能重跑 S13 ⑤ 再等 30 分钟）。
#    R1 只适用于 S12/S13/S14。09 第 1 条原写「S12–S15」，2026-08-10 更正。
#
# 采样是 S13 ⑤ 起的后台循环，本步只回来读。**不要在这里写 sleep 1800 的前台 adb shell**
# —— 超过 Bash 工具 10 分钟上限，跑不完。
#
#   soak_lines ≥30   daemon 活满 30 分钟没死（每 60 秒一行）
#   rss_ok     =1     首行 RSS >0 **且末行 RSS >0** 且 末行 ≤ 首行 × 1.05。
#                     **不是「两个数字相同」**：RSS 会因页回收/日志缓冲正常抖动几十 KB，
#                     要求逐字节相同必假红。
#   stat_lines ≥30   S5 定的那条 stderr 统计，累计帧数应 ≈ 50 × 经过秒数
#                     —— 这是「动画无漂移」唯一的客观判据。
#   gap_ok     =1     相邻两次采样间隔 ≤90 秒（采样周期 60 秒，留 50% 余量）
#   same_boot  =1     首次采样发生在**本次开机之后**
#
# ⚠⚠ 后两条是 **A-7 · 2026-08-12 新增**（新增 = 收紧，上面三行 # EXPECT 一个字没动）。
#   起因：这块板会被**整机统一固件升级**，而 /data/local/tmp **在普通重启后仍然存在**
#   （只有整机刷机才清）。S13 ⑤ 用 `>>` 追加、本脚本用 head -1 / tail -1 / wc -l 读 ——
#   **S13 跑两次（它第 ① 步自己就 adb reboot）就会把两段接起来**：两段各 15 分钟凑成
#   soak_lines=30、rss_ok 拿断口两侧比，三条判据全绿，而「daemon 活满 30 分钟没死」是假的。
#   gap_ok 抓断口，same_boot 抓「这批数据里混了上次开机的样本」。
#   源头那一侧已在 S13 ⑤ 加了 `rm -f soak.log`，这里是兜底 —— 两条都要，因为 soak.log
#   也可能是别人手工起的。
#
# ⚠ 判定逻辑（两条 awk）2026-08-12 用**合成数据**跑过正反例，整脚本要等 S13 ⑤ 起了
#   真采样才能实跑。**合成实测 10 例（2026-08-12，输出复制粘贴，全部与期望一致）**：
#     gap_ok    连续 5 个 60 秒间隔               → 1
#     gap_ok    中间插一个 700 秒断口（重启）      → 0
#     gap_ok    正好 90 秒（边界内）              → 1
#     gap_ok    91 秒（越界）                     → 0
#     gap_ok    时钟被往回拨（负差值）             → 0
#     gap_ok    只有 1 行                         → 0（NR>=2 的闸）
#     gap_ok    空文件                            → 0
#     same_boot 首样在开机之后                     → 1
#     same_boot 首样早于开机 100 秒（上次开机残留） → 0
#     same_boot 空文件                            → 0
#
# ⚠⚠ **`rss_ok` 的 `b>0`：S16 · 2026-08-13 补的一道闸（负责人点头，方向是收紧）。**
#   原判据 `(a>0 && b<=a*1.05)` **缺末行的下闸**：daemon 中途死掉时 `tail -1` 拿到的
#   末行可能只剩时间戳、或整行为空 ⇒ `b=0` ⇒ `0 <= a*1.05` 成立 ⇒ **判据反而变绿**。
#   也就是「被测对象死了」这件事会让判据更容易过 —— 本项目「判据绿了但没量到东西」的
#   又一形态，而且方向最坏。2026-08-12 那次是 gap_ok/same_boot 间接兜住的（daemon 死了
#   会出断口），**那是运气不是设计**。
#   ⚠ 这是**纯收紧**：`# EXPECT: ^rss_ok=1$` 那一行**一个字没动**，改的只是 rss_ok 的算法。
#   **合成实测 6 例（2026-08-13，走 63–74 行同一条解析路径，输出复制粘贴）**：
#     first="… 128" last="… 128"   真实数据          → 旧 1 / 新 1
#     first="… 128" last="… 134"   正常抖动(边界内)   → 旧 1 / 新 1
#     first="… 128" last="… 135"   真涨(越界)        → 旧 0 / 新 0
#     first="… 128" last="<只剩时间戳>"  daemon 死    → **旧 1 / 新 0**  ← 修的就是这个
#     first="… 128" last=""        末行整行为空       → **旧 1 / 新 0**
#     first=""      last=""        空文件            → 旧 0 / 新 0
#   ⚠ **真板端到端负例没造** —— 那要往板上写一个坏的 soak.log，而 S15 已验、板上那份
#   是它的原始物证。合成验证覆盖的是判定逻辑本身（与 A-7 验 gap_ok/same_boot 同法）。
#
# EXPECT: ^soak_lines=([3-9][0-9]|[1-9][0-9][0-9]+)$
# EXPECT: ^rss_ok=1$
# EXPECT: ^stat_lines=([3-9][0-9]|[1-9][0-9][0-9]+)$
# EXPECT: ^gap_ok=1$
# EXPECT: ^same_boot=1$

set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 1
# shellcheck source=../env.sh
. "$ROOT/scripts/env.sh"

adb connect "$DEV" >/dev/null 2>&1 || true
adb -s "$DEV" wait-for-device || exit 1

RAW=$(adb -s "$DEV" shell "head -1 /data/local/tmp/soak.log; tail -1 /data/local/tmp/soak.log; wc -l < /data/local/tmp/soak.log; grep -c '^stat ' /data/local/tmp/ledd.log" 2>&1)
echo "$RAW"

FIRST=$(sed -n '1p' <<<"$RAW" | tr -d '\r')
LAST=$(sed  -n '2p' <<<"$RAW" | tr -d '\r')
LINES=$(sed -n '3p' <<<"$RAW" | tr -d ' \r')
STATS=$(sed -n '4p' <<<"$RAW" | tr -d ' \r')

R0=$(awk '{print $2+0}' <<<"$FIRST")
R1=$(awk '{print $2+0}' <<<"$LAST")
echo "rss_first=$R0"
echo "rss_last=$R1"
echo "soak_lines=${LINES:-0}"
echo "stat_lines=${STATS:-0}"
# b>0 那个闸是 S16 · 2026-08-13 补的，见文件头「rss_ok 的 b>0」。别删。
echo "rss_ok=$(awk -v a="$R0" -v b="$R1" 'BEGIN{print (a>0 && b>0 && b<=a*1.05)?1:0}')"

# ---- A-7 · 2026-08-12 新增：连续性与同一次开机 --------------------------------
# 另起一次 adb 往返，不动上面那段 —— 上面三条判据已入库，碰它的解析位置就是拿已验的东西冒险。
RAW2=$(adb -s "$DEV" shell "cut -d' ' -f1 /data/local/tmp/soak.log 2>/dev/null; echo ----; cat /proc/uptime; echo ----; date +%s" 2>&1 | tr -d '\r')
seg2() { awk -v n="$1" 'BEGIN{s=1} /^----$/{s++; next} s==n{print}' <<<"$RAW2"; }
TS=$(seg2 1)
UP=$(seg2 2 | awk '{printf "%d", $1+0}')
NOW=$(seg2 3 | head -1 | tr -dc '0-9')
BOOT_AT=$(( ${NOW:-0} - ${UP:-0} ))
echo "boot_at=$BOOT_AT"
# 采样周期 60 秒，>90 秒就是断过；负差值说明时钟被往回拨或两段日志拼在了一起
echo "gap_ok=$(awk -v m=90 'NR==1{p=$1+0;next}{d=($1+0)-p; if(d>m||d<0) bad=1; p=$1+0} END{print (NR>=2 && !bad)?1:0}' <<<"$TS")"
echo "same_boot=$(awk -v b="$BOOT_AT" 'NR==1{ok=(($1+0)>=b)} END{print (NR>=1 && ok)?1:0}' <<<"$TS")"
