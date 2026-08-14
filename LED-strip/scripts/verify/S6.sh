#!/usr/bin/env bash
# verify/S6.sh · ledcli.c：7 个子命令 + 9 个选项 + 4 档退出码
#
# 这两条都不需要任何 daemon 存在，所以 ledcli 可以**独立**验收，不构成对 S7 的前向依赖。
#   rc_conn=3 ← 连不上 socket
#   rc_arg=2  ← 参数不认识（注意：参数错要在连接之前就返回 2，不能先去连 socket）
#
# 未做时应有的失败（2026-08-10 实跑）：
#   clang: error: no such file or directory: 'ledcli.c'
#   clang: error: no input files
#   → 编译即退出，没有 rc_conn/rc_arg 行
#
# EXPECT: ^rc_conn=3$
# EXPECT: ^rc_arg=2$

set -u
cd "$(dirname "$0")/../../ws2812b_spi" || exit 1

rm -f /tmp/ledcli_host /tmp/nonexistent.sock      # 防假绿：见 S1.sh

cc -std=c11 -Wall -Wextra -O2 -o /tmp/ledcli_host ledcli.c || exit 1

# 这里不能 set -e：非 0 退出码正是本步要验的东西
/tmp/ledcli_host --path /tmp/nonexistent.sock query
echo "rc_conn=$?"
/tmp/ledcli_host --path /tmp/nonexistent.sock scene 没这个效果
echo "rc_arg=$?"
