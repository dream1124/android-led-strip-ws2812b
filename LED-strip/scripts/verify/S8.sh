#!/usr/bin/env bash
# verify/S8.sh · build_ledd.sh / run_demo.sh / tune.sh 三个脚本，主机段全绿
#
# 给 S8 的三个坑（抄 05 §7 骨架之前先看）：
#   1. build_ledd.sh 骨架里的主机自检行写的是
#        cc -o led_fx_test led_fx_test.c led_effects.c -lm
#      **要去掉 led_effects.c**，否则必 duplicate symbol（led_fx_test.c 是 include 进去的）。
#      末行 echo 也要跟着改成带 PASS 23/23 的那句，否则本脚本的 EXPECT 对不上。
#   2. run_demo.sh / tune.sh 骨架里那行 `DEV=${DEV:-<写死的 IP:5555>}` 要删掉，
#      改成 source scripts/env.sh。抄下来会让 S0 那条「scripts 下除 env.sh 外无 IP」变红。
#      ⚠ 那条 grep 是**纯文本匹配**，连注释都算 —— 本行当初照抄了 IP，S0 验收当场变红，
#        所以这里只写「<写死的 IP>」。在 scripts/ 下写文档时别把地址抄进来。
#   3. tune.sh 必须有 DRY=1 分支（只 echo 编号、不调 adb），否则它是纯板子脚本，
#      set -e 会在板子离线时于 [1/5] 直接退出 —— **漏了这条 S14 直接停摆**。
#
# 权限那条用 cut -c1-10 不是卡里写的 -c1-11：macOS 的 ls -l 第 11 列是扩展属性位
# （`@`/空格），带上就打不出干净的 -rwxr-xr-x。见 ../DECISIONS.md「S0-5」。
#
# ⚠ 语法检查必须**逐个文件跑**，不能写 `bash -n f1 f2 f3`：
#   bash 只把第一个非选项参数当脚本，后面两个变成 $1 $2 —— 后两个根本没被检查。
#   2026-08-10 实测：第二个文件语法坏掉，`bash -n a.sh b.sh` 照样 rc=0。
#   而后两个恰恰是「05 §7 骨架抄下来就是坏的」那两个。见 ../DECISIONS.md「S0-10」。
#
# ⚠ hardcoded_ip 是「地址只许出现在 env.sh」这条规矩**唯一还在跑的守卫**：
#   S0 已验且按设计没有 verify/S0.sh，原来那句「S0 验收会 grep 出来」已是空头支票。
#   范围含 ws2812b_spi（build_ledd.sh 在那儿，不在 scripts/）。见 ../DECISIONS.md「S0-13」。
#   本脚本自身免疫：模式写成 `192\.168\.`，转义反斜杠使它匹配不到自己这几行（实测 0）。
#   ⚠ 豁免必须**锚定整条路径** `^scripts/env\.sh$`，不能写成 `grep -v 'env\.sh'`：
#     后者是整条路径的子串匹配，2026-08-10 实测被四种文件名绕过 ——
#     `scripts/my-env.sh` / `scripts/env.sh.bak` / `scripts/env.sharp.sh` /
#     `scripts/env.shed/run.sh` 里写死地址，宽松版全打 0（假阴性）。见 ../DECISIONS.md「S0-14」。
#
# ⚠ **`rk3576_aarch64=1` 是 2026-08-11 审查后新增的**（负责人点头，见 ../DECISIONS.md
#   「审查-3」）：`build_ledd.sh` 现在也重编 `ws2812b_rk3576`，因为审查量到入库的那个
#   二进制停在 2026-08-05、比 S2 改写的源早 5 天，而 `verify/S12.sh` 上板推的就是它。
#   **刻意另起一行，没有把 `aarch64_static` 的 2 改成 3** —— 改现有判据的期望值要单独
#   点头，而且分开写失败时能一眼看出是哪个二进制不对。
#   ⚠ **这条判据量不到「二进制是旧的」** —— 旧件本身也是 aarch64 静态，它照样给 1。
#   守新鲜度的是另一条链：`build_ledd.sh` 每次都重编 + zig 失败就 `set -e` 中止（本脚本
#   `|| exit 1` 接着红）+ 源改了而二进制没提交时 `git status` 脏（S16 的 `dirty=0` 会红）。
#   别把 `rk3576_aarch64=1` 当成「推的是新件」的证明。
#
# ⚠ **`tune_dry_lines` 2026-08-11 审查后收紧成 `grep -oE … | sort -u | wc -l`**
#   （负责人点头，见 ../DECISIONS.md「审查-2」）。原来是 `grep -c '^\[[1-5]/5\]'`,
#   数的是**匹配行数**，不是「1..5 各一次」—— 实跑取证：喂五行相同的 `[1/5]` 给原管道
#   照样得 5，也就是判据挡不住「五档退化成一档」。新管道对真 tune.sh 仍得 5，
#   对五行同号得 1，**所以 `^tune_dry_lines=5$` 这条 EXPECT 的字面一个字没动。**
#
# ⚠⚠ **别把本脚本接进 `head` / `grep -q` / `sed -n '1p'`。** 第 45 行的 `rm` 删的是两个
#   **已入库**的二进制，管道提前关闭会让脚本在 `rm` 之后、`build_ledd.sh` 重编之前吃
#   SIGPIPE 死掉，留下 ` D ws2812b_spi/ledd` + ` D ws2812b_spi/ledcli` 的脏工作区 ——
#   下一轮开场协议第 1 条会把它误读成「上一轮被打断」。2026-08-11 审查收尾时真踩了一次
#   （`bash scripts/verify/S8.sh | head -1`）。同理任何原因导致的失败都留这个现场,
#   复原是 `git checkout -- ws2812b_spi/ledd ws2812b_spi/ledcli`。见 ../REVIEW-S0-S8.md F-7。
#
# 未做时应有的失败（2026-08-10 实跑）：
#   bash -n: ws2812b_spi/build_ledd.sh: No such file or directory  → 退出码 127
#
# ⚠ **`hardcoded_spidev=0` 与 `preflight_checks=6` 是 2026-08-12 的 A-7 新增**（负责人点头,
#   见 ../DECISIONS.md「A-7」）。起因：板子会被**整机统一固件升级**，换 dtb 就可能改 SPI
#   总线编号，所以 SPI 设备节点收进 env.sh（取 `$SPIDEV`），规矩与 `$DEV` 完全一样。
#   ⚠ 本段刻意**不写那个节点路径的字面量** —— 写了就会被自己这条 grep 数进去（实测得 1）。
#     同 hardcoded_ip 那段只敢写「<写死的 IP>」。**在 scripts/ 下写文档时别把它抄进来。**
#   ⚠ 本判据的模式写成 `/dev/spi[d]ev`，字符类使它**匹配不到自己这几行**（同 hardcoded_ip
#     那招；实测 0）。豁免同样锚整条路径 `^scripts/env\.sh$`，不用子串匹配（S0-14 的教训）。
#   ⚠ 范围**只有 scripts/，不含 ws2812b_spi/** —— `ledd.c` 的默认值与 usage 文本里必然出现
#     这个字面量，那是 C 侧的正本，不是「抄错的地址」。这跟 hardcoded_ip 的范围不一样，
#     别照着改宽。
#   `preflight_checks=6` 数的是 `preflight.sh --list` 的行数，**一条 adb 都不发**，
#   所以它在板子离线时照样成立 —— S8 是主机段判据，不许引入板子依赖。
#
# EXPECT: ^perm=-rwxr-xr-x -rwxr-xr-x -rwxr-xr-x$
# EXPECT: ^OK: ledd / ledcli 已编译，主机自检 PASS 23/23$
# EXPECT: ^aarch64_static=2$
# EXPECT: ^rk3576_aarch64=1$
# EXPECT: ^tune_dry_lines=5$
# EXPECT: ^hardcoded_ip=0$
# EXPECT: ^hardcoded_spidev=0$
# EXPECT: ^preflight_checks=6$

