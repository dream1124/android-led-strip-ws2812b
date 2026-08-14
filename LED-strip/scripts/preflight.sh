#!/usr/bin/env bash
# scripts/preflight.sh · 上板体检：**纯只读**，不改板子任何状态（A-7 · 2026-08-12）
#
# 背景：这块 RK3576 开发板会被**整机统一固件升级**（负责人 2026-08-12 确认），
# userdata 一并清掉。所以「上一轮在板上做过的事」一律不能假设还在。
# 本脚本回答一个问题：**现在这块板子，够不够格开始上板步骤？**
#
# ── 四个当场落盘的决定（来历见仓库根 DECISIONS.md「A-7」）──
#
# ① **刷机检测不能靠 `ro.build.fingerprint`。** 统一固件 = 每块板每次刷完指纹都一样,
#    2026-08-12 实测本机板子是
#      rockchip/rk3576_mtb761/rk3576_mtb761:14/UQ1A.240205.004.B1/eng.rockte.20260807.062906:userdebug/release-keys
#    刷十次也是这一串。**改用「我们自己放的标记文件还在不在」** —— 整机刷机清 userdata,
#    标记必然消失。标记由 run_demo.sh 在 bring-up 成功后写，本脚本只读不写。
#
# ② **指纹只记录、不做判据。** 它每次刷机都可能变（换版本时），写成 `# EXPECT` 固定值
#    等于亲手造一条「刷一次就永远达不成」的判据 —— 本项目明令禁止。
#    **判据一律锚在「能力」上**（spidev 在不在、时钟对不对、旧包在不在），不锚在身份上。
#    指纹走 `info_` 前缀，check.sh 不会去匹配它。
#
# ③ **不发 `adb root`。** 它会重启 adbd、掐断当前连接，那就不是只读了。
#    体检需要的六项全部不需要 root（`getprop` / `ls /dev` / `pm list` / `date` /
#    `cat /proc/uptime` / `ls /data/local/tmp` 用 shell 身份都读得到，2026-08-12 实测）。
#    真正要 root 的是**打开** spidev（实测 `crw------- root root`），那是 run_demo.sh 的事。
#
# ④ **`rebooted_since_stamp` 与 `stamp_lost` 分开报。** 前者 = 标记还在但比本次开机早
#    （只重启了，/data 没被清）；后者 = 标记没了（整机刷了，或从没 bring-up 过）。
#    两种都意味着「板上的 daemon / App / soak.log 不可信」，但处置不同：
#    前者重跑 run_demo.sh 就行，后者还要重新授权 adb、重设 tcpip（要人拿 USB 线）。
#
# 用法：
#   bash scripts/preflight.sh          # 体检，打 k=v 行；板子离线时只打 adb_ok=0
#   bash scripts/preflight.sh --list   # 只列六项检查名，**一条 adb 都不发**（S8 拿它当判据）
#
# 判读：六项里 stamp_lost / rebooted_since_stamp / old_pkg 应为 0，
#       adb_ok / spidev_present / clock_skew_ok 应为 1。
#       ⚠ 刚刷完机时 stamp_lost=1 是**正常**的，不是故障 —— 它就是来告诉你这件事的。
#
# ⚠⚠ **`verify/S12.sh` 不盖章，所以「S12 已验」之后 stamp_lost 仍然是 1，这是预期的。**
#    章的语义**只有一条**：「`run_demo.sh` 成功 bring-up 过」。而 `verify/S12.sh` 自己
#    push + 自己 setsid 起 daemon，从不走 `run_demo.sh`，自然不该盖。
#    2026-08-13 · S12 当场裁决（三个候选：不动 / 让 S12 也盖 / 把章的语义改成
#    「C 侧二进制已就位且 query 通过」），选**不动**——
#    S13 恰好要靠这个信号区分「二进制在板上」与「run_demo 跑通过」两件事，
#    让 verify 脚本也盖会把它们混成一件，而混掉之后 S13 那一轮**没有别的信号能分开**。
#    → 仓库根 DECISIONS.md「S12-③」、09 §R1 判读表同一句

set -u

CHECKS="adb_ok
stamp_lost
rebooted_since_stamp
old_pkg
spidev_present
clock_skew_ok"

if [ "${1:-}" = "--list" ]; then
    echo "$CHECKS"
    exit 0
fi

ROOT=$(cd "$(dirname "$0")/.." && pwd) || exit 1
# shellcheck source=env.sh
. "$ROOT/scripts/env.sh"

STAMP=/data/local/tmp/.led_stamp     # run_demo.sh 写，本脚本只读
# 板机时差上限（秒）。夜间压暗规则按小时判（LedTheme.globalBrightness 拿 LocalTime.now().hour），
# 5 分钟够用。可用 LED_SKEW_MAX 覆盖 —— 那是给负例取证用的钩子，不是给放宽用的。
SKEW_MAX=${LED_SKEW_MAX:-300}

if ! led_dev_online; then
    echo "adb_ok=0"
    echo "info_dev=$DEV"
    exit 0
fi
echo "adb_ok=1"

# 一次 adb 往返把六项要的原料全取回来，逐段用 ---- 分隔（多次往返在 Wi-Fi 上很慢）
RAW=$(adb -s "$DEV" shell '
  getprop ro.build.fingerprint
  echo ----
  cat /proc/uptime
  echo ----
  date +%s
  echo ----
  cat '"$STAMP"' 2>/dev/null || echo "(none)"
  echo ----
  ls -d '"$SPIDEV"' 2>/dev/null || echo "(none)"
  echo ----
  pm list packages 2>/dev/null | grep -c "^package:com\.lzmh\.leddemo$"
' 2>/dev/null | tr -d '\r')

HOST_NOW=$(date +%s)
seg() { awk -v n="$1" 'BEGIN{s=1} /^----$/{s++; next} s==n{print}' <<<"$RAW"; }

FP=$(seg 1 | head -1)
UPTIME=$(seg 2 | awk '{printf "%d", $1+0}')
BOARD_NOW=$(seg 3 | head -1 | tr -dc '0-9')
STAMP_LINE=$(seg 4 | head -1)
SPIDEV_LS=$(seg 5 | head -1)
OLD_PKG=$(seg 6 | head -1 | tr -dc '0-9')

BOOT_AT=$(( ${BOARD_NOW:-0} - ${UPTIME:-0} ))
STAMP_AT=$(awk '{print $1+0}' <<<"$STAMP_LINE")

if [ "$STAMP_LINE" = "(none)" ] || [ "${STAMP_AT:-0}" -le 0 ]; then
    echo "stamp_lost=1"
    echo "rebooted_since_stamp=0"      # 标记都没了，谈不上「自标记以来重启过」
else
    echo "stamp_lost=0"
    echo "rebooted_since_stamp=$([ "$STAMP_AT" -lt "$BOOT_AT" ] && echo 1 || echo 0)"
fi
echo "old_pkg=${OLD_PKG:-0}"
echo "spidev_present=$([ "$SPIDEV_LS" = "$SPIDEV" ] && echo 1 || echo 0)"
SKEW=$(( ${BOARD_NOW:-0} - HOST_NOW )); [ "$SKEW" -lt 0 ] && SKEW=$(( -SKEW ))
echo "clock_skew_ok=$([ "$SKEW" -le "$SKEW_MAX" ] && echo 1 || echo 0)"

# ---- 只记录、不做判据（决定 ②）------------------------------------------------
echo "info_fingerprint=$FP"
echo "info_uptime_s=${UPTIME:-?}"
echo "info_clock_skew_s=$SKEW"
echo "info_spidev=$SPIDEV"
echo "info_stamp=$STAMP_LINE"
