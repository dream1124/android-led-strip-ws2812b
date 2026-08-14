#!/usr/bin/env bash
# verify/S12.sh · 驱动与守护进程上板：pat 逐颗回归 → 板上 sim → 真板三效果 → SIGTERM 全灭
#
# NEEDS-BOARD
# NEEDS-HUMAN
# DESTRUCTIVE
#
# ⚠⚠ 本脚本 2026-08-10 只跑到「连上板子 + adb root」就因缺 build_ledd.sh 退出，
#    **上板部分未实跑**。它是 S0 按 10-步骤卡 S12 卡的散文逐句转写的骨架，不是验过的命令。
#    **S12 开工的第一件事**：跑它，把真实输出原样贴进 09 施工日志，对不上就当场改本文件
#    并在 09 里记一行。这一步之前，本文件不许被当成「已验证的验收命令」引用。
#    （同样处境的还有 09 §R1 上板清场那段，一起跑一起改。）
#
# ✅ **2026-08-13 · S12：上面那笔欠账已清 —— 本脚本整段实跑过，两行 EXPECT 首跑全中。**
#    真实输出在 09 施工日志同日条目。09 §R1 那段也一起实跑了（同日，一次通过）。
#    实跑后按「可改命令写法、不可改 EXPECT」的界线动了两处，两行 `# EXPECT` 一个字没动：
#
#    ⑴ 第 ⑤ 步多打一行 `rc_alive=` —— 这是第 ⑦ 步 `rc=3` 的**对照**。
#       「等于某个固定值」的判据必须配对照，本项目已被咬过四次（S3-4 / S4-2 / S5補 / S8-2）。
#       没有它，`rc=3` 也可能是「ledcli 在这块板上恒返回 3」。2026-08-13 实测 daemon 活着
#       时 `rc_alive=0`、pkill 之后 `rc=3`，一对才成立。
#       ⚠ **它故意不是第三条 `# EXPECT`** —— 判据能量得更准就别加条数（本项目方法论）。
#       它同时顺手证明了「daemon 真的在跑」，否则第 ⑥ 步三个 scene 是发给空气的。
#
#    ⑵ 第 ⑥ 步从「发一次 + sleep 4」改成「每 2 秒续发一次、共 3 次」。
#       理由是实测出来的，不是推演：看门狗 `LED_WATCHDOG_MS=3000`（led_effects.h:20），
#       不续命的话场景只活 3 秒就回落 BOOT，而 **BOOT 场景本身就是
#       `BREATHE / 0xFF9640 / period 3000`（led_effects.c:340）** —— 与本步那条
#       `breathe --color 255,150,64 --period 3000` **只差一个亮度（20 vs 255）**。
#       原节奏下负责人看到的是「亮 3 秒→暗 1 秒」，breathe 那一档的「效果」与「回落」
#       几乎分不出来，「三个效果都见到了」这句原话就不可信。续命后每档有约 6 秒
#       干净观察窗（2 s × 3 < 3000 ms，看门狗全程不触发）。
#       取证探针 P-a/P-b/P-c 见 09 施工日志 2026-08-13。
#
# ⚠ 开工前先跑 09 §R1 上板清场：板上有 2026-08-05 那版原型的残留，
#   包名只差一个字母（com.lzmh.leddemo vs com.lzmh.ledsdemo）、还用同一把平台密钥签。
#   **别用签名区分两者，唯一可靠的是包名。**
#
# 机检期望 + 负责人三句原话（缺一不算做完，原话要追加进 09 施工日志）：
#   「pat 是 1红2绿3蓝4白、5–10 灭」「三个效果都见到了」「SIGTERM 后全灭不是停在最后一帧」
#
# EXPECT: ^ledd v1  10 颗  n8 @6\.600000MHz  layout=strip  fps=50  bri=255  budget=700mA  fx=BREATHE\(base\)$
# EXPECT: ^rc=3$

set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 1
# shellcheck source=../env.sh
. "$ROOT/scripts/env.sh"

