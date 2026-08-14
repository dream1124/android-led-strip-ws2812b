#!/usr/bin/env bash
# verify/S7.sh · ledd socket 服务层：--path/--abstract 双 bind、poll 与帧计时合流、ack/info、看门狗
#
# 三条 query 的语义：
#   ①起来就是 boot_scene   → BREATHE(base)
#   ②apply 生效           → COMET(base)
#   ③3 秒看门狗超时回落    → BREATHE(base)
# **三条全一样就是没做完**（要么 apply 没生效，要么看门狗没接）。
# 所以本脚本额外打一行机器可判的 SEQ=，check.sh 认它；三条原始 query 也照打，方便人看。
# （SEQ= 这行是 S0 加的，不在 10-步骤卡原文里；理由见 ../DECISIONS.md「S0-4」）
#
# ⚠ 主机上必须 --path，不能 --abstract（macOS 无抽象命名空间）。上板时才切 --abstract ledd。
# ⚠ 依赖 S6 产出的 /tmp/ledcli_host：本脚本会自己重编它，不吃上一轮的残留。
#
# 未做时应有的失败 —— 两种，都是实跑过的（2026-08-10）：
#   ① S5 之前（ledd.c 还不存在）：
#        clang: error: no such file or directory: 'ledd.c'  （led_effects.c / ws2812b.c 各一行）
#        → 编译即退出，没有 SEQ= 行
#   ② **S5 已落地、socket 层还没写时**（本步真正的负例，原注释漏了这一种）：
#        ledd 起得来也在渲染，但从不 bind，于是四次 ledcli 各打一行
#        `ledcli: 连不上 /tmp/ledd.sock: No such file or directory`,
#        最后 `SEQ=||`（三段全空）→ 判据红。
#        本行 2026-08-10 · S7 开工前实跑补记：①已经量不到本步了，因为 S5 之后 ledd.c 一直在。
#
# ⚠ 这条 SEQ= 判据的覆盖面比看起来窄很多：它只钉住「看门狗接进主循环」。
#   2026-08-10 实测 6 个变异只抓到 1 个 —— dirty 重置计时 / 短包丢弃 / LEVEL 不回包 /
#   fx 取当前生效层，这四条改坏了 SEQ= 照样全绿（本脚本从不发 overlay、level 和短包，
#   而 COMET 是动画场景，20 ms 的计时差看不出来）。四条另有探针取证，
#   见 ../../DECISIONS.md「S7-6」与 09 施工日志同日条目。**别把 SEQ= 绿当成 socket 层全对。**
#
# ⚠⚠ **2026-08-11 审查-4：上面那段「覆盖面窄」的话已经修掉了**（负责人点头）。
#   S7-6 当初为四个抓不到的变异另写了 P1–P4 四条探针，但**探针没入库** ——
#   于是那四维一直没有常驻判据。本轮把四条全部落成 `# EXPECT`：
#     ovl_fx          ← P1 变异⑤ fx 取当前生效层
#     short_pkt_reply ← P2 变异③ 短包丢弃
#     level_ack_reply ← P3 变异④ LEVEL 不回包
#     dirty_frames    ← P4 变异② dirty 重置帧计时
#   **不往仓库加第二个协议客户端**（S6 那轮的 mock 就是因此没入库）：P2/P3 用
#   `nc -U` 直接发字节，`ledcli raw` 做不到 —— 它要求正好 64 个 hex（32 字节，发不出短包），
#   而且对 `LED_CMD_LEVEL` 强制 `REPLY_NONE`（不等回包，也就观测不到 daemon 有没有多回）。
#
#   ⚠ **两条「等于零」的判据各自都配了非零对照，这是本项目咬过三次的坑**
#     （S3-4 尾长太短 / S4-2 清 overlay 前 overlay 本来就空 / S5補 黑帧恒真）：
#     · `query_reply=32` 对 `short_pkt_reply=0` / `level_ack_reply=0` ——
#       先证明「回包」这件事 nc 观测得到，否则那两个 0 只是「探针根本收不到东西」。
#     · `idle_frames=[01]` 对 `dirty_frames` —— 先证明场景真降到了 1 Hz，
#       否则动画场景下靠 50 FPS 就能白拿满分。
#
# 未做时应有的失败（这四条 2026-08-11 实跑，是真的把四个变异逐个重放）：
#   变异② `if (eng.dirty)` 那两行删掉 → `dirty_frames=1`（只等到 1 Hz 的 tick）
#   变异③ 不查包长（任何非空 recv 当整包）→ `short_pkt_reply=32`（把短包当整包回了 info）
#   变异④ 去掉 `m.cmd != LED_CMD_LEVEL` → `level_ack_reply=8`
#   变异⑤ `effective_fx` 恒返回 base   → `ovl_fx=SOLID(overlay)`
#     ⚠ 是 `SOLID(overlay)` 不是 `SOLID(base)` —— `layer` 那半边由 `overlay_active`
#       另算（ledd.c:225），变异只动了 effect。**这行原本按推演写成 base，实跑后改正。**
#   —— 四个变异各自只打红对应的那一条，另六条全绿。**一条判据一个负例、互不交叉。**
#   这四条同时也是 S5 那条 `frames` 之外，`led_engine_is_animated` 的第二张回归网:
#   `idle_frames=[01]` 要求 SOLID 场景真的降到 1 Hz，恒 1 的话它会变成 ~35。
#
# EXPECT: ^SEQ=BREATHE\(base\)\|COMET\(base\)\|BREATHE\(base\)$
# EXPECT: ^query_reply=32$
# EXPECT: ^short_pkt_reply=0$
# EXPECT: ^level_ack_reply=0$
# EXPECT: ^ovl_fx=COMET\(overlay\)$
# EXPECT: ^idle_frames=[01]$
# EXPECT: ^dirty_frames=[5-7]$

