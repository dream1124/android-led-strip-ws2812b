#!/usr/bin/env bash
# verify/S1.sh · led_proto.h + 全套 offsetof 断言（正本，10-步骤卡 S1 卡只留指针）
#
# 未做时应有的失败（2026-08-10 实跑）：
#   /tmp/t2.c:1:10: fatal error: 'led_proto.h' file not found
#   → 一行 fatal error，没有任何 SZ/OFF 输出
#
# EXPECT: ^SZ msg=32 ack=8 info=32 \| OFF eff=8 rgb=9 bri=15 per=16 dur=18 param=24 pad=25$
# EXPECT: ^offsets_sync=1$
#
# offsets_sync 是 A-6 的闸（审查 2026-08-11 点头、明确延到 S9 开工前做）：
#   led_proto_offsets.txt 是机器产出的 53 行真值表，**S9 的 Kotlin 断言拿它当真值**
#   （见 led_proto_dump.c 文件头、DECISIONS.md S1-2「Kotlin 侧不许手抄偏移」）。
#   在本条之前没有任何判据守它与 led_proto.h 的同步 —— led_proto_dump.c 不被任何脚本
#   编译。审查当轮实测它是同步的，那是运气不是判据。
#
#   ⚠ 这条判据**独有的覆盖面只有一种**：.txt 落后于 header。别夸大它。两个负例实跑
#   （2026-08-11，都在 scratchpad 仓库副本里做，仓库文件一个字没动）：
#
#   N-a（定向负例 —— 这条判据的独有覆盖面）：改 .txt 里一个数字
#       （led_info.enc=8 → =9），实得：
#         SZ msg=32 ack=8 info=32 | OFF eff=8 rgb=9 bri=15 per=16 dur=18 param=24 pad=25
#         offsets_sync=0
#       上面那条 SZ/OFF 判据**仍然绿**，只有本条红 → 定向命中。
#
#   N-b（说明边界 —— 本条在这里是冗余的）：改 led_proto.h 的字段顺序而不重跑 dump
#       （把 led_msg 的 r2/g2/b2 挪到 brightness 之后），实得 exit=1，输出首两行是：
#         In file included from /tmp/t2.c:1:
#         ./led_proto.h:132:1: error: static assertion failed due to requirement
#             '__builtin_offsetof(struct led_msg, r2) == (12)': led_msg.r2 偏移不是 12，和 07 §2.2 对不上
#       同类 error 共 4 条（r2/g2/b2/brightness 四个偏移一起漂），全部来自 LED_OFF_ASSERT。
#       ⚠ 注意实跑纠正了两处推演：报错在 **led_proto.h:132**（不是 dump 或 .txt 里），
#       且 offsets_sync 那行**根本没打出来** —— 上面 `cc … /tmp/t2.c || exit 1` 就先退了,
#       所以两条判据都是「没命中」而不是「打了 0」。
#       结论：header 侧的漂移由 led_proto.h 里那 43 条 LED_OFF_ASSERT 在**编译期先炸**,
#       本条判据在 N-b 上不是唯一守卫，也不是最先发现的那个。

set -u
cd "$(dirname "$0")/../../ws2812b_spi" || exit 1

# 防假绿：不删旧产物的话，编译失败会静默跑上一轮的 /tmp/t2（R0 踩过同一个坑）
rm -f /tmp/t2

cat > /tmp/t2.c <<'EOF'
#include "led_proto.h"
#include <stddef.h>
#include <stdio.h>
#define O(f) (int)offsetof(struct led_msg,f)
int main(void){printf("SZ msg=%d ack=%d info=%d | OFF eff=%d rgb=%d bri=%d per=%d dur=%d param=%d pad=%d\n",(int)sizeof(struct led_msg),(int)sizeof(struct led_ack),(int)sizeof(struct led_info),O(effect),O(r),O(brightness),O(period_ms),O(duration_ms),O(param),O(pad));return 0;}
EOF

cc -std=c11 -I. /tmp/t2.c -o /tmp/t2 || exit 1
/tmp/t2

# A-6：真值表同步闸。重跑 dump 到 /tmp 再与入库的 .txt 逐字节比，不一致就红。
# 同样防假绿：不删旧产物的话，cc 失败会静默跑上一轮的 /tmp/led_proto_dump。
rm -f /tmp/led_proto_dump /tmp/offsets_now.txt
echo "offsets_sync=$(cc -std=c11 -I. led_proto_dump.c -o /tmp/led_proto_dump 2>/dev/null \
    && /tmp/led_proto_dump > /tmp/offsets_now.txt \
    && cmp -s led_proto_offsets.txt /tmp/offsets_now.txt && echo 1 || echo 0)"
