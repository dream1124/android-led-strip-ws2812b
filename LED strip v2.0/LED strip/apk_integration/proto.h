/* proto.h — ledd 与客户端 so 之间的线协议 (两边共用这一份)
 *
 * 传的是**原始 RGB**, 不是 SPI 编码后的字节。理由:
 *   ① 编码方案(n3/n8)、速率、RESET 长度全是板级知识, 换灯带只改 ledd 不用重发 APK
 *   ② 3 字节/像素 vs 24 字节/像素, 线上流量少 8 倍
 *   ③ 「一帧必须一次 ioctl 送完」这条约束只有独占 fd 的 ledd 能保证
 *
 * 传输用 SOCK_STREAM (abstract namespace), 所以每条消息都是
 * [固定 8 字节头][payload], 收方必须 read 满 —— 见双方的 read_full()。
 *
 * ⚠ 安全: ledd 以 root 跑, 头里的 n_led 来自客户端, **绝不可信**。
 *   ledd 侧必须校验 magic / ver / cmd / n_led 上界, 见 ledd.c handle_msg()。
 */
#ifndef LEDD_PROTO_H
#define LEDD_PROTO_H

#include <stdint.h>

/* abstract namespace 名字 (sun_path[0] = '\0', 后接这串, 不占文件系统)。
 * Java 侧用 LocalSocketAddress.Namespace.ABSTRACT 配同名即可。 */
#define LEDD_SOCK_NAME  "ledd"

#define LEDD_MAGIC   0x444Cu    /* 'L','D' 小端 */
#define LEDD_VER     1u

enum {
    LEDD_CMD_SET_PIXELS = 1,    /* payload = n_led*3 字节 RGB (R,G,B 顺序) */
    LEDD_CMD_SET_ALL    = 2,    /* payload = 3 字节, 整条同色; n_led 忽略 */
    LEDD_CMD_OFF        = 3,    /* 无 payload */
    LEDD_CMD_PING       = 4,    /* 无 payload, 回一个 rep 探活 */
};

enum {
    LEDD_OK        = 0,
    LEDD_EBADMSG   = 1,    /* magic/ver/cmd 不认 */
    LEDD_ERANGE    = 2,    /* n_led 越界 */
    LEDD_EIO       = 3,    /* ioctl 失败 */
};

/* 8 字节, 自然对齐无填充 (2+1+1+2+1+1) */
struct ledd_hdr {
    uint16_t magic;
    uint8_t  ver;
    uint8_t  cmd;
    uint16_t n_led;
    uint8_t  bright;    /* 全局亮度 0..255, 255 = 原值 */
    uint8_t  rsv;       /* 置 0 */
};

/* 回包: 4 字节 */
struct ledd_rep {
    uint16_t magic;
    uint8_t  status;    /* LEDD_OK / ... */
    uint8_t  n_led_max; /* 当前编码下的灯数上限, 供客户端自检; >255 时截到 255 */
};

/* 两端是不同工具链编的 (ledd = zig/musl, so = NDK/bionic), 都是 aarch64 LP64
 * 所以布局本该一致 —— 但这是「本该」。直接把它钉死: 布局一变编译就断,
 * 而不是等到线上收到错位的帧再去猜。 */
_Static_assert(sizeof(struct ledd_hdr) == 8, "ledd_hdr 必须是 8 字节紧凑布局");
_Static_assert(sizeof(struct ledd_rep) == 4, "ledd_rep 必须是 4 字节紧凑布局");

#endif /* LEDD_PROTO_H */
