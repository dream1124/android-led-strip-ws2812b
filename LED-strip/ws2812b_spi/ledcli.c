/* ledcli.c · ledd 的命令行客户端 —— 7 个子命令 + 9 个带值选项 + 4 档退出码
 *
 * 正本规格：Implementation plan/07-实现规格.md §3.7（用法、退出码、query 那一行样例）。
 * 本文件是纯机械解析 + 一次 send + 一次 recv，没有任何渲染逻辑。
 *
 * ⚠ 本文件必须是**能独立编译的单个翻译单元**。验收的编译行是
 *     cc -std=c11 -Wall -Wextra -O2 -o /tmp/ledcli_host ledcli.c
 *   —— 没有 -Istub、没有第二个 .c、没有 -lm。所以：
 *     · 只 include led_proto.h 和系统头。**不许 include ws2812b.h / led_effects.h**（要 -Istub）。
 *     · 不许用 pow / round / fmod 等 libm 函数。主机上 libm 在 libSystem 里看不出来，
 *       但 S8 的 build_ledd.sh 用 `zig cc -target aarch64-linux-musl -static` 编本文件时
 *       **同样不带 -lm**，那边会在链接期炸。
 *
 * ── S6 · 2026-08-10 当场落盘的决定（同步在 ../DECISIONS.md S6-1..S6-8）──
 *
 * ① **未知效果名在客户端解析阶段就返回 2；「已知但 daemon 未实现」要真的发出去。**
 *    效果名表 FX_LOWER 覆盖 enum led_fx 全部 13 个编号（不只 v0.1 实现的 0..3），
 *    条数由 _Static_assert 钉在 LED_FX__COUNT 上。于是：
 *      ledcli scene 没这个效果  → 表里查不到 → 不连 socket，直接 rc=2
 *      ledcli scene rainbow     → 表里有(=9) → 发出去 → led_engine_apply 回
 *                                 LED_E_UNSUPPORTED → 打印错误名 → rc=1
 *    两者都是「用户名字写得不对」，但一个是**客户端**能判的、一个只有**daemon**能判，
 *    退出码必须能把它们分开：2 = 你的命令行有问题，1 = 命令合法但灯这边不干。
 *
 * ② **所有 rc=2 的判断都在任何 socket()/connect() 之前做完。** 这不是风格问题：
 *    verify/S6.sh 第二条命令是 `--path /tmp/nonexistent.sock scene 没这个效果`,
 *    **socket 也是不存在的** —— 先连再解析的话返回的是 3 不是 2，判据当场红。
 *    代码结构上的体现：main 里 connect 之前只有解析和校验，一个 return RC_CONN 都没有。
 *
 * ③ **query 那一行的格式不是本步定的，是被两个验收脚本钉死的**，改它等于改判据：
 *      verify/S12.sh: ^ledd v1  10 颗  n8 @6\.600000MHz  layout=strip  fps=50  \
 *                      bri=255  budget=700mA  fx=BREATHE\(base\)$      ← 整行、两头都锚
 *      verify/S7.sh : sed -n 's,.*fx=\([A-Z]*([a-z]*)\).*,\1,p'        ← 只抽 fx= 那一段
 *                     （脚本原文用 / 作 sed 分隔符；这里换成 , 是因为原文里的 `.*` 紧跟 `/`
 *                       会提前结束本块注释 —— 2026-08-10 实际被这个编译错误咬过一次）
 *    S12 那条是整行锚定的，比 S7 严，满足它就自然满足 S7。**字段之间是两个空格**，
 *    `颗` 前后各一个空格，`@%fMHz` 用的是 %f（6 位小数，"6.600000"）不是 %g。
 *    别加 pixel_cap，别改词序 —— 07 §3.7 的样例就是正本，照抄。
 *    （附注：S7 那个 sed 的 [A-Z]* 匹配不到下划线，所以 PULSE_LEVEL 生效时它抽不出东西。
 *      v0.1 的 fx 只可能是 0..3，碰不到；哪天真实现了 PULSE_LEVEL 要先改那个 sed。）
 *
 * ④ **SCLK 的 MHz 值在本文件复算一份。** struct led_info 里**没有频率字段**（见
 *    led_proto.h），而样例行里要打 `@6.600000MHz`，所以只能由客户端从 enc 名反推。
 *    正本是 ws2812b.c 的 PARENT_HZ(198 MHz) + SCHEMES 表；本文件按 BAUDR 复算
 *    （n3=72 / n6=36 / n8=30），三个商都是整数、%f 打出来正好是 2.750000 / 5.500000 /
 *    6.600000。这是一处**跨翻译单元的常量重复**，改编码方案时两边都要动 ——
 *    但比 include ws2812b.h（要 -Istub，破坏 ① 的独立编译）或往线协议里加字段
 *    （要同步改 Kotlin 侧）都便宜。
 *
 * ⑤ **socket 类型：SOCK_SEQPACKET 首选，EPROTONOSUPPORT 时回落 SOCK_STREAM。**
 *    07 §3.6 写的是 SEQPACKET（一次 recv = 一条完整消息）。2026-08-10 在本机实测：
 *      socket(AF_UNIX, SOCK_SEQPACKET, 0) → -1, errno=43 Protocol not supported
 *    **macOS 的 AF_UNIX 根本没有 SEQPACKET**（STREAM / DGRAM 都有）。不回落的后果有两层：
 *      · S7 的主机自验（ledd --path + ledcli 三次 query）永远跑不通；
 *      · 更坏的是 verify/S6.sh 的 rc_conn=3 会**因为错误的原因变绿** ——
 *        socket() 就失败了，connect() 一次都没调用，而那条判据想量的是「连不上 daemon」。
 *    所以回落既是功能需要，也是让判据名副其实的前提。板子是 Linux，走的仍是 SEQPACKET。
 *    配套：recv_exact() 按「收满 want 字节才算完」写，STREAM 下的分片也吃得下。
 *    ⚠ S7 写 ledd 的 bind 时要做**同样的回落**，否则主机上 daemon 起不来。
 *
 * ⑥ **--bri 默认 255，不是协议零值 0。** 07 §3.7 没写任何选项的默认值，但
 *    led_effects.c:148 是 `k = scene_bri * global_brightness`，brightness=0 就是全黑。
 *    而 verify/S12.sh 步骤 ⑥ 的三条命令
 *      scene solid   --color 255,150,64
 *      scene breathe --color 255,150,64 --period 3000
 *      scene comet   --color 0,208,255 --period 1200 --param 4
 *    **一条都没带 --bri** —— 默认 0 的话三个效果全是黑的，而 S12 要负责人原话
 *    「三个效果都见到了」。这是唯一一个被改成非零的默认值；其余选项（--color/--period/
 *    --param/--dir/--ease/--repeat/--duration/--color2）一律留协议零值，没有隐式默认。
 *    后果是 `scene solid` 不带 --color 会是黑的，usage 里写明了。
 *
 * ⑦ **哪些子命令等应答：query 等 32 字节 info（且忽略 --no-ack），level 一律不等，
 *    其余看 --no-ack。** 依据是 07 §3.6 的 socket 服务分支：QUERY 无条件回 info；
 *    `LEVEL 一律不回，哪怕它置了 ACK 位`（25 Hz 回包纯属浪费）。所以 level 要是去 recv
 *    就是挂 2 秒然后报超时。副作用如实记一句：**level 永远 rc=0**，
 *    它的 LED_E_* 状态在协议上就拿不到。
 *    `raw` 的应答期望按用户给的字节现算（cmd 在偏移 2、flags 在 6..7 小端），
 *    这样它才真能用来调协议 —— 比如故意发个坏 magic 并置 ACK 位，看回的是不是 LED_E_MAGIC。
 *
 * ⑧ **--path 与 --abstract 同时给时 --path 胜**（不报错），与 ledd.c 的
 *    `if (sock_path) … else sock_name` 一致；两个选项各自"后来的覆盖先来的"。
 *    另外：SIGPIPE 设 SIG_IGN（daemon 半途死掉时 send 别把自己打死），
 *    收包设 2 秒 SO_RCVTIMEO（daemon 不回包时报错退出，不许挂死在验收脚本里）。
 *    连接阶段的失败 = rc 3；连上之后的 send/recv 失败 = rc 1（运行期故障，不是「连不上」）。
 *
 * 本文件与 ledd.c / led_effects.c 一样假定**小端主机**（结构体直接上线）。
 * 目标平台 aarch64 与开发机都是小端；协议在 07 §2.1 里也写死了小端。
 */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE        /* macOS：把被 -std=c11 收紧的扩展放回来；Linux/musl 忽略本宏 */

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include "led_proto.h"

