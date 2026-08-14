/* led_proto_dump.c · 把 led_proto.h 的真实内存布局打成机器可读的真值表
 *
 * S1 · 2026-08-10。产物是 led_proto_offsets.txt，**S9 的 Kotlin 断言拿它当真值** ——
 * 不再让 Kotlin 侧去对着手抄的偏移表写死数字（手抄表和头文件是两份真相，必然漂）。
 *
 * 重新生成（改过 led_proto.h 就必须重跑，并把 .txt 一起提交）：
 *     cd ws2812b_spi && cc -std=c11 -I. led_proto_dump.c -o /tmp/led_proto_dump \
 *        && /tmp/led_proto_dump > led_proto_offsets.txt
 *
 * 注意：本程序**不做断言**，只如实打印 offsetof 的结果。断言在 led_proto.h 里
 * （编译期）。分工是刻意的：布局错了应该在编译 led_proto.h 的那一刻就炸，
 * 而不是等到有人跑 dump 才发现 —— 那样 ledd/ledcli 早就带着错布局编出来了。
 */
#include "led_proto.h"
#include <stdio.h>

#define P(s, f) printf("%s.%s=%d\n", #s, #f, (int)offsetof(struct s, f))

int main(void)
{
    puts("# 机器产出，勿手改。改了 led_proto.h 就重跑 led_proto_dump.c 覆盖本文件。");
    puts("# 生成：cc -std=c11 -I. led_proto_dump.c -o /tmp/led_proto_dump && /tmp/led_proto_dump > led_proto_offsets.txt");
    puts("# 正本规格：Implementation plan/07-实现规格.md §2.1 / §2.2");

    printf("sizeof.led_msg=%d\n",  (int)sizeof(struct led_msg));
    printf("sizeof.led_ack=%d\n",  (int)sizeof(struct led_ack));
    printf("sizeof.led_info=%d\n", (int)sizeof(struct led_info));

    P(led_msg, magic);  P(led_msg, ver);        P(led_msg, cmd);        P(led_msg, layer);
    P(led_msg, seq);    P(led_msg, flags);      P(led_msg, effect);
    P(led_msg, r);      P(led_msg, g);          P(led_msg, b);
    P(led_msg, r2);     P(led_msg, g2);         P(led_msg, b2);
    P(led_msg, brightness);
    P(led_msg, period_ms);  P(led_msg, duration_ms);
    P(led_msg, repeat); P(led_msg, level);      P(led_msg, dir);        P(led_msg, ease);
    P(led_msg, param);  P(led_msg, pad);

    P(led_ack, magic);  P(led_ack, ver);        P(led_ack, status);     P(led_ack, fx);
    P(led_ack, seq);    P(led_ack, n_led);

    P(led_info, magic); P(led_info, ver);       P(led_info, status);    P(led_info, fx);
    P(led_info, seq);   P(led_info, n_led);     P(led_info, enc);       P(led_info, layout);
    P(led_info, fps);   P(led_info, global_bri);P(led_info, budget_mA); P(led_info, layer);
    P(led_info, pad0);  P(led_info, pixel_cap); P(led_info, pad);

    /* 数组字段的长度也是协议的一部分：enc/layout 抄短了会截断字符串 */
    printf("sizeof.led_msg.pad=%d\n",     (int)sizeof(((struct led_msg  *)0)->pad));
    printf("sizeof.led_info.enc=%d\n",    (int)sizeof(((struct led_info *)0)->enc));
    printf("sizeof.led_info.layout=%d\n", (int)sizeof(((struct led_info *)0)->layout));
    printf("sizeof.led_info.pad=%d\n",    (int)sizeof(((struct led_info *)0)->pad));
    return 0;
}
