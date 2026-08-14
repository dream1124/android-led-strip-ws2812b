/* led_proto.h · C 与 Kotlin 之间的线协议 —— 两侧必须逐字节一致
 *
 * 正本是 Implementation plan/07-实现规格.md §2.1，本文件是它的落地。
 * S1 · 2026-08-10 相对 07 §2.1 原文只做了两处**追加**（不改任何字段、顺序、类型）：
 *   1. 多 include 一个 <stddef.h> —— offsetof 要它。
 *   2. 文件末尾多一块 offsetof 静态断言（07 §2.1 只有三条 sizeof）。
 *      理由：字段顺序写反了 sizeof 照样是 32，而那正是 Kotlin 侧最难查的一类 bug
 *      —— 单测会看到一堆语义正确但落在错位置的字节。见 ../DECISIONS.md「S1-1」。
 *
 * 改这个文件 = 改线协议。改之前先看 07 §2.2 那张对齐检查表，
 * 并且**同一轮必须同步改 Kotlin 侧的 LedProto.kt（S9）**，否则两侧静默错位。
 *
 * 编译必须带 -std=c11（_Static_assert 要 C11）。
 */
#ifndef LED_PROTO_H
#define LED_PROTO_H
#include <stdint.h>
#include <stddef.h>   /* offsetof —— S1 追加，07 §2.1 原文没有 */

#define LED_MAGIC    0xA5u
#define LED_VER      1u
#define LED_MSG_SZ   32       /* 命令 */
#define LED_ACK_SZ   8        /* 普通应答 */
#define LED_INFO_SZ  32       /* QUERY 的应答 */

enum led_cmd {
    LED_CMD_SCENE      = 1,   /* 设 base 层场景（常驻） */
    LED_CMD_OVERLAY    = 2,   /* 一次性动效，duration_ms 到期自动回落 base */
    LED_CMD_LEVEL      = 3,   /* 参数流（v0.1 收下但没有效果用它） */
    LED_CMD_FRAME      = 4,   /* 逐像素原始帧 —— v0.1 未实现 */
    LED_CMD_BRIGHTNESS = 5,   /* 全局亮度上限 */
    LED_CMD_OFF        = 6,   /* 清两层，黑帧 */
    LED_CMD_PING       = 7,   /* 心跳，喂看门狗 */
    LED_CMD_QUERY      = 8,   /* 查状态，回 struct led_info */
};

enum led_fx {                 /* v0.1 只实现 0..3，其余保留编号 */
    LED_FX_OFF = 0, LED_FX_SOLID = 1, LED_FX_BREATHE = 2, LED_FX_COMET = 3,
    LED_FX_LEVEL = 4, LED_FX_BLINK = 5, LED_FX_PROGRESS = 6, LED_FX_FLASH = 7,
    LED_FX_WIPE = 8, LED_FX_RAINBOW = 9, LED_FX_GRADIENT = 10,
    LED_FX_PULSE_LEVEL = 11, LED_FX_RAW = 12,
    LED_FX__COUNT
};

enum led_err {
    LED_E_OK = 0,
    LED_E_MAGIC = 1,          /* magic 或 ver 不匹配 */
    LED_E_CMD = 2,            /* 未知命令 */
    LED_E_PARAM = 3,          /* 参数非法（如 overlay 的 duration_ms == 0） */
    LED_E_UNSUPPORTED = 4,    /* 效果编号合法但本版未实现 */
    LED_E_SPI = 5,            /* 底层 SPI 写失败 */
};

#define LED_FLAG_ACK       0x0001u   /* flags bit0：要求应答 */
#define LED_LAYER_BASE     0
#define LED_LAYER_OVERLAY  1

struct led_msg {          /* 偏移 · 定长 32 字节 · 小端 */
    uint8_t  magic;       /*  0 */
    uint8_t  ver;         /*  1 */
    uint8_t  cmd;         /*  2 */
    uint8_t  layer;       /*  3 */
    uint16_t seq;         /*  4 */
    uint16_t flags;       /*  6 */
    uint8_t  effect;      /*  8 */
    uint8_t  r, g, b;     /*  9 10 11  主色 */
    uint8_t  r2, g2, b2;  /* 12 13 14  副色 */
    uint8_t  brightness;  /* 15  场景亮度 */
    uint16_t period_ms;   /* 16 */
    uint16_t duration_ms; /* 18 */
    uint8_t  repeat;      /* 20 */
    uint8_t  level;       /* 21 */
    uint8_t  dir;         /* 22 */
    uint8_t  ease;        /* 23 */
    uint8_t  param;       /* 24  效果专用参数 */
    uint8_t  pad[7];      /* 25  必须置 0 */
};

struct led_ack {          /* 定长 8 字节 */
    uint8_t  magic;       /* 0 */
    uint8_t  ver;         /* 1 */
    uint8_t  status;      /* 2  enum led_err */
    uint8_t  fx;          /* 3  当前生效的效果（调试用） */
    uint16_t seq;         /* 4  回带请求的 seq */
    uint16_t n_led;       /* 6 */
};

