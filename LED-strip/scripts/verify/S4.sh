#!/usr/bin/env bash
# verify/S4.sh · 两层状态机 + 看门狗 + boot_scene，断言补到 23/23
#
# 与 S3.sh 是同一条命令，只有期望数字不同（18/23 SKIP 5 → 23/23 SKIP 0）。
# 两个文件不合并：账本按步导航，S3 绿 S4 红这个区间必须能分辨。
#
# ── 2026-08-11 审查-4：本文件 `^exit=0$` 的处置定了，**保留不动**（负责人点头）──
#   它与上面那条 `PASS 23/23 FAIL 0 SKIP 0` **冗余**：任何让 exit 非 0 的状态都会同时
#   打破那一行（exit=1 ⇔ FAIL≠0，与 `FAIL 0` 互斥；exit=2 是总条数闸，那时 SELFTEST
#   行根本不打 —— 由 S4補 负例 ④ 实跑记录推出，未另跑变异）。
#   **冗余不是错，代价只是一条噪声；删掉是放宽，所以保留。**
#   （S3.sh 那条 `exit=0` 是另一回事，它对 S3 零独立贡献，理由见那个文件的同名小节。）
#
# 未做时应有的失败（2026-08-10 实跑）：
#   clang: error: no such file or directory: 'led_fx_test.c'
#   S3 已做而 S4 未做时：SELFTEST 行的 SKIP 不为 0（例 PASS 18/23 SKIP 5）
#
# EXPECT: ^SELFTEST led_fx_test PASS 23/23 FAIL 0 SKIP 0$
# EXPECT: ^exit=0$

set -u
cd "$(dirname "$0")/../../ws2812b_spi" || exit 1

rm -f /tmp/fx                        # 防假绿：见 S3.sh

cc -std=c11 -Wall -Wextra -O2 -o /tmp/fx led_fx_test.c -lm || exit 1

/tmp/fx
echo "exit=$?"
