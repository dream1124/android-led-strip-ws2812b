#!/usr/bin/env bash
# verify/S2.sh · 编码层库化：ws2812b.h/.c 抽出，rk3576 改调库，enc_test 同步
#
# ⚠ `-o enc_test` 是**重新编译**，不是跑 2026-08-05 那个旧二进制。
#    直接 ./enc_test 是假绿：S2 会改 enc_test.c，改坏了旧二进制照样打「全部通过」。
# ⚠ 不许改 enc_test 的输出格式 —— 它是 R0 回归基线。
#
# ── 2026-08-11 审查后收紧两处（负责人点头，来龙去脉见 ../../DECISIONS.md「审查-2」）──
#
# ⚠ ①**四个符号判据加了 `awk '$2=="T"'`，只认「本目标文件真的定义了它」。**
#   原管道是 `nm -g … | grep -Eo 'ws2812b_(open|show|close|frame_bytes)' | sort -u`,
#   `grep -Eo` 只抽名字、把 `nm` 的类型列丢了 —— 于是一个**只引用、一个也不定义**的
#   目标文件（`nm` 打的全是 `U`）照样让四条判据全绿。审查时实跑取证：另写一个只有四条
#   extern 声明加一个调用它们的函数的 .c，编成 .o 喂给原管道，四个名字**一个不少**。
#   加 T 过滤之后同一个 .o 输出为空（四条全红），而真的 ws2812b.o 仍原样打出四个名字
#   —— **所以四条 EXPECT 的字面一个字没动**，这是收紧不是换判据。
#
# ⚠ ②**新增一条 `ws2812b_rk3576.c` 的编译闸。** 本步的交付物之一是「rk3576 改成调库」,
#   而审查发现**全仓库没有任何脚本编译过这个文件** —— 唯一的执行点是下面那条
#   `rk3576_calls` 的 `grep -c`，它是含注释也算的纯文本匹配，把真调用换成一句提到
#   `ws2812b_open` 的注释，判据照样给 1（实跑取证）。同期还量到：入库的
#   `ws2812b_rk3576` 二进制停在 2026-08-05，比 S2 改写的源早 5 天，而 S12 要推的就是它。
#   **本闸只保证这个文件编得过、且是对着当前 ws2812b.h 的 API 编的**；它挡不住
#   「保留 include、只在注释里提一句」那种状态 —— 那个洞由下面 ③ 补上。
#
# ⚠ ③**`rk3576_lib_ref=1`（2026-08-11 第二轮点头后新增，见 ../../DECISIONS.md「审查-3」）**：
#   ② 的编译闸落地后剩下的洞是「保留 `#include`、代码里不再调、只在注释里提一句
#   `ws2812b_open`」—— 那种状态编译过得去、`rk3576_calls` 也照样给 1。
#   补法是去看**链接器视角的事实**：编出来的 `/tmp/rk.o` 里必须有一条对 `ws2812b_open`
#   的**未定义引用**（`nm` 打 ` U _ws2812b_open`）。**注释伪造不出一条未定义引用**,
#   所以这条判据锚在真实数据的结构上，不是锚在「文件里有这个字符串」上（同 S0-16 的教训）。
#   ⚠ 它量的是「有对该符号的引用」，不是「引用出现在正确的位置/次数」——
#   别把它当成 `ws2812b_rk3576.c` 逻辑正确的证明，那件事归 S12 的 `pat` 逐颗回归。
#
# 未做时应有的失败（2026-08-10 实跑）：
#   clang: error: no such file or directory: 'ws2812b.c'
#   clang: error: no input files
#   → 没有任何 ws2812b_* 符号名输出
#
# 上面两处收紧的负例（2026-08-11 实跑，输出原样抄下来，不是推演）：
#   ① `ws2812b.c:214` 的 ws2812b_frame_bytes 定义前加 static（= 不再是库的对外 API）：
#        ws2812b.c:214:15: error: static declaration of 'ws2812b_frame_bytes' follows
#          non-static declaration
#        ./ws2812b.h:22:8: note: previous declaration is here
#        → 头文件那条非 static 声明让它**在编译期就挂**，四条符号判据一条都不打，S2 红。
#        ⚠ 所以在本项目的实际形态下，「改成 static」比 T 过滤更早一步就被挡住了 ——
#          T 过滤真正要拦的是**能编过、却只引用不定义**那种状态，那个负例只能用另写的
#          .o 跑（审查时跑过：四个名字经原管道全打、经新管道全空）。
#   ② `ws2812b_rk3576.c` 删掉 `#include "ws2812b.h"`（= 改回自己拼字节）：
#        ws2812b_rk3576.c:70:5: error: use of undeclared identifier 'ws2812b_ctx'
#        （后面还有 use of undeclared identifier 'c'、call to undeclared function
#          'ws2812b_open' 等数条）
#        → 编译闸 exit 1。**四个符号名仍会打**（它们排在编译闸之前），
#          但 rk3576_calls / 全部通过 / enc_ok 三行都不打，S2 红。
#
# EXPECT: ^ws2812b_close$
# EXPECT: ^ws2812b_frame_bytes$
# EXPECT: ^ws2812b_open$
# EXPECT: ^ws2812b_show$
# EXPECT: ^rk3576_calls=[1-9][0-9]*$
# EXPECT: ^rk3576_lib_ref=1$
# EXPECT: ^全部通过$
# EXPECT: ^enc_ok=50$

set -u
cd "$(dirname "$0")/../../ws2812b_spi" || exit 1

rm -f /tmp/ws.o /tmp/rk.o            # 防假绿：见 S1.sh 同一行的注释

cc -std=c11 -Wall -Wextra -Istub -c ws2812b.c -o /tmp/ws.o || exit 1
# awk '$2=="T"' = 只认「本目标文件真的定义了它」，不认 U（仅引用）。见文件头 ①
nm -g /tmp/ws.o | awk '$2=="T"{print $3}' | grep -Eo 'ws2812b_(open|show|close|frame_bytes)' | sort -u
# 编译闸：本步「rk3576 改成调库」原先没有任何执行点。见文件头 ②
cc -std=c11 -Wall -Wextra -Istub -c ws2812b_rk3576.c -o /tmp/rk.o || exit 1
echo "rk3576_calls=$(grep -c ws2812b_open ws2812b_rk3576.c)"
# 真正钉住「代码里确实在调库」的是下面这条：编出来的 .o 里必须有一条对 ws2812b_open 的
# **未定义引用**（nm 打 U）。注释伪造不出未定义引用，所以它补掉了 rk3576_calls 的洞。见文件头 ③
echo "rk3576_lib_ref=$(nm /tmp/rk.o | grep -cE ' U _?ws2812b_open$' | tr -d ' ')"
cc -Wall -Wextra -O2 -Istub -o enc_test enc_test.c -lm || exit 1
./enc_test | tail -1
echo "enc_ok=$(./enc_test | grep -c OK | tr -d ' ')"
