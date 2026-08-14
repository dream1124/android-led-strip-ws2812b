#!/usr/bin/env bash
# verify/S16.sh · 回填文档：把施工期的偏离标记整理成正文，勾 DoD，收尾
#
#   s_rows=17          账本进度表里 W 窗口的步骤行数（S0–S16；T7 那行窗口是「—」不计）
#   not_started=0      **只数表格行**。原账本写的 grep -c "未开始" 会一直数到图例正文
#                      那两行，永远到不了 0 —— 这是上一版 17 条里坏掉的 5 条之一。
#   blocked=0          **阻塞行也要清零**。not_started 只数「未开始」，数不到「阻塞」——
#                      2026-08-10 实测：1 行阻塞 + 1 行未开始 → not_started=1，
#                      三步全阻塞时 not_started 可以是 0 而活没干完。
#                      eye_quotes≥4 间接兜得住（阻塞时它是 0），但「还剩几步阻塞着」
#                      在 S16 里本来是隐形的。见 ../DECISIONS.md「S0-15」。
#   deviation_marks=0  施工期插在 05/06/07 里的 `> ⚠ 实现偏离 …` 行已全部整理进正文
#   eye_quotes ≥4      施工日志里「人眼确认」原话条数，必须 ≥ 状态列里带「眼」的行数
#   dirty=0            工作区干净 = 账本已入库
#
# ⚠ 后两条的 grep 被 S0 收紧过，卡里的原文是坏的（2026-08-10 实跑发现）：
#   `grep -rn '实现偏离'` 命中 **4** 行，全是这条约定自己的说明文字（09 §183–184、
#   10 §390/§394），**deviation_marks=0 永远达不到**。已改成只认行首的固定格式
#   `^> ⚠ 实现偏离 `（约定本来就要求这个格式，正是为了可 grep）。
#   `grep -c '人眼确认'` 同理命中 09 §154–155 两行说明文字，白送 2 分。理由见 S0-6。
#
# ⚠⚠ **eye_quotes 被收紧了两次，第二次的原因值得记住。**
#   S0 那次把它收紧成「行首 `- ` + 人眼确认（负责人原话）」之后，我在施工日志里写了
#   一行说明**引用了那个模式本身** —— 那行日志自己就以 `- ` 开头，于是命中了自己写的
#   判据，eye_quotes 白涨 1。和它原本要修的 bug 是同一个类，只是深了一层。
#   现在按**真实日志行的结构**锚定：日期 + `· S1[234] ·` + 「人眼确认…」+ 全角冒号 + 开引号。
#   实跑（2026-08-10）：当前账本 0；塞两条真的进副本 → 2；三种写歪的（缺「负责人原话」、
#   行首有缩进、没有日期）全不算。见 ../DECISIONS.md「S0-16」。
#   **通用教训：判据别锚在「有辨识度的字符串」上 —— 文档迟早会引用那个字符串。
#   要锚在真实数据的结构上（日期格式、步号范围、标点），文档写不出那个形状。**
#
# 未做时应有的失败（2026-08-10 实跑，收紧后）：
#   s_rows=17 / not_started=17（S0 也还没翻牌）/ deviation_marks=0 / eye_quotes=0 / dirty=1
#   —— deviation_marks 在**开工前**天然是 0，单看它分不出「没开工」和「已收尾」，
#      所以它不能单独当判据；能定住这一步的是 not_started=0 和 eye_quotes≥4。
#
# EXPECT: ^s_rows=17$
# EXPECT: ^not_started=0$
# EXPECT: ^blocked=0$
# EXPECT: ^deviation_marks=0$
# EXPECT: ^eye_quotes=([4-9]|[1-9][0-9]+)$
# EXPECT: ^dirty=0$

set -u
cd "$(dirname "$0")/../.." || exit 1

L="Implementation plan/09-进度账本.md"

echo "s_rows=$(grep -cE '^\| W[0-9]+ \| \*\*S[0-9]+' "$L" | tr -d ' ')"
echo "not_started=$(grep -cE '^\| W[0-9]+ \| \*\*S[0-9]+.*\| 未开始 \|' "$L" | tr -d ' ')"
echo "blocked=$(grep -cE '^\| W[0-9]+ \| \*\*S[0-9]+.*\| 阻塞' "$L" | tr -d ' ')"
echo "deviation_marks=$(grep -rn '^> ⚠ 实现偏离 ' "Implementation plan"/*.md | wc -l | tr -d ' ')"
echo "eye_quotes=$(grep -cE '^- [0-9]{4}-[0-9]{2}-[0-9]{2} · S1[234] · 人眼确认（负责人原话）：「' "$L" | tr -d ' ')"
echo "dirty=$(git status --short | wc -l | tr -d ' ')"
