#!/bin/sh
# build_ledd.sh — 交叉编译 ledd 并推到板子
#
# 沿用主项目的做法: zig cc + 静态 musl。静态二进制不依赖 bionic,
# Android 内核直接 execve 就跑, 也不需要 Android NDK
# (zig 自带 linux/spi/spidev.h)。
#
# 用法: ./build_ledd.sh [灯数=10] [编码=n8] [限流mA=0]

set -e

NLED=${1:-10}
SCHEME=${2:-n8}
BUDGET=${3:-0}
DEV=/dev/spidev1.0
REMOTE=/data/local/tmp/ledd

command -v zig >/dev/null 2>&1 || {
    echo "没有 zig。macOS: brew install zig（约 1.8 GB，含 llvm 依赖）" >&2
    exit 1
}

echo "==> 编译"
zig cc -target aarch64-linux-musl -static -O2 -Wall -Wextra \
    -o ledd ledd.c led_core.c

echo "==> 本机自检（不需要板子）"
cc -Wall -Wextra -O2 -I../ws2812b_spi/stub -o core_test core_test.c -lm && ./core_test

echo "==> 推送"
adb root >/dev/null 2>&1 || true
adb push ledd "$REMOTE"
adb shell chmod 755 "$REMOTE"

echo
echo "==> 启动 ledd（前台，Ctrl-C 退出）"
echo "    后台跑: adb shell \"$REMOTE $DEV $NLED $SCHEME $BUDGET &\""
echo
adb shell "$REMOTE" "$DEV" "$NLED" "$SCHEME" "$BUDGET"