/* 07 §3.7 的四档退出码。0/1 由 daemon 的应答决定，2/3 由本地决定。 */
#define RC_OK    0      /* 应答 LED_E_OK（或按 ⑦ 不需要应答且发送成功） */
#define RC_FAIL  1      /* 应答非 OK，或连上之后的收发故障 */
#define RC_ARG   2      /* 参数错 —— 见文件头 ②，必须在 connect 之前判完 */
#define RC_CONN  3      /* 连不上 daemon */

#define LEDCLI_PARENT_HZ 198000000u   /* = ws2812b.c 的 PARENT_HZ，见文件头 ④ */
#define RECV_TIMEOUT_S   2            /* 见文件头 ⑧ */

/* ── 效果名表 ────────────────────────────────────────────────────────────
 * 覆盖 enum led_fx 全部编号，不只 v0.1 实现的 0..3 —— 见文件头 ①。
 * 条数用 _Static_assert 钉住：往 enum 里加了效果却忘了加名字，编译期就红。 */
static const struct { const char *name; uint8_t fx; } FX_LOWER[] = {
    { "off",         LED_FX_OFF         },
    { "solid",       LED_FX_SOLID       },
    { "breathe",     LED_FX_BREATHE     },
    { "comet",       LED_FX_COMET       },
    { "level",       LED_FX_LEVEL       },
    { "blink",       LED_FX_BLINK       },
    { "progress",    LED_FX_PROGRESS    },
    { "flash",       LED_FX_FLASH       },
    { "wipe",        LED_FX_WIPE        },
    { "rainbow",     LED_FX_RAINBOW     },
    { "gradient",    LED_FX_GRADIENT    },
    { "pulse_level", LED_FX_PULSE_LEVEL },
    { "raw",         LED_FX_RAW         },
};
_Static_assert(sizeof FX_LOWER / sizeof FX_LOWER[0] == LED_FX__COUNT,
               "效果名表和 enum led_fx 的条数对不上（led_proto.h 加了效果？）");