struct led_info {         /* QUERY 的应答，定长 32 字节 */
    uint8_t  magic;       /*  0 */
    uint8_t  ver;         /*  1 */
    uint8_t  status;      /*  2 */
    uint8_t  fx;          /*  3  当前生效效果 */
    uint16_t seq;         /*  4 */
    uint16_t n_led;       /*  6 */
    char     enc[4];      /*  8  "n8\0\0" */
    char     layout[8];   /* 12  "strip\0\0\0" */
    uint8_t  fps;         /* 20 */
    uint8_t  global_bri;  /* 21 */
    uint16_t budget_mA;   /* 22 */
    uint8_t  layer;       /* 24  0=base 生效 1=overlay 生效 */
    uint8_t  pad0;        /* 25 */
    uint16_t pixel_cap;   /* 26  每像素输出上限，见 §3.5 ③ */
    uint8_t  pad[4];      /* 28 */
};

/* ---- 三条 sizeof（07 §2.1 原文）---------------------------------------- */

_Static_assert(sizeof(struct led_msg)  == LED_MSG_SZ,  "led_msg 布局变了，Kotlin 侧要同步");
_Static_assert(sizeof(struct led_ack)  == LED_ACK_SZ,  "led_ack 布局变了");
_Static_assert(sizeof(struct led_info) == LED_INFO_SZ, "led_info 布局变了");

/* ---- offsetof 全套（S1 追加）-------------------------------------------
 * 光靠 sizeof 挡不住「字段顺序写反」：把 r 和 g 对调、把 period_ms 和 duration_ms
 * 对调，sizeof 照样是 32，三条断言全绿，然后 Kotlin 侧发出去的灯色是错的。
 * 下面把每个字段的偏移都钉死 —— 数值与 07 §2.2 那张对齐检查表逐行对应。
 * 断言失败的信息里写的是「和 07 §2.2 对不上」，方便直接翻到那张表核对。
 */
#define LED_OFF_ASSERT(s, f, n) \
    _Static_assert(offsetof(struct s, f) == (n), #s "." #f " 偏移不是 " #n "，和 07 §2.2 对不上")

/* struct led_msg —— 22 个字段全钉 */
LED_OFF_ASSERT(led_msg, magic,        0);
LED_OFF_ASSERT(led_msg, ver,          1);
LED_OFF_ASSERT(led_msg, cmd,          2);
LED_OFF_ASSERT(led_msg, layer,        3);
LED_OFF_ASSERT(led_msg, seq,          4);
LED_OFF_ASSERT(led_msg, flags,        6);
LED_OFF_ASSERT(led_msg, effect,       8);
LED_OFF_ASSERT(led_msg, r,            9);
LED_OFF_ASSERT(led_msg, g,           10);
LED_OFF_ASSERT(led_msg, b,           11);
LED_OFF_ASSERT(led_msg, r2,          12);
LED_OFF_ASSERT(led_msg, g2,          13);
LED_OFF_ASSERT(led_msg, b2,          14);
LED_OFF_ASSERT(led_msg, brightness,  15);
LED_OFF_ASSERT(led_msg, period_ms,   16);
LED_OFF_ASSERT(led_msg, duration_ms, 18);
LED_OFF_ASSERT(led_msg, repeat,      20);
LED_OFF_ASSERT(led_msg, level,       21);
LED_OFF_ASSERT(led_msg, dir,         22);
LED_OFF_ASSERT(led_msg, ease,        23);
LED_OFF_ASSERT(led_msg, param,       24);
LED_OFF_ASSERT(led_msg, pad,         25);
_Static_assert(sizeof(((struct led_msg *)0)->pad) == 7, "led_msg.pad 不是 7 字节，32 字节包凑不齐");

/* struct led_ack —— 客户端靠应答长度区分类型（8 vs 32），所以这几个也得钉 */
LED_OFF_ASSERT(led_ack, magic,  0);
LED_OFF_ASSERT(led_ack, ver,    1);
LED_OFF_ASSERT(led_ack, status, 2);
LED_OFF_ASSERT(led_ack, fx,     3);
LED_OFF_ASSERT(led_ack, seq,    4);
LED_OFF_ASSERT(led_ack, n_led,  6);

/* struct led_info —— query 那一整行文本就是照这个布局解出来的 */
LED_OFF_ASSERT(led_info, magic,       0);
LED_OFF_ASSERT(led_info, ver,         1);
LED_OFF_ASSERT(led_info, status,      2);
LED_OFF_ASSERT(led_info, fx,          3);
LED_OFF_ASSERT(led_info, seq,         4);
LED_OFF_ASSERT(led_info, n_led,       6);
LED_OFF_ASSERT(led_info, enc,         8);
LED_OFF_ASSERT(led_info, layout,     12);
LED_OFF_ASSERT(led_info, fps,        20);
LED_OFF_ASSERT(led_info, global_bri, 21);
LED_OFF_ASSERT(led_info, budget_mA,  22);
LED_OFF_ASSERT(led_info, layer,      24);
LED_OFF_ASSERT(led_info, pad0,       25);
LED_OFF_ASSERT(led_info, pixel_cap,  26);
LED_OFF_ASSERT(led_info, pad,        28);
_Static_assert(sizeof(((struct led_info *)0)->enc)    == 4, "led_info.enc 不是 4 字节");
_Static_assert(sizeof(((struct led_info *)0)->layout) == 8, "led_info.layout 不是 8 字节");
_Static_assert(sizeof(((struct led_info *)0)->pad)    == 4, "led_info.pad 不是 4 字节，32 字节包凑不齐");

#endif