set -u
cd "$(dirname "$0")/../../ws2812b_spi" || exit 1

rm -f /tmp/ledd_host /tmp/ledcli_host /tmp/ledd.sock /tmp/sim.txt /tmp/ledd.pid   # 防假绿

cc -std=c11 -Wall -Wextra -Istub -O2 -o /tmp/ledd_host ledd.c led_effects.c ws2812b.c -lm || exit 1
cc -std=c11 -Wall -Wextra -O2 -o /tmp/ledcli_host ledcli.c || exit 1

/tmp/ledd_host --sim --leds 10 --path /tmp/ledd.sock >/tmp/sim.txt 2>&1 &
echo $! >/tmp/ledd.pid
sleep 1

q() { /tmp/ledcli_host --path /tmp/ledd.sock query 2>&1; }
fx() { sed -n 's/.*fx=\([A-Z]*([a-z]*)\).*/\1/p' <<<"$1" | head -1; }

Q1=$(q); echo "$Q1"
/tmp/ledcli_host --path /tmp/ledd.sock scene comet --color 0,208,255 --period 1200 --param 4
sleep 1
Q2=$(q); echo "$Q2"
sleep 4                       # 跨过 3 秒看门狗
Q3=$(q); echo "$Q3"

# ── 以下四条是 2026-08-11 审查-4 把 S7-6 的 P1–P4 探针落成常驻判据（负责人点头）──
# 必须排在 Q3 之后：它们会发命令喂狗，放前面会把 SEQ= 的看门狗回落那一段冲掉。
# 每条都配了**非零对照**，理由见文件头 ⚠⚠。

# P2/P3：用 nc -U 直接发字节（不往仓库加第二个协议客户端，见文件头 ⚠⚠）
# 包头：magic@0=0xA5 ver@1=1 cmd@2 layer@3 seq@4..5 flags@6..7（LED_FLAG_ACK=0x0001 小端）
printf '\xA5\x01\x08\x00\x00\x00\x01\x00'            > /tmp/p_short.bin   # 8 字节 QUERY+ACK
cp /tmp/p_short.bin /tmp/p_query.bin; head -c 24 /dev/zero >> /tmp/p_query.bin   # 补满 32
printf '\xA5\x01\x03\x00\x00\x00\x01\x00'            > /tmp/p_level.bin   # LEVEL+ACK
head -c 24 /dev/zero >> /tmp/p_level.bin

# 非零对照（先证明「回包」这件事本身观测得到）：完整 32 字节 QUERY+ACK 必须回 32
nc -U -w 1 /tmp/ledd.sock < /tmp/p_query.bin > /tmp/p_query.out
echo "query_reply=$(wc -c < /tmp/p_query.out | tr -d ' ')"
# P2 短包丢弃：8 字节包必须**一个字节都不回**（变异③ 把它当整包，回 32）
nc -U -w 1 /tmp/ledd.sock < /tmp/p_short.bin > /tmp/p_short.out
echo "short_pkt_reply=$(wc -c < /tmp/p_short.out | tr -d ' ')"
# P3 LEVEL 不回包：即使置了 ACK 位也不回（变异④ 回 8 字节 ack）
nc -U -w 1 /tmp/ledd.sock < /tmp/p_level.bin > /tmp/p_level.out
echo "level_ack_reply=$(wc -c < /tmp/p_level.out | tr -d ' ')"

# P1 fx 取当前生效层：挂一个 60 秒的 overlay，query 必须报 overlay 那一层
/tmp/ledcli_host --path /tmp/ledd.sock scene solid --color 10,10,10 >/dev/null 2>&1
/tmp/ledcli_host --path /tmp/ledd.sock overlay comet --duration 60000 \
                 --color 0,208,255 --period 1200 --param 4 >/dev/null 2>&1
echo "ovl_fx=$(fx "$(q)")"

# P4 dirty 重置帧计时：静态场景下每条新命令都要立刻出一帧，不许等下一个 1 Hz tick
frames_now() { tr -cd '\r' < /tmp/sim.txt | wc -c | tr -d ' '; }
/tmp/ledcli_host --path /tmp/ledd.sock off >/dev/null 2>&1          # 清掉上面那个 overlay
/tmp/ledcli_host --path /tmp/ledd.sock scene solid --color 10,10,10 >/dev/null 2>&1
sleep 1                                                             # 等主循环降到 1 Hz
# 非零对照（先证明它真降到 1 Hz 了）：0.7 秒不发命令，最多 1 帧。
# 少了这条，dirty_frames 在动画场景下靠 50 FPS 就能白拿满分。
b=$(frames_now); sleep 0.7; echo "idle_frames=$(( $(frames_now) - b ))"
b=$(frames_now)
for i in 1 2 3 4 5; do
    /tmp/ledcli_host --path /tmp/ledd.sock bri $((200+i)) >/dev/null 2>&1
    sleep 0.15
done
echo "dirty_frames=$(( $(frames_now) - b ))"   # 5 条命令 → 5 帧，最多再撞上 1~2 个 tick

kill -TERM "$(cat /tmp/ledd.pid)" 2>/dev/null

echo "SEQ=$(fx "$Q1")|$(fx "$Q2")|$(fx "$Q3")"