/* query 那一行里的大写效果名，下标就是 enum 值 —— 见文件头 ③。 */
static const char *const FX_UPPER[LED_FX__COUNT] = {
    "OFF", "SOLID", "BREATHE", "COMET", "LEVEL", "BLINK", "PROGRESS",
    "FLASH", "WIPE", "RAINBOW", "GRADIENT", "PULSE_LEVEL", "RAW",
};

/* enum led_err 的名字，下标就是 status。rc=1 时打给人看。 */
static const char *const ERR_NAMES[] = {
    "LED_E_OK", "LED_E_MAGIC", "LED_E_CMD", "LED_E_PARAM",
    "LED_E_UNSUPPORTED", "LED_E_SPI",
};

/* ── 7 个子命令 ──────────────────────────────────────────────────────────
 * npos 含子命令本身：`off` / `query` 是 1，其余是 2。多给少给都是 rc=2。 */
static const struct { const char *name; int npos; uint8_t cmd; } SUBS[] = {
    { "scene",   2, LED_CMD_SCENE      },
    { "overlay", 2, LED_CMD_OVERLAY    },
    { "level",   2, LED_CMD_LEVEL      },
    { "bri",     2, LED_CMD_BRIGHTNESS },
    { "off",     1, LED_CMD_OFF        },
    { "query",   1, LED_CMD_QUERY      },
    { "raw",     2, 0                  },   /* raw 的 cmd 由用户给的字节决定 */
};

