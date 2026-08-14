#!/usr/bin/env bash
# scripts/env.sh · 板子地址的唯一落点（S0 · 2026-08-10）
#
# 规矩：任何要连板子的脚本，一律 `source "$ROOT/scripts/env.sh"` 取 $DEV。
# 除本文件外，scripts/ 下不许再出现 IP —— S0 验收里那条
#     grep -rl '192\.168\.' scripts | grep -v 'env\.sh' | wc -l
# 必须打 0。
#
# ⚠ 给 S8 的坑：05 §7 的 run_demo.sh / tune.sh 骨架写的是
#     DEV=${DEV:-192.168.0.107:5555}
#   原样抄下来会让上面那条验收变红。S8 落地时改成 source 本文件。
#   （理由见 ../DECISIONS.md「S0-3」）
#
# 本文件被 source，不被执行：不要在这里 set -e，会污染调用方。

DEV=${DEV:-192.168.0.107:5555}
export DEV

# SPI 设备节点的唯一落点（A-7 · 2026-08-12）。
# 规矩同 $DEV：scripts/ 下除本文件外不许再出现 /dev/spidev 字面量 ——
# 守卫是 verify/S8.sh 的 hardcoded_spidev=0。
# 理由：板子会被整机统一固件升级，换 dtb 就可能改总线编号。2026-08-12 实测板上
# 三个节点都在（spidev0.0 / 1.0 / 2.0，均 crw------- root root，所以要 adb root 才开得了），
# 接灯带的是 1.0。换了板子/换了固件先跑 scripts/preflight.sh 看 spidev_present。
# ⚠ ws2812b_spi/ledd.c 的默认值与 usage 文本里有这个字面量，那是 C 侧的正本，不在守卫范围内。
SPIDEV=${SPIDEV:-/dev/spidev1.0}
export SPIDEV

# 板子在不在。check.sh 用它决定某一行打 SKIP 还是 FAIL。
# 2026-08-10 现场：本机在 192.168.123.x，$DEV 不在同一网段，必然返回 1。
led_dev_online() {
  command -v adb >/dev/null 2>&1 || return 1
  adb connect "$DEV" >/dev/null 2>&1
  adb -s "$DEV" shell true >/dev/null 2>&1
}