adb connect "$DEV" >/dev/null 2>&1 || true
adb -s "$DEV" wait-for-device || exit 1
adb -s "$DEV" root >/dev/null 2>&1 || true
sleep 2
adb -s "$DEV" wait-for-device || exit 1

# ① 交叉编译三个二进制（build_ledd.sh 由 S8 落地）
"$ROOT/ws2812b_spi/build_ledd.sh" || exit 1

# ② push
# ⚠ 2026-08-11 起 `ws2812b_rk3576` 由上面那句 build_ledd.sh **重新交叉编译**，不再是
#   2026-08-05 的旧件（审查发现旧件比 S2 改写的源早 5 天，见 ../../DECISIONS.md「审查-3」）。
#   **所以下面 ③ 的 `pat` 逐颗回归是第一次跑重编后的二进制。** 那一步要是不对，
#   先怀疑 S2 的库化改造，别先怀疑接线 —— 旧件在 2026-08-05 是验过的。
adb -s "$DEV" push "$ROOT/ws2812b_spi/ledd" "$ROOT/ws2812b_spi/ledcli" \
                   "$ROOT/ws2812b_spi/ws2812b_rk3576" /data/local/tmp/ || exit 1
adb -s "$DEV" shell chmod 755 /data/local/tmp/ledd /data/local/tmp/ledcli /data/local/tmp/ws2812b_rk3576

# ③ pat 逐颗回归（人眼：1红2绿3蓝4白、5–10 灭）
echo "--- pat：看板子，应是 1红 2绿 3蓝 4白，5–10 灭 ---"
adb -s "$DEV" shell "/data/local/tmp/ws2812b_rk3576 $SPIDEV 10 n8 pat"
# pat 退出后 WS2812B 自己锁存，图案一直留到第 ④ 步 daemon 起来为止。
# 3 秒改 6 秒（2026-08-13）：这是重编后二进制的第一次真板验证（../../DECISIONS.md「审查-3」),
# 也是本步唯一「数颗数、认颜色」的人眼活，3 秒不够。同文件头 ⑵ 一类的改动，EXPECT 未动。
sleep 6

# ④ 起 daemon（板上用 --abstract，不是主机的 --path）
adb -s "$DEV" shell 'pkill -f /data/local/tmp/ledd || true'
adb -s "$DEV" shell "setsid /data/local/tmp/ledd --abstract ledd --dev $SPIDEV \
    --leds 10 --enc n8 --layout strip </dev/null >/data/local/tmp/ledd.log 2>&1 &"
sleep 1

# ⑤ query 全行匹配。顺带打 rc_alive= —— 第 ⑦ 步 rc=3 的对照，见文件头 ⑴。
adb -s "$DEV" shell '/data/local/tmp/ledcli query'; rc_alive=$?
echo "rc_alive=$rc_alive"
[ "$rc_alive" -eq 0 ] || {
    echo "daemon 没起来，看日志："; adb -s "$DEV" shell cat /data/local/tmp/ledd.log; exit 1; }

# ⑥ 三个效果各停约 6 秒（人眼：三个都要见到）
#    每 2 秒续发一次，让看门狗（3000 ms）全程不触发 —— 理由见文件头 ⑵，别「简化」回单发。
for s in "solid --color 255,150,64" "breathe --color 255,150,64 --period 3000" \
         "comet --color 0,208,255 --period 1200 --param 4"; do
    echo "--- scene $s ---"
    for _ in 1 2 3; do
        # shellcheck disable=SC2086
        adb -s "$DEV" shell /data/local/tmp/ledcli scene $s
        sleep 2
    done
done

# ⑦ SIGTERM 后全灭（人眼：全灭，不是停在最后一帧），且 ledcli 连不上 → rc=3
adb -s "$DEV" shell 'pkill -TERM -f /data/local/tmp/ledd'
sleep 1
adb -s "$DEV" shell '/data/local/tmp/ledcli query'
echo "rc=$?"