/* ── 9 个带值选项 + --no-ack 开关 + 两个连接选项 ───────────────────────── */
static const struct { const char *name; int arity; } OPTS[] = {
    { "--abstract", 1 }, { "--path",   1 },                    /* 连接目标，二选一 */
    { "--color",    1 }, { "--color2", 1 }, { "--bri",   1 },  /* 以下 9 个带值 */
    { "--period",   1 }, { "--duration", 1 }, { "--repeat", 1 },
    { "--param",    1 }, { "--dir",    1 }, { "--ease",  1 },
    { "--no-ack",   0 },                                       /* 开关 */
};

enum reply_kind { REPLY_NONE, REPLY_ACK, REPLY_INFO };

static void usage(void)
{
    fputs("用法: ledcli [--abstract <name> | --path <sock>] <子命令>\n"
          "\n"
          "  scene   <off|solid|breathe|comet> [选项]   设 base 层场景（常驻）\n"
          "  overlay <solid|breathe|comet>     [选项]   一次性动效，必须带 --duration\n"
          "  level   <0..255>                           参数流（v0.1 收下但没有效果用它）\n"
          "  bri     <0..255>                           全局亮度上限\n"
          "  off                                        清两层，黑帧\n"
          "  query                                      打一行人读的状态\n"
          "  raw     <64 个 hex 字符>                    直接发 32 字节，协议调试用\n"
          "\n"
          "选项：--color R,G,B   --color2 R,G,B   --bri N      --period MS\n"
          "      --duration MS   --repeat N       --param N    --dir 0|1\n"
          "      --ease N        --no-ack\n"
          "\n"
          "  --abstract 默认 ledd（抽象命名空间，Linux 独有）；--path 走文件路径 socket,\n"
          "  两个都给时 --path 胜。主机自验只能用 --path。\n"
          "  --bri 默认 255，其余选项默认 0 —— 所以 `scene solid` 不带 --color 是黑的。\n"
          "\n"
          "退出码：0 = LED_E_OK  1 = 应答非 OK  2 = 参数错  3 = 连不上 daemon\n", stderr);
}

/* enc 名 → 实际 SCLK（MHz）。见文件头 ④：正本在 ws2812b.c，这里按 BAUDR 复算。 */
static double enc_sclk_mhz(const char *enc)
{
    static const struct { const char *enc; unsigned baudr; } T[] = {
        { "n3", 72u }, { "n6", 36u }, { "n8", 30u },
    };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (!strcmp(enc, T[i].enc))
            return (double)LEDCLI_PARENT_HZ / (double)T[i].baudr / 1e6;
    return 0.0;                                  /* 认不出的 enc：打 0.000000，一眼可见 */
}

static const char *fx_upper(uint8_t fx)
{
    return fx < LED_FX__COUNT ? FX_UPPER[fx] : "UNKNOWN";
}

static const char *err_name(uint8_t status)
{
    return status < sizeof ERR_NAMES / sizeof ERR_NAMES[0] ? ERR_NAMES[status] : "LED_E_?";
}

/* 严格十进制解析：拒绝空串、符号、前导空白、尾部残渣、越界。成功 0，失败 -1（已打印）。
 * 用 s[0] 先挡一手是因为 strtoul 会吃掉前导空白和 '-'（"-1" 会绕成一个巨大的无符号数）。 */
static int parse_num(const char *s, unsigned long lo, unsigned long hi,
                     const char *what, unsigned long *out)
{
    char *end;
    unsigned long v;

    if (s[0] >= '0' && s[0] <= '9') {
        errno = 0;
        v = strtoul(s, &end, 10);
        if (!errno && *end == '\0' && v >= lo && v <= hi) { *out = v; return 0; }
    }
    fprintf(stderr, "ledcli: %s 要一个 %lu..%lu 的十进制数，收到 \"%s\"\n", what, lo, hi, s);
    return -1;
}

