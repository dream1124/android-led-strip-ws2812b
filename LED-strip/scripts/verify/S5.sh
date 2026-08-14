#!/usr/bin/env bash
# verify/S5.sh · ledd 无 socket 的渲染进程：参数解析 + 计时主循环 + --sim + SIGTERM 黑帧
#
# ⚠ 判据是**帧数**不是字节数：按 07 §3.6 的 sim_sink 原文实测，4 秒最亮上界只有
#   46200 字节 —— 原账本写的 >50000 会把正确实现判成失败。
# ⚠ 主机上用 --sim，不用 --abstract（抽象命名空间 socket 是 Linux 独有，
#   macOS 上 sun_path[0]='\0' 会被当空路径）。真板行为由 S12 验。
#
# ── S5补 2026-08-10：两条判据各修一处，都是**收紧**（来龙去脉见 ../../DECISIONS.md S5-8）──
#
# ⚠ ①**计时前必须先预热一次。** macOS 上刚 link 出来的二进制第一次 exec 要付
#   dyld closure + 首次扫描的钱，实测 spawn→第一帧 **0.320 s**（热跑只要 0.002 s），
#   而下面的 4 秒窗口是从 spawn 起算的 —— 等于白送掉 16 帧。同一份**正确实现**，
#   新哈希连跑三次得 174 / 179 / 180（两次低于下界），哈希被系统缓存后才是 185–192。
#   `cc` 每次产出字节相同的二进制，所以**只有改过 ledd.c 之后的第一次**会踩到，
#   偏偏那次最要紧。预热之后新哈希实测稳定在 202 = 201 帧 × 50 FPS + 1 黑帧。
#   ⚠ 别把本脚本和别的重活并行跑：CPU 争抢照样能把 frames 压到 172（实测）。
#
# ⚠ ②**被测实例必须带 `--gamma 1.0`，黑帧判据必须量「整帧全灭」。**
#   原判据是 `tail -c 400 | grep -c '48;2;0;0;0'` ≥1，它是**恒真的**：
#   boot 场景 brightness=20 经默认 gamma 2.4 后每个通道只剩 0/1，全程只出现过五种
#   像素值，`0;0;0` 占了 2340 个像素槽里的 **1770** 个 —— 几乎每帧都含它。
#   实测把 ledd.c 退出黑帧那两行整段删掉，原判据照样打 `blackframes=1`。
#   `--gamma 1.0` 让 boot 场景的像素变成 ~15/9/3（不再被量化成 0/1），
#   于是「整帧全灭」的帧**有且只有一帧**，就是退出黑帧。
#   （与 S3-4「#8 尾长太短」、S4-2「#20 清 overlay 前 overlay 本来就空」同一类错：
#     断言某个东西被清零之前，先保证它平时不是零。这坑在本项目咬第三次了。）
#
# 未做时应有的失败（S5补 后于 2026-08-10 重新实跑，两种都跑了）：
#   ① ledd.c 不存在：
#      clang: error: no such file or directory: 'ledd.c'
#      → 编译即退出，frames= / allblack_frames= 两行都不打
#   ② **退出黑帧被删掉**（本判据真正要拦的那种，旧判据拦不住）：
#      frames=201
#      allblack_frames=0
#
# EXPECT: ^frames=(1[89][0-9]|20[0-9]|21[0-9]|220)$
# EXPECT: ^allblack_frames=1$

set -u
cd "$(dirname "$0")/../../ws2812b_spi" || exit 1

rm -f /tmp/ledd_host /tmp/sim.txt /tmp/ledd.pid   # 防假绿：见 S1.sh

cc -std=c11 -Wall -Wextra -Istub -O2 -o /tmp/ledd_host ledd.c led_effects.c ws2812b.c -lm || exit 1

# 预热（见文件头 ①）：把新二进制首次 exec 的 0.32 s 付掉，再开计时。
# 用 --leds 1 是为了少写点；量的东西与它无关。
/tmp/ledd_host --sim --leds 1 >/dev/null 2>&1 &
warm=$!
sleep 1
kill -TERM "$warm" 2>/dev/null
wait "$warm" 2>/dev/null

/tmp/ledd_host --sim --leds 10 --gamma 1.0 >/tmp/sim.txt 2>&1 &   # --gamma 见文件头 ②
echo $! >/tmp/ledd.pid
sleep 4
kill -TERM "$(cat /tmp/ledd.pid)" 2>/dev/null
sleep 1

# 帧数：4 秒 × 50 FPS ± 10% = 180–220（sim_sink 每帧一个 \r，退出黑帧也算一帧）
echo "frames=$(tr -cd '\r' < /tmp/sim.txt | wc -c | tr -d ' ')"

# 整帧全灭的帧数，必须**恰好 1**（= SIGTERM 之后那一帧）。
# tr 把每个 \r 变成换行 => 一行一帧；再数「整行只由黑像素组成」的行。
ESC=$(printf '\033')
BLK="${ESC}\[48;2;0;0;0m  ${ESC}\[0m"
echo "allblack_frames=$(tr '\r' '\n' < /tmp/sim.txt | grep -c "^\(${BLK}\)\{1,\}$" | tr -d ' ')"
