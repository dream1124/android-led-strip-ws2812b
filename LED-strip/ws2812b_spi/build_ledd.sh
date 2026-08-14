#!/usr/bin/env bash
# ws2812b_spi/build_ledd.sh · 交叉编译 ledd / ledcli（aarch64 静态）+ 主机自检
# S8 · 2026-08-11 · 骨架出处 ../Implementation plan/05-工程结构与任务分解.md §7
#
# 相对 05 §7 骨架有四处改动，逐条记在 ../DECISIONS.md「S8-1」「S8-2」：
#   ① 自检编译行**去掉 led_effects.c**。led_fx_test.c 是 `#include "led_effects.c"` 进去的
#      （它要打 render_fx / postprocess 这些 static 函数），两个都上命令行必
#      `duplicate symbol '_led_engine_init'`。05 §7 那条「⚠ 实现偏离 · S3」已写明，
#      正本形态见 ../scripts/verify/S3.sh 与 S4.sh 的编译行。
#   ② `Z=(...)` 数组补 `-std=c11`。骨架漏了，而 led_proto.h 的 _Static_assert 要 C11
#      （本项目其它编译行全都带）。
#   ③ 末行 echo 从骨架的「主机自检通过」改成「主机自检 PASS n/m」——
#      ../scripts/verify/S8.sh 的 EXPECT 是 `^OK: ledd / ledcli 已编译，主机自检 PASS 23/23$`。
#   ④ **那个分数不许硬编码**，从 led_fx_test 的真实末行里抽。骨架写的是
#      `./led_fx_test` 裸调 + 紧跟一句写死字符串的 echo，只靠 set -e 挡着 ——
#      2026-08-11 实测 set -e 确实挡得住「自检退出码非 0」（变异②抓到，见 09 施工日志），
#      但它挡不住「退出码 0 而分数变了」：那时硬编码的 echo 照样打 PASS 23/23。
#      本项目已连着四步栽在这种「恒真断言」上（S3-4/S4-2/S5补/S6 变异③），所以这里
#      直接读真值：末行必须整行匹配 `SELFTEST led_fx_test PASS n/m FAIL 0 SKIP 0`，
#      否则不打 OK 行、退出 1。这是**收紧**，verify/S8.sh 的 EXPECT 一个字没动。
#
# ⑤（2026-08-11 审查后加，负责人点头，见 ../DECISIONS.md「审查-3」）
#   **`ws2812b_rk3576` 也在这里重编。** 审查量到：入库的那个二进制停在 2026-08-05 08:58,
#   而 S2 在 08-10 09:03 把 `ws2812b_rk3576.c` 改成了调库 —— 二进制比源早 5 天，
#   **且全仓库没有任何脚本编译过那个源文件**，而 `verify/S12.sh` 上板推的就是这个二进制。
#   等于说：S12 那天会把一个「库化之前」的旧件推上板子，去验一份没人编译过的源码。
#   - **不要 `-lm`**：实测不带也能链（`ws2812b.c` 不用 libm），与 `ledcli` 同，见 S6-5。
#   - **要带 `ws2812b.c`**：改成调库之后它只**引用**那几个符号（`nm` 打 `U`），不自带定义。
#   - **本行刻意不配 `rm -f`**（`ledd`/`ledcli` 那两个的 rm 在 `verify/S8.sh:45`）：
#     `set -euo pipefail` 已经保证 zig 失败就整脚本中止 → `verify/S8.sh` 的 `|| exit 1`
#     → OK 行与两条 aarch64 判据都不打 → S8 红，**旧件不可能被一次成功的运行祝福**。
#     再加一个 rm 只会把 ../REVIEW-S0-S8.md F-7 那个「失败留下被删的已跟踪文件」的
#     窗口从两个文件扩到三个。守新鲜度的是「每次都重编 + 失败即中止 + `git status` 脏」
#     这条链，不是 rm。
#   - ⚠ **S12 那天 `pat` 逐颗回归是第一次跑重编后的二进制。** 之前那个旧件是
#     2026-08-05 验过的，这个没上过板。那一步要是不对，先怀疑 S2 的库化改造。
#
# ⚠ 三条交叉编译行都**不要** -Istub：zig 自带真的 linux/spi/spidev.h，
#   stub/ 只给主机编译用。（2026-08-10 预验：两条 rc=0 零警告，file 都认 ARM aarch64 static。）
# ⚠ **`-static` 在这条 target 上是冗余的**（2026-08-11 实测）：把它删掉，
#   `zig cc -target aarch64-linux-musl` 出来的仍是 `statically linked`,
#   verify/S8.sh 的 `aarch64_static=2` **一点没变**（变异 M4 没抓到）。
#   留着它是为了写明意图、也防将来换 target。那条判据本身是活的 ——
#   同日另两个变异都把它打到 0：换成 `-target x86_64-linux-musl`（架构半边）、
#   换成 `-target aarch64-linux-gnu` 不带 -static（静态半边，出来是 dynamically linked）。
#   见 ../DECISIONS.md「S8-5」。
# ⚠ ledd 要 -lm，ledcli 不要 —— ledcli.c 刻意没用 libm，见 ../DECISIONS.md「S6-5」。
# ⚠ 本文件在 verify/S8.sh 的 hardcoded_ip 扫描范围内（范围含 ws2812b_spi/，纯文本匹配、
#   连注释都算，只豁免 ^scripts/env\.sh$）。**别在这里写任何字面量 IP。**

set -euo pipefail
cd "$(dirname "$0")"

Z=(zig cc -target aarch64-linux-musl -static -std=c11 -Wall -Wextra -O2)
"${Z[@]}" -o ledd   ledd.c led_effects.c ws2812b.c -lm
"${Z[@]}" -o ledcli ledcli.c
"${Z[@]}" -o ws2812b_rk3576 ws2812b_rk3576.c ws2812b.c   # 见文件头 ⑤。不要 -lm（同 ledcli）

# 主机自检（本机架构，不交叉）。rm 是防假绿：cc 失败时 -o 会把上一轮的二进制留在原地。
rm -f led_fx_test
cc -std=c11 -Wall -Wextra -O2 -o led_fx_test led_fx_test.c -lm

if ! fx_out=$(./led_fx_test); then
    printf '%s\n' "$fx_out"
    echo "build_ledd.sh: 主机自检未通过（输出见上）" >&2
    exit 1
fi
fx_score=$(printf '%s\n' "$fx_out" |
           sed -n 's|^SELFTEST led_fx_test \(PASS [0-9][0-9]*/[0-9][0-9]*\) FAIL 0 SKIP 0$|\1|p' |
           tail -1)
if [ -z "$fx_score" ]; then
    printf '%s\n' "$fx_out" | tail -1
    echo "build_ledd.sh: 自检末行不是 'SELFTEST led_fx_test PASS n/m FAIL 0 SKIP 0'" >&2
    exit 1
fi
echo "OK: ledd / ledcli 已编译，主机自检 $fx_score"