/* "R,G,B" → dst[3]，每项 0..255。成功 0，失败 -1（已打印）。 */
static int parse_rgb(const char *s, uint8_t *dst, const char *what)
{
    const char *p = s;

    for (int i = 0; i < 3; i++) {
        char *end;
        unsigned long v;

        if (p[0] < '0' || p[0] > '9') goto bad;
        errno = 0;
        v = strtoul(p, &end, 10);
        if (errno || v > 255) goto bad;
        if (i < 2) {
            if (*end != ',') goto bad;
            p = end + 1;
        } else if (*end != '\0') {
            goto bad;
        }
        dst[i] = (uint8_t)v;
    }
    return 0;
bad:
    fprintf(stderr, "ledcli: %s 要 R,G,B 三个 0..255 的数，收到 \"%s\"\n", what, s);
    return -1;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* 64 个 hex 字符 → 32 字节。成功 0，失败 -1（已打印）。 */
static int parse_hex_msg(const char *s, uint8_t *out)
{
    size_t n = strlen(s);

    if (n != (size_t)LED_MSG_SZ * 2) {
        fprintf(stderr, "ledcli: raw 要正好 %d 个 hex 字符（%d 字节），收到 %zu 个\n",
                LED_MSG_SZ * 2, LED_MSG_SZ, n);
        return -1;
    }
    for (int i = 0; i < LED_MSG_SZ; i++) {
        int hi = hexval(s[2 * i]), lo = hexval(s[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            fprintf(stderr, "ledcli: raw 第 %d 个字节不是 hex：\"%c%c\"\n",
                    i + 1, s[2 * i], s[2 * i + 1]);
            return -1;
        }
        out[i] = (uint8_t)(hi * 16 + lo);
    }
    return 0;
}

/* 连上 daemon。成功返回 fd（>=0），失败返回 -1（已打印）—— 调用方一律 rc=3。
 * SEQPACKET 首选、EPROTONOSUPPORT 回落 STREAM，理由见文件头 ⑤。 */
static int sock_connect(const char *path, const char *name)
{
    struct sockaddr_un a;
    socklen_t len;
    struct timeval tv;
    size_t nl;
    int fd;

    fd = socket(AF_UNIX, SOCK_SEQPACKET, 0);
    if (fd < 0 && (errno == EPROTONOSUPPORT || errno == ESOCKTNOSUPPORT))
        fd = socket(AF_UNIX, SOCK_STREAM, 0);      /* macOS：AF_UNIX 没有 SEQPACKET */
    if (fd < 0) {
        fprintf(stderr, "ledcli: socket: %s\n", strerror(errno));
        return -1;
    }

    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    if (path) {
        nl = strlen(path);
        memcpy(a.sun_path, path, nl);              /* 长度已在解析阶段查过 */
        len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + nl + 1);
    } else {
        nl = strlen(name);
        a.sun_path[0] = '\0';                      /* 抽象命名空间标志（07 §3.6） */
        memcpy(a.sun_path + 1, name, nl);
        len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + nl);
    }

    if (connect(fd, (struct sockaddr *)&a, len) < 0) {
        fprintf(stderr, "ledcli: 连不上 %s%s: %s\n",
                path ? "" : "@", path ? path : name, strerror(errno));
        close(fd);
        return -1;
    }

    tv.tv_sec = RECV_TIMEOUT_S;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);   /* 设不上不致命 */
    return fd;
}

/* 收满 want 字节才算完 —— STREAM 回落下应答可能分片，见文件头 ⑤。
 * 成功 0，失败 -1（errno 已置，超时是 EAGAIN/EWOULDBLOCK）。 */
static int recv_exact(int fd, void *buf, size_t want)
{
    size_t got = 0;

    while (got < want) {
        ssize_t r = recv(fd, (char *)buf + got, want - got, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) { errno = ECONNRESET; return -1; }
        got += (size_t)r;
    }
    return 0;
}