set -u
cd "$(dirname "$0")/../.." || exit 1

rm -f ws2812b_spi/ledd ws2812b_spi/ledcli        # 防假绿：不许吃上一轮的交叉编译产物

for f in ws2812b_spi/build_ledd.sh scripts/run_demo.sh scripts/tune.sh scripts/preflight.sh; do
    bash -n "$f" || exit 1      # 逐个跑：bash -n 多文件只查第一个，见文件头 ⚠
done
# 放在编译之前：抄错地址是秒判的事，没必要等交叉编译跑完才告诉你
echo "hardcoded_ip=$(grep -rlI '192\.168\.' scripts ws2812b_spi 2>/dev/null | grep -cv '^scripts/env\.sh$')"
echo "perm=$(ls -l ws2812b_spi/build_ledd.sh scripts/run_demo.sh scripts/tune.sh | cut -c1-10 | tr '\n' ' ' | sed 's/ $//')"
# A-7 · 2026-08-12：spidev 收进 env.sh，规矩同 $DEV。模式里的字符类让本行匹配不到自己；
# 范围只有 scripts/（ledd.c 的默认值是 C 侧正本，不算抄错）。见文件头 ⚠。
echo "hardcoded_spidev=$(grep -rlI '/dev/spi[d]ev' scripts 2>/dev/null | grep -cv '^scripts/env\.sh$')"
# 只列检查名，不发 adb —— 板子离线时也必须成立（S8 是主机段判据）。
echo "preflight_checks=$(bash scripts/preflight.sh --list | wc -l | tr -d ' ')"
./ws2812b_spi/build_ledd.sh || exit 1
echo "aarch64_static=$(file ws2812b_spi/ledd ws2812b_spi/ledcli | grep -c 'ARM aarch64.*statically linked' | tr -d ' ')"
# 2026-08-11 加：build_ledd.sh 现在也重编 ws2812b_rk3576（S12 推给板子的就是它）。
# 刻意另起一行、不去改 aarch64_static 的 2 —— 改现有判据的期望值要单独点头，见文件头 ⚠。
echo "rk3576_aarch64=$(file ws2812b_spi/ws2812b_rk3576 | grep -c 'ARM aarch64.*statically linked' | tr -d ' ')"
# sort -u 是 2026-08-11 审查后加的：原来是 grep -c，数的是「匹配行数」而不是
# 「1..5 各一次」，五行相同的 [1/5] 也给 5（实跑取证）。见文件头最后一段 ⚠。
echo "tune_dry_lines=$(DRY=1 ./scripts/tune.sh solid | grep -oE '^\[[1-5]/5\]' | sort -u | wc -l | tr -d ' ')"
