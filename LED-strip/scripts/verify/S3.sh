#!/usr/bin/env bash
# verify/S3.sh · 效果引擎渲染层 + 后处理链，断言 #1–15 + #21–23 共 18 条
#
# ⚠ 命令行里**没有** led_effects.c：led_fx_test.c 用 #include "led_effects.c"
#   （和 enc_test.c 同风格）。带上必 duplicate symbol；不 include 又必 symbol not found。
#   05 §7 的 build_ledd.sh 骨架抄下来原样是坏的，S8 要同步去掉。
#
# ── 判据换过一次（S4补 · 2026-08-10，负责人点头，理由见 ../../DECISIONS.md「S4补-1」）──
#   旧判据（已作废，别恢复）：^SELFTEST led_fx_test PASS 18/23 FAIL 0 SKIP 5$
#   S3.sh 与 S4.sh 跑的是同一个二进制，而 S4 的交付物就是把 SKIP 5 变成 SKIP 0
#   —— 旧判据从 S4 翻牌那一刻起**永远达不成**。现在只量 S3 自己那 18 条，
#   S4 做没做都不影响；`FAIL 0` 由 `exit=0` 覆盖（自检 FAIL 非 0 时退出码就是 1）。
#   这是收紧不是放宽：见下面四条实跑负例，旧判据能抓的它全抓，还多抓了半成品那条。
#
# 未做时应有的失败（四条都是 2026-08-10 实跑，不是推演）：
#   ① 本步完全没做（led_fx_test.c 不存在）：
#        clang: error: no such file or directory: 'led_fx_test.c'
#        → S3SUBSET / exit= 两行都不打（编译失败即退出）
#   ② S3 只做到一半（副本里把 #12 起全部按 SKIP 计，等价施工中途）：
#        S3SUBSET ok=11/18
#        SELFTEST led_fx_test PASS 11/23 FAIL 0 SKIP 12
#        exit=0                  ← **注意 exit 是 0**：半成品只有 S3SUBSET 那行抓得住
#   ③ 渲染层被后续步骤改坏（副本里把 COMET 的 decay 底数 0.05 改成 0.5，#12 的硬边没了）：
#        #12 FAIL COMET param=1：只有 1 颗接近 color，其余 9 颗接近 color2（硬边退化）
#        S3SUBSET ok=17/18
#        SELFTEST led_fx_test PASS 22/23 FAIL 1 SKIP 0
#        exit=1                  ← 两条 EXPECT 同时红
#   ④ 有人整条删断言（副本里让 #20 不再计数，总条数 22 != 23）：
#        自检自己写漏了：实际 22 条 != 断言表的 23 条
#        → S3SUBSET 那行**根本不打**（它排在总条数闸之后），exit=2，S3 和 S4 一起红
#
# 分母 18 写死在自检里（LED_FX_S3_SUBSET），归类在 chk() 内部按断言号做。
# 逐条打印的 `  #12 OK …` 行**不是判据**，别去 grep 它 —— 那行的格式没有承诺。
#
# ── 2026-08-11 审查-4：`^exit=0$` 的处置定了，**保留不动**（负责人点头）──
#   审查实测（把 LED_WATCHDOG_MS 3000 改成 300000，一个纯 S4 的回归）：
#   `S3SUBSET ok=18/18` 照绿，而 `exit=0` 红 → S3 整体红。所以这条判据对 **S3 自己的
#   交付物零独立贡献** —— S3 那 18 条由 `S3SUBSET` 覆盖，总条数闸由「S3SUBSET 那行
#   根本不打」覆盖（负例 ④），它唯一独立管到的是 #16–20，也就是 S4 名下的断言。
#   **仍然保留，三个理由**：① 删掉是放宽，本项目唯一能让所有「已验」一次性作废的操作;
#   ② 它多守一层「整个二进制健康」，代价只是 S4 回归时两步一起红（**假红，不漏 bug**）;
#   ③ 上面那句「两个文件不合并」的理由**没有被它破坏** —— 需要分辨的区间是「S4 **未做**」,
#      而 SKIP 不置 fail，那个状态下 `exit=0` 照样成立（S3 落地当天实测就是
#      `PASS 18/23 FAIL 0 SKIP 5` + `exit=0`，S3 绿 S4 红）。
#   ⚠ 审查报告 F-3 第一版写成「不合并的理由实际不成立」，**那句是错的、已更正**：
#     实测到的是「S4 **回归**会连坐」，不是「S4 未做会连坐」，两者差别很大。
#
# EXPECT: ^S3SUBSET ok=18/18$
# EXPECT: ^exit=0$

set -u
cd "$(dirname "$0")/../../ws2812b_spi" || exit 1

rm -f /tmp/fx                        # 防假绿：编译失败时不许跑上一轮的 /tmp/fx

cc -std=c11 -Wall -Wextra -O2 -o /tmp/fx led_fx_test.c -lm || exit 1

# 这里不能 set -e：半成品阶段 /tmp/fx 退出码非 0 是正常的，还得让 exit= 行打出来
/tmp/fx
echo "exit=$?"