/* query 的那一行。格式被 verify/S12.sh 整行锚定，见文件头 ③ —— 别动。 */
static void print_info(const struct led_info *in)
{
    char enc[sizeof in->enc + 1], layout[sizeof in->layout + 1];

    memcpy(enc, in->enc, sizeof in->enc);
    enc[sizeof in->enc] = '\0';
    memcpy(layout, in->layout, sizeof in->layout);
    layout[sizeof in->layout] = '\0';

    printf("ledd v%u  %u 颗  %s @%fMHz  layout=%s  fps=%u  bri=%u  budget=%umA  fx=%s(%s)\n",
           (unsigned)in->ver, (unsigned)in->n_led, enc, enc_sclk_mhz(enc), layout,
           (unsigned)in->fps, (unsigned)in->global_bri, (unsigned)in->budget_mA,
           fx_upper(in->fx), in->layer == LED_LAYER_OVERLAY ? "overlay" : "base");
}

int main(int argc, char **argv)
{
    union { struct led_msg m; uint8_t b[LED_MSG_SZ]; } tx;
    const char *sock_path = NULL, *sock_name = "ledd";
    const char *pos[4];
    int npos = 0, no_ack = 0, have_duration = 0, is_raw = 0;
    int sub = -1, fd;
    enum reply_kind want;
    unsigned long v;

    /* ══ 第一段：解析。这一段里一个 socket 调用都没有 —— 见文件头 ② ══════════ */

    memset(&tx, 0, sizeof tx);
    tx.m.magic      = LED_MAGIC;
    tx.m.ver        = LED_VER;
    tx.m.brightness = 255;               /* 唯一的非零默认值，见文件头 ⑥ */
    tx.m.seq        = (uint16_t)getpid();

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *val = NULL;
        int arity = -1;

        if (a[0] != '-' || a[1] != '-') {                 /* 位置参数 */
            if (npos >= (int)(sizeof pos / sizeof pos[0])) {
                fprintf(stderr, "ledcli: 位置参数太多，多出来的是 \"%s\"\n", a);
                usage();
                return RC_ARG;
            }
            pos[npos++] = a;
            continue;
        }

        for (size_t k = 0; k < sizeof OPTS / sizeof OPTS[0]; k++)
            if (!strcmp(a, OPTS[k].name)) { arity = OPTS[k].arity; break; }

        if (arity < 0) {
            fprintf(stderr, "ledcli: 未知选项 %s\n", a);
            usage();
            return RC_ARG;
        }
        if (arity && i + 1 >= argc) {
            fprintf(stderr, "ledcli: %s 缺参数\n", a);
            usage();
            return RC_ARG;
        }
        if (arity) val = argv[++i];

        if      (!strcmp(a, "--abstract")) sock_name = val;
        else if (!strcmp(a, "--path"))     sock_path = val;
        else if (!strcmp(a, "--no-ack"))   no_ack = 1;
        else if (!strcmp(a, "--color")) {
            if (parse_rgb(val, &tx.m.r, "--color") < 0) return RC_ARG;
        } else if (!strcmp(a, "--color2")) {
            if (parse_rgb(val, &tx.m.r2, "--color2") < 0) return RC_ARG;
        } else if (!strcmp(a, "--bri")) {
            if (parse_num(val, 0, 255, "--bri", &v) < 0) return RC_ARG;
            tx.m.brightness = (uint8_t)v;
        } else if (!strcmp(a, "--period")) {
            if (parse_num(val, 0, 65535, "--period", &v) < 0) return RC_ARG;
            tx.m.period_ms = (uint16_t)v;
        } else if (!strcmp(a, "--duration")) {
            if (parse_num(val, 0, 65535, "--duration", &v) < 0) return RC_ARG;
            tx.m.duration_ms = (uint16_t)v;
            have_duration = 1;
        } else if (!strcmp(a, "--repeat")) {
            if (parse_num(val, 0, 255, "--repeat", &v) < 0) return RC_ARG;
            tx.m.repeat = (uint8_t)v;
        } else if (!strcmp(a, "--param")) {
            if (parse_num(val, 0, 255, "--param", &v) < 0) return RC_ARG;
            tx.m.param = (uint8_t)v;
        } else if (!strcmp(a, "--dir")) {
            if (parse_num(val, 0, 1, "--dir", &v) < 0) return RC_ARG;
            tx.m.dir = (uint8_t)v;
        } else if (!strcmp(a, "--ease")) {
            if (parse_num(val, 0, 255, "--ease", &v) < 0) return RC_ARG;
            tx.m.ease = (uint8_t)v;
        }
    }

    /* --color / --color2 靠 r/r2 后面紧跟 g,b / g2,b2 才能一次填三个（led_proto.h 的偏移
     * 9,10,11 与 12,13,14）。布局要是被改了，这里就静默写错字段 —— 钉一下。 */
    _Static_assert(offsetof(struct led_msg, g)  == offsetof(struct led_msg, r)  + 1
                && offsetof(struct led_msg, b)  == offsetof(struct led_msg, r)  + 2
                && offsetof(struct led_msg, g2) == offsetof(struct led_msg, r2) + 1
                && offsetof(struct led_msg, b2) == offsetof(struct led_msg, r2) + 2,
                   "r,g,b / r2,g2,b2 不再连续，parse_rgb 写的是别的字段");

    if (npos == 0) { usage(); return RC_ARG; }

    for (size_t k = 0; k < sizeof SUBS / sizeof SUBS[0]; k++)
        if (!strcmp(pos[0], SUBS[k].name)) { sub = (int)k; break; }
    if (sub < 0) {
        fprintf(stderr, "ledcli: 未知子命令 \"%s\"\n", pos[0]);
        usage();
        return RC_ARG;
    }
    if (npos != SUBS[sub].npos) {
        fprintf(stderr, "ledcli: %s 要 %d 个位置参数，给了 %d 个\n",
                SUBS[sub].name, SUBS[sub].npos - 1, npos - 1);
        usage();
        return RC_ARG;
    }
    tx.m.cmd = SUBS[sub].cmd;

    if (!strcmp(pos[0], "scene") || !strcmp(pos[0], "overlay")) {
        int fx = -1;
        for (size_t k = 0; k < sizeof FX_LOWER / sizeof FX_LOWER[0]; k++)
            if (!strcmp(pos[1], FX_LOWER[k].name)) { fx = FX_LOWER[k].fx; break; }
        if (fx < 0) {                              /* 见文件头 ①：这里就是 rc=2 */
            fprintf(stderr, "ledcli: 未知效果名 \"%s\"\n", pos[1]);
            usage();
            return RC_ARG;
        }
        tx.m.effect = (uint8_t)fx;
        tx.m.layer  = !strcmp(pos[0], "overlay") ? LED_LAYER_OVERLAY : LED_LAYER_BASE;

        /* overlay 的 duration 客户端就挡（07 §3.7「必须带 --duration」）。
         * daemon 侧 led_engine_apply 也查 duration_ms==0 → LED_E_PARAM，
         * 那条路径只有走 raw 才碰得到。 */
        if (tx.m.layer == LED_LAYER_OVERLAY && (!have_duration || tx.m.duration_ms == 0)) {
            fprintf(stderr, "ledcli: overlay 必须带 --duration，且不能是 0\n");
            usage();
            return RC_ARG;
        }
    } else if (!strcmp(pos[0], "level")) {
        if (parse_num(pos[1], 0, 255, "level", &v) < 0) return RC_ARG;
        tx.m.level = (uint8_t)v;
    } else if (!strcmp(pos[0], "bri")) {
        if (parse_num(pos[1], 0, 255, "bri", &v) < 0) return RC_ARG;
        tx.m.brightness = (uint8_t)v;    /* led_effects.c 的 BRIGHTNESS 读的是这个字段 */
    } else if (!strcmp(pos[0], "raw")) {
        if (parse_hex_msg(pos[1], tx.b) < 0) return RC_ARG;
        is_raw = 1;                      /* 32 字节整体由用户给定，magic/ver/seq 都不覆盖 */
    }

    /* 连接目标的长度也是参数错，一并在 connect 之前判掉。 */
    if (sock_path) {
        if (strlen(sock_path) >= sizeof ((struct sockaddr_un *)0)->sun_path) {
            fprintf(stderr, "ledcli: --path 太长（上限 %zu 字符）\n",
                    sizeof ((struct sockaddr_un *)0)->sun_path - 1);
            return RC_ARG;
        }
    } else if (strlen(sock_name) + 1 > sizeof ((struct sockaddr_un *)0)->sun_path) {
        fprintf(stderr, "ledcli: --abstract 名字太长（上限 %zu 字符）\n",
                sizeof ((struct sockaddr_un *)0)->sun_path - 1);
        return RC_ARG;
    }

    /* 应答期望，见文件头 ⑦。 */
    if (is_raw) {
        uint16_t fl = (uint16_t)(tx.b[6] | (tx.b[7] << 8));    /* flags @6，小端 */
        if      (tx.b[2] == LED_CMD_QUERY) want = REPLY_INFO;  /* cmd @2 */
        else if (tx.b[2] == LED_CMD_LEVEL) want = REPLY_NONE;
        else                               want = (fl & LED_FLAG_ACK) ? REPLY_ACK : REPLY_NONE;
    } else if (tx.m.cmd == LED_CMD_QUERY) {
        want = REPLY_INFO;                          /* query 忽略 --no-ack */
        tx.m.flags |= LED_FLAG_ACK;
    } else if (tx.m.cmd == LED_CMD_LEVEL) {
        want = REPLY_NONE;                          /* ledd 一律不回 LEVEL */
    } else if (no_ack) {
        want = REPLY_NONE;
    } else {
        want = REPLY_ACK;
        tx.m.flags |= LED_FLAG_ACK;
    }

    /* ══ 第二段：连接与收发。到这里为止不可能再返回 RC_ARG ══════════════════ */

    signal(SIGPIPE, SIG_IGN);            /* daemon 半途死掉时 send 别把自己打死 */

    fd = sock_connect(sock_path, sock_name);
    if (fd < 0) return RC_CONN;

    if (send(fd, tx.b, LED_MSG_SZ, 0) != (ssize_t)LED_MSG_SZ) {
        fprintf(stderr, "ledcli: send: %s\n", strerror(errno));
        close(fd);
        return RC_FAIL;
    }

    if (want == REPLY_NONE) { close(fd); return RC_OK; }

    if (want == REPLY_INFO) {
        struct led_info in;
        if (recv_exact(fd, &in, sizeof in) < 0) {
            fprintf(stderr, "ledcli: 收 info(%d 字节)失败: %s\n", LED_INFO_SZ, strerror(errno));
            close(fd);
            return RC_FAIL;
        }
        close(fd);
        if (in.magic != LED_MAGIC || in.ver != LED_VER) {
            fprintf(stderr, "ledcli: info 的 magic/ver 不对（%02x/%u）\n",
                    (unsigned)in.magic, (unsigned)in.ver);
            return RC_FAIL;
        }
        print_info(&in);
        if (in.status != LED_E_OK) {
            fprintf(stderr, "ledcli: %s\n", err_name(in.status));
            return RC_FAIL;
        }
        return RC_OK;
    }

    {
        struct led_ack ack;
        if (recv_exact(fd, &ack, sizeof ack) < 0) {
            fprintf(stderr, "ledcli: 收 ack(%d 字节)失败: %s\n", LED_ACK_SZ, strerror(errno));
            close(fd);
            return RC_FAIL;
        }
        close(fd);
        if (ack.magic != LED_MAGIC || ack.ver != LED_VER) {
            fprintf(stderr, "ledcli: ack 的 magic/ver 不对（%02x/%u）\n",
                    (unsigned)ack.magic, (unsigned)ack.ver);
            return RC_FAIL;
        }
        /* seq 只警告不改退出码：它是调试线索，不该让「灯已经按命令亮了」判成失败。 */
        if (!is_raw && ack.seq != tx.m.seq)
            fprintf(stderr, "ledcli: 警告 ack.seq=%u 不是请求的 %u\n",
                    (unsigned)ack.seq, (unsigned)tx.m.seq);
        if (ack.status != LED_E_OK) {
            fprintf(stderr, "ledcli: %s (fx=%s, %u 颗)\n",
                    err_name(ack.status), fx_upper(ack.fx), (unsigned)ack.n_led);
            return RC_FAIL;
        }
        return RC_OK;
    }
}
