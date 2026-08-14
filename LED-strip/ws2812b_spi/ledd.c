/* ledd.c · WS2812B 渲染守护进程 —— S5 交付的是「无 socket 的那一半」
 *
 * 正本规格：Implementation plan/07-实现规格.md §3.6（命令行 / 启动序列 / 主循环 /
 * sink 抽象）。主循环那三个刻意选择（落后跳帧不追赶、静态场景降 1 Hz、信号只置标志位）
 * 的理由在 01-daemon-与协议.md §1.1，本文件不复述。
 *
 * ⚠ 本文件**只 include 头文件，绝不 include led_effects.c** —— 它只用公共接口，
 *   编译命令是 `cc … ledd.c led_effects.c ws2812b.c -lm`（分开编译）。
 *   跟着 led_fx_test.c 那个 `#include "led_effects.c"` 的写法抄下来就是
 *   duplicate symbol，验收当场挂。见 ../DECISIONS.md「S3-1」。
 *
 * ── S5 · 2026-08-10 当场落盘的决定（同步在 ../DECISIONS.md S5-1..S5-8）──
 *
 * ① **每 60 秒往 stderr 打一行 `stat frames=<n> late=<k> maxjit=<us>`**（10-步骤卡 S5 点名）。
 *    这是 S15 挂机验收「动画无漂移」唯一可能的客观判据：`verify/S15.sh` 数的是
 *    `grep -c '^stat ' /data/local/tmp/ledd.log`，**行首必须是 `stat ` 这五个字符**，
 *    别加时间戳前缀、别换词。frames / late 是**累计值**（S15 要用 frames ≈ 50 × 经过秒数
 *    判漂移），maxjit 是**本 60 秒窗口内**的最大延迟、每打印一次清零 ——
 *    累计最大值会被开机第一帧的冷启动尖峰永久钉住，之后再也不动，等于没测。
 *
 * ② **退出时那行 stat 必须打在黑帧之前。** `verify/S5.sh` 判黑帧用的是
 *    `tail -c 400 /tmp/sim.txt | grep -c '48;2;0;0;0'`，而 `--sim` 下 stdout 和 stderr
 *    是同一个文件；把 stat 挪到黑帧之后就会把黑帧往文件前面推。10 颗灯的黑帧是
 *    191 字节、400 的余量看着够，但这是隐式耦合 —— 写在这里省得后人「顺手」把它
 *    挪到 return 前面。
 *
 * ③ **信号 handler 不带 SA_RESTART**：poll 被 SIGTERM 打断要立刻返回，
 *    循环顶上才看得见 g_stop。带 SA_RESTART 的话静态场景（1 Hz）最坏要等满一秒才退。
 *    handler 本身只置 `g_stop = 1`，黑帧在循环外发 —— ioctl 不是异步信号安全的
 *    （07 §3.6 启动序列第 2 条）。
 *
 * ④ **bufsiz 读不到时只警告不退出。** 07 §3.6 只写了「超了立刻报错退出」，没写
 *    /sys/module/spidev/parameters/bufsiz 读不到怎么办 —— 而 spidev 编进内核
 *    （而不是当模块）时这个路径根本不存在。读不到 = 无法比较，不等于超了；
 *    在这里退出会把一种完全正常的板子配置判死。
 *
 * ⑤ **sink 连续失败时降到 1 Hz 重试**（01 §1.1 的 `spi_backoff`）：SPI 坏掉时不按
 *    50 FPS 空转刷日志，成功一帧立刻回正常节拍。失败日志只打第一条、之后每 60 条一条，
 *    否则 SPI 一坏就能把 /data 写满。
 *
 * ⑥ **`--abstract` / `--path` 在 S5 只解析不使用**（socket 层归 S7，**已于同日落地**,
 *    见下面 ⑦..⑪）。S5 就把这两个选项吃掉，是因为 `verify/S7.sh` 起 daemon 时带的是
 *    `--path /tmp/ledd.sock` —— 不吃就是「未知选项」退出 2。
 *
 * ⚠ `verify/S5.sh` 的两条判据 2026-08-10 实测都有缺陷（黑帧那条恒真、frames 下界
 *   在「改完本文件后的第一次验收」上假红），**已由同日的「S5补」收紧并实跑验证**：
 *   计时前先预热一次、被测实例带 `--gamma 1.0`、判据换成 `allblack_frames=1`。
 *   见 ../DECISIONS.md「S5-8」「S5补-1」。改本文件时若发现验收行为与注释对不上，
 *   先读那两条，别直接动脚本。
 *
 * ── S7 · 2026-08-10 当场落盘的决定（同步在 ../DECISIONS.md S7-1..S7-6）──
 *
 * ⑦ **bind 的 socket 类型和 ledcli 一样：SEQPACKET 首选、`EPROTONOSUPPORT` 回落
 *    `SOCK_STREAM`。** macOS 的 `AF_UNIX` 没有 SEQPACKET（S6 实测 `errno=43`），
 *    不回落主机上就没有 daemon 可验。板子是 Linux，走的仍是 07 §3.6 写的 SEQPACKET。
 *    回落的代价：STREAM 没有消息边界，所以 `service_sockets` 按 **32 字节整块**切,
 *    一次 recv 里有几条就处理几条、余下的零头按 §3.6「短包丢弃」丢掉。
 *    SEQPACKET 下一次 recv 永远只有一条，这段循环等价于原样。见 ../DECISIONS.md S6-7。
 *
 * ⑧ **bind 失败分三种处置，其中一种是刻意不退出的：**
 *      · `--path` 任何失败      → 报错退出（主机自验通道，必须响亮地坏）
 *      · `--abstract` EADDRINUSE → 报错退出（**这是 07 §3.6 第 5 条真正要防的**：
 *                                  抽象 socket 随进程消失，EADDRINUSE 一定意味着
 *                                  真有活着的实例，两个实例抢一条灯带必须拦住）
 *      · `--abstract` 其它失败   → **打警告，继续无 socket 渲染**
 *    第三条是偏离 07 §3.6（那里写「bind 失败退出」），理由有两层：
 *      ① macOS 上抽象命名空间**根本不存在**，实测 bind 回 `ENOENT` ——
 *         而 `verify/S5.sh` 起的两个实例都不带 `--path`/`--abstract`（默认抽象名 ledd）。
 *         照字面退出 = **把已验的 S5 当场改红**，那是 CLAUDE.md 点名的最坏操作。
 *      ② 对灯具来说，「socket 没起来但灯还在暗呼吸」比「整条灯灭掉」更好诊断 ——
 *         这正是 boot 场景存在的理由（led_effects.c 文件头：暗呼吸 = 板子活着但 App 没在管）。
 *    Linux 上抽象 bind 除了 EADDRINUSE 几乎不可能失败（不碰文件系统、不看权限），
 *    所以第三条实际只在开发机上走到。
 *    ⚠ 那行警告走 stderr，而 `--sim` 下 stdout/stderr 是同一个文件 ——
 *      已实测它不影响 S5 的两条判据（`frames` 数 `\r`，警告不含 `\r`；
 *      `allblack_frames` 数「整行只由黑像素组成」的行，警告行不匹配）。
 *
 * ⑨ **`--path` 的残留 socket 文件要探活之后才敢删。** 路径 socket 和抽象 socket 不同,
 *    进程被 SIGKILL 掉会留下文件，之后 bind 永远 EADDRINUSE。处置不是无条件 `unlink`
 *    （那会让第二个实例静默偷走 socket，第一个还在瞎跑 —— 恰好是 §3.6 第 5 条要防的），
 *    而是先 `connect()` 探一下：连得上 = 真有活实例 → 退出；连不上 = 残留文件 → unlink 重试。
 *    正常退出时也 unlink 自己那个文件。
 *
 * ⑩ **看门狗只在 `to > 0` 那条分支里喂**（07 §3.6 主循环原样）。理论上渲染慢到每轮
 *    `to <= 0` 时它就不再被调用 —— 10 颗灯下不可能（一帧几十微秒），且这是规格的形状,
 *    不在 S7 改。真要改先问人。
 *
 * ⑪ **`query` 的 `led_info` 由本文件组装**（`led_engine_apply` 对 QUERY 只回 `LED_E_OK`,
 *    见 led_effects.c 的注释）。`fx`/`layer` 取的是**当前生效层**：
 *    `overlay_active ? overlay.effect : base.effect`。这两个字段的取法被
 *    `verify/S7.sh`（抽 `fx=BREATHE(base)`）和 `verify/S12.sh`（整行锚定）钉着。
 *    `enc`/`layout` 用定长 memcpy 填（不用 strncpy，避免 gcc 的 -Wstringop-truncation）。
 */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE        /* macOS：把被 -std=c11 收紧的扩展放回来；Linux/musl 忽略本宏 */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "led_effects.h"
#include "ws2812b.h"

#define IDLE_NS      1000000000L    /* 1 Hz —— 静态场景的保活刷新（01 §1.1） */
#define STAT_PERIOD_S       60      /* 见文件头 ① */
#define SINK_LOG_EVERY      60      /* 见文件头 ⑤ */
#define MAX_CLIENTS          4      /* 07 §3.6：ledcli 一边调、App 一边跑是常态 */

static volatile sig_atomic_t g_stop = 0;

static void on_stop(int sig) { (void)sig; g_stop = 1; }   /* 只置标志位，见文件头 ③ */

/* ── 绝对时刻调度：不用 sleep(20ms)，否则每帧的处理耗时都累积成漂移（01 §1.1）── */

static void ts_add(struct timespec *t, long ns)
{
    t->tv_nsec += ns;
    while (t->tv_nsec >= 1000000000L) { t->tv_nsec -= 1000000000L; t->tv_sec++; }
}

static long ms_until(const struct timespec *t)
{
    struct timespec n; clock_gettime(CLOCK_MONOTONIC, &n);
    return (t->tv_sec - n.tv_sec) * 1000L + (t->tv_nsec - n.tv_nsec) / 1000000L;
}

static uint32_t now_ms(void)
{
    struct timespec n; clock_gettime(CLOCK_MONOTONIC, &n);
    /* 截成 uint32_t 会在 49.7 天后回绕；引擎侧的时间比较全是无符号减法，回绕安全
     * （断言 #20 专门测过看门狗的回绕用例）。 */
    return (uint32_t)((uint64_t)n.tv_sec * 1000u + (uint64_t)n.tv_nsec / 1000000u);
}

/* ── 输出后端：真板与终端 sim 同一个签名，--sim 只换一个函数指针（07 §3.6）── */

typedef int (*led_sink_fn)(void *self, const uint8_t *rgb, size_t n_led);

static int sim_sink(void *self, const uint8_t *rgb, size_t n)
{
    (void)self; fputs("\r", stdout);
    for (size_t i = 0; i < n; i++)
        printf("\x1b[48;2;%u;%u;%um  \x1b[0m",
               (unsigned)rgb[i*3], (unsigned)rgb[i*3+1], (unsigned)rgb[i*3+2]);
    fflush(stdout); return 0;
}

static int spi_sink(void *self, const uint8_t *rgb, size_t n)
{
    return ws2812b_show((ws2812b_ctx *)self, rgb, n);
}

/* spidev 单次传输上限。读不到返回 -1（不等于「超了」，见文件头 ④）。 */
static long spidev_bufsiz(void)
{
    FILE *f = fopen("/sys/module/spidev/parameters/bufsiz", "r");
    if (!f) return -1;
    long v = -1;
    if (fscanf(f, "%ld", &v) != 1) v = -1;
    fclose(f);
    return v;
}

static void stat_line(unsigned long long frames, unsigned long long late, long maxjit_us)
{
    fprintf(stderr, "stat frames=%llu late=%llu maxjit=%ld\n", frames, late, maxjit_us);
    fflush(stderr);
}

/* ── socket 服务层（S7，07 §3.6「socket 服务」段）──────────────────────────
 *
 * pfds[0] 永远是监听 fd，pfds[1..nfds-1] 是客户端。摘掉一个客户端时用「末尾补位」,
 * 配合**倒序遍历**，被搬过来的那个下标一定已经处理过了，不会漏也不会重。 */

struct srv {
    struct pollfd pfds[1 + MAX_CLIENTS];
    int          nfds;              /* 1（监听）+ 客户端数 */
    const char  *bound_path;        /* --path 时非 NULL，退出时要 unlink */
    const char  *enc;               /* 填进 led_info.enc */
    const char  *layout;            /* 填进 led_info.layout */
    uint8_t      fps;
    int          verbose;
};

/* 定长字符字段：不足补 0，超长截断。不用 strncpy —— gcc 会为它报
 * -Wstringop-truncation，而这里「不以 NUL 结尾」恰好是协议允许的（led_proto.h）。 */
static void set_field(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n > cap) n = cap;
    memset(dst, 0, cap);
    memcpy(dst, src, n);
}

/* 当前生效层的效果编号 —— ack.fx 与 info.fx 共用（见文件头 ⑪）。 */
static uint8_t effective_fx(const led_engine *e)
{
    return e->overlay_active ? e->overlay.effect : e->base.effect;
}

static void build_info(struct led_info *in, const led_engine *e,
                       const struct srv *s, uint16_t seq, uint8_t status)
{
    memset(in, 0, sizeof *in);
    in->magic      = LED_MAGIC;
    in->ver        = LED_VER;
    in->status     = status;
    in->fx         = effective_fx(e);
    in->seq        = seq;
    in->n_led      = (uint16_t)e->cfg.n_led;
    set_field(in->enc,    sizeof in->enc,    s->enc);
    set_field(in->layout, sizeof in->layout, s->layout);
    in->fps        = s->fps;
    in->global_bri = e->global_brightness;
    in->budget_mA  = (uint16_t)e->cfg.budget_mA;
    in->layer      = e->overlay_active ? LED_LAYER_OVERLAY : LED_LAYER_BASE;
    in->pixel_cap  = e->cfg.pixel_cap;
}

/* 填 sockaddr_un。abstract：sun_path[0]='\0' + 名字（07 §3.6 那段代码原样）。
 * 返回 addrlen，名字/路径太长返回 0。 */
static socklen_t fill_addr(struct sockaddr_un *a, const char *path, const char *name)
{
    size_t n;
    memset(a, 0, sizeof *a);
    a->sun_family = AF_UNIX;
    if (path) {
        n = strlen(path);
        if (n >= sizeof a->sun_path) return 0;
        memcpy(a->sun_path, path, n);
        return (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n + 1);
    }
    n = strlen(name);
    if (n + 1 > sizeof a->sun_path) return 0;
    a->sun_path[0] = '\0';
    memcpy(a->sun_path + 1, name, n);
    return (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n);
}

/* --path 的残留文件探活：连得上返回 1（真有活实例），连不上返回 0（残留）。见文件头 ⑨。 */
static int path_is_alive(int type, const struct sockaddr_un *a, socklen_t len)
{
    int fd = socket(AF_UNIX, type, 0), alive;
    if (fd < 0) return 0;
    alive = connect(fd, (const struct sockaddr *)a, len) == 0;
    close(fd);
    return alive;
}

/* bind + listen。成功返回监听 fd；-1 = 该退出；-2 = 抽象 bind 失败但按文件头 ⑧
 * 继续无 socket 渲染。 */
static int sock_listen(const char *path, const char *name, int verbose)
{
    struct sockaddr_un a;
    socklen_t len;
    int fd, type = SOCK_SEQPACKET;

    fd = socket(AF_UNIX, SOCK_SEQPACKET, 0);
    if (fd < 0 && (errno == EPROTONOSUPPORT || errno == ESOCKTNOSUPPORT)) {
        type = SOCK_STREAM;                     /* macOS，见文件头 ⑦ */
        fd = socket(AF_UNIX, SOCK_STREAM, 0);
    }
    if (fd < 0) { fprintf(stderr, "ledd: socket: %s\n", strerror(errno)); return -1; }

    len = fill_addr(&a, path, name);
    if (!len) {
        fprintf(stderr, "ledd: socket %s 太长（sun_path 上限 %zu）\n",
                path ? "路径" : "名字", sizeof a.sun_path - 1);
        close(fd);
        return -1;
    }

    if (bind(fd, (struct sockaddr *)&a, len) < 0) {
        int e = errno;

        if (path && e == EADDRINUSE) {          /* 见文件头 ⑨：探活之后才敢删 */
            if (path_is_alive(type, &a, len)) {
                fprintf(stderr, "ledd: %s 上已经有一个活着的实例在监听，退出\n", path);
                close(fd);
                return -1;
            }
            if (verbose)
                fprintf(stderr, "ledd: %s 是残留文件（连不上），删掉重试\n", path);
            unlink(path);
            e = bind(fd, (struct sockaddr *)&a, len) < 0 ? errno : 0;
            if (!e) goto bound;
        }

        if (!path && e == EADDRINUSE) {         /* 抽象 socket 随进程消失 → 真有活实例 */
            fprintf(stderr, "ledd: 抽象 socket @%s 已被占用，说明已有实例在跑，退出\n", name);
            close(fd);
            return -1;
        }

        close(fd);
        if (path) {                             /* 主机自验通道，必须响亮地坏 */
            fprintf(stderr, "ledd: bind %s 失败: %s\n", path, strerror(e));
            return -1;
        }
        /* 抽象 bind 的非占用失败：macOS 上没有抽象命名空间（实测 ENOENT）。
         * 不退出 —— 否则会把已验的 S5 改红。见文件头 ⑧。 */
        fprintf(stderr, "ledd: 警告 bind 抽象 socket @%s 失败: %s"
                        " —— 无 socket 继续渲染（本机没有抽象命名空间时属正常）\n",
                name, strerror(e));
        return -2;
    }

bound:
    if (listen(fd, MAX_CLIENTS) < 0) {
        fprintf(stderr, "ledd: listen: %s\n", strerror(errno));
        close(fd);
        if (path) unlink(path);
        return -1;
    }
    if (verbose)
        fprintf(stderr, "ledd: 监听 %s%s（%s）\n", path ? "" : "@", path ? path : name,
                type == SOCK_SEQPACKET ? "SEQPACKET" : "STREAM 回落");
    return fd;
}

/* accept / recv / apply / 回应答。07 §3.6「socket 服务」那段的落地。 */
static void service_sockets(led_engine *eng, struct srv *s)
{
    if (s->pfds[0].fd >= 0 && (s->pfds[0].revents & POLLIN)) {
        int c = accept(s->pfds[0].fd, NULL, NULL);
        if (c >= 0) {
            if (s->nfds - 1 < MAX_CLIENTS) {
                s->pfds[s->nfds].fd      = c;
                s->pfds[s->nfds].events  = POLLIN;
                s->pfds[s->nfds].revents = 0;
                s->nfds++;
            } else {
                if (s->verbose)
                    fprintf(stderr, "ledd: 客户端已满（%d 个），拒掉新连接\n", MAX_CLIENTS);
                close(c);
            }
        }
    }

    for (int i = s->nfds - 1; i >= 1; i--) {          /* 倒序：末尾补位才安全 */
        short re = s->pfds[i].revents;
        int   drop = 0;

        if (!re) continue;

        if (re & POLLIN) {
            uint8_t buf[LED_MSG_SZ * (MAX_CLIENTS + 1)];
            ssize_t r = recv(s->pfds[i].fd, buf, sizeof buf, 0);

            if (r == 0) {
                drop = 1;                              /* 对端关闭，摘掉这个 fd */
            } else if (r < 0) {
                if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) drop = 1;
            } else {
                /* STREAM 回落下一次 recv 可能带回多条；按 32 字节整块切，
                 * 零头按 §3.6「r < LED_MSG_SZ 丢包 + verbose 日志（不断连接）」丢掉。
                 * SEQPACKET 下 n 恒为 1，这段等价于原样。 */
                size_t n = (size_t)r / LED_MSG_SZ, rest = (size_t)r % LED_MSG_SZ;

                if (rest && s->verbose)
                    fprintf(stderr, "ledd: 丢掉 %zu 字节短包（一条要 %d 字节）\n",
                            rest, LED_MSG_SZ);

                for (size_t k = 0; k < n && !drop; k++) {
                    struct led_msg m;
                    uint32_t now;
                    int st;

                    memcpy(&m, buf + k * LED_MSG_SZ, sizeof m);   /* buf 未必对齐 */
                    now = now_ms();
                    st  = led_engine_apply(eng, &m, now);

                    if (s->verbose)
                        fprintf(stderr, "ledd: cmd=%u effect=%u layer=%u seq=%u → %d\n",
                                (unsigned)m.cmd, (unsigned)m.effect, (unsigned)m.layer,
                                (unsigned)m.seq, st);

                    if (m.cmd == LED_CMD_QUERY) {                 /* 无条件回 32 字节 */
                        struct led_info in;
                        build_info(&in, eng, s, m.seq, (uint8_t)st);
                        if (send(s->pfds[i].fd, &in, sizeof in, 0) < 0) drop = 1;
                    } else if (m.cmd != LED_CMD_LEVEL && (m.flags & LED_FLAG_ACK)) {
                        /* LEVEL 一律不回，哪怕它置了 ACK 位（§3.6：25 Hz 回包纯属浪费） */
                        struct led_ack ack;
                        memset(&ack, 0, sizeof ack);
                        ack.magic  = LED_MAGIC;
                        ack.ver    = LED_VER;
                        ack.status = (uint8_t)st;
                        ack.fx     = effective_fx(eng);
                        ack.seq    = m.seq;
                        ack.n_led  = (uint16_t)eng->cfg.n_led;
                        if (send(s->pfds[i].fd, &ack, sizeof ack, 0) < 0) drop = 1;
                    }
                }
            }
        }
        if (re & (POLLHUP | POLLERR | POLLNVAL)) drop = 1;

        if (drop) {
            close(s->pfds[i].fd);
            s->pfds[i] = s->pfds[s->nfds - 1];
            s->nfds--;
        }
    }
}

static void usage(void)
{
    fputs("用法: ledd [选项]\n"
          "  --dev <path>            spidev 节点，默认 /dev/spidev1.0\n"
          "  --leds <n>              灯珠数，默认 10，上限 256\n"
          "  --enc <n3|n6|n8>        编码，默认 n8\n"
          "  --layout <strip|ring>   默认 strip\n"
          "  --abstract <name>       抽象命名空间 socket 名，默认 ledd（Linux 独有）\n"
          "  --path <sock>           改用文件路径 socket（与 --abstract 二选一，主机自验用）\n"
          "  --gamma <f>             默认 2.4\n"
          "  --pixel-cap <n>         每像素 sum(r+g+b) 上限，默认 255，0 = 不限\n"
          "  --budget <mA>           整条电流预算，默认 700，0 = 不限\n"
          "  --fps <n>               动画帧率，默认 50\n"
          "  --sim                   不开 spidev，把帧打成终端 ANSI 色块\n"
          "  --verbose               打启动配置与异常\n", stderr);
}

int main(int argc, char **argv)
{
    const char *dev = "/dev/spidev1.0", *enc = "n8";
    const char *sock_name = "ledd", *sock_path = NULL;   /* 见文件头 ⑥：本步只解析 */
    long   n_led = 10, fps = 50, pixel_cap = 255, budget = 700;
    double gamma = 2.4;
    led_layout layout = LED_LAYOUT_STRIP;
    int sim = 0, verbose = 0;

    /* 选项表既是解析依据，也是「07 §3.6 一共 12 个选项」的可数证据。
     * arity=1 吃一个值，arity=0 是开关。 */
    static const struct { const char *name; int arity; } OPTS[] = {
        {"--dev",1}, {"--leds",1},      {"--enc",1},    {"--layout",1},
        {"--abstract",1}, {"--path",1}, {"--gamma",1},  {"--pixel-cap",1},
        {"--budget",1}, {"--fps",1},    {"--sim",0},    {"--verbose",0},
    };

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = NULL;
        int arity = -1;
        for (size_t k = 0; k < sizeof OPTS / sizeof OPTS[0]; k++)
            if (!strcmp(a, OPTS[k].name)) { arity = OPTS[k].arity; break; }

        if (arity < 0)              { fprintf(stderr, "ledd: 未知选项 %s\n", a); usage(); return 2; }
        if (arity && i + 1 >= argc) { fprintf(stderr, "ledd: %s 缺参数\n", a);   usage(); return 2; }
        if (arity) v = argv[++i];

        if      (!strcmp(a, "--dev"))       dev = v;
        else if (!strcmp(a, "--enc"))       enc = v;
        else if (!strcmp(a, "--abstract"))  sock_name = v;
        else if (!strcmp(a, "--path"))      sock_path = v;
        else if (!strcmp(a, "--leds"))      n_led     = strtol(v, NULL, 10);
        else if (!strcmp(a, "--fps"))       fps       = strtol(v, NULL, 10);
        else if (!strcmp(a, "--pixel-cap")) pixel_cap = strtol(v, NULL, 10);
        else if (!strcmp(a, "--budget"))    budget    = strtol(v, NULL, 10);
        else if (!strcmp(a, "--gamma"))     gamma     = strtod(v, NULL);
        else if (!strcmp(a, "--sim"))       sim       = 1;
        else if (!strcmp(a, "--verbose"))   verbose   = 1;
        else if (!strcmp(a, "--layout")) {
            if      (!strcmp(v, "strip")) layout = LED_LAYOUT_STRIP;
            else if (!strcmp(v, "ring"))  layout = LED_LAYOUT_RING;
            else { fprintf(stderr, "ledd: --layout 只能是 strip / ring\n"); return 2; }
        }
    }

    /* 参数校验一律 rc=2（同 ws2812b_rk3576 与 ledcli 的约定），运行期故障才是 rc=1。 */
    if (n_led < 1 || n_led > LED_MAX_LED) {
        fprintf(stderr, "ledd: --leds 只能是 1..%d\n", LED_MAX_LED); return 2; }
    if (strcmp(enc, "n3") && strcmp(enc, "n6") && strcmp(enc, "n8")) {
        fprintf(stderr, "ledd: --enc 只能是 n3 / n6 / n8\n"); return 2; }
    if (fps < 1 || fps > 1000) {
        fprintf(stderr, "ledd: --fps 只能是 1..1000\n"); return 2; }
    if (!(gamma > 0.0)) {                       /* 负数与 NaN 都落进这里 */
        fprintf(stderr, "ledd: --gamma 必须为正\n"); return 2; }
    if (pixel_cap < 0 || pixel_cap > 765) {     /* 765 = 255*3，sum(r+g+b) 的物理上界 */
        fprintf(stderr, "ledd: --pixel-cap 只能是 0..765（0 = 不限）\n"); return 2; }
    if (budget < 0 || budget > 100000) {
        fprintf(stderr, "ledd: --budget 只能是 0..100000 mA（0 = 不限）\n"); return 2; }

    if (verbose)
        fprintf(stderr, "ledd: dev=%s enc=%s leds=%ld layout=%s fps=%ld gamma=%.2f "
                        "pixel_cap=%ld budget=%ld sim=%d sock=%s\n",
                dev, enc, n_led, layout == LED_LAYOUT_RING ? "ring" : "strip",
                fps, gamma, pixel_cap, budget, sim, sock_path ? sock_path : sock_name);

    /* ── 启动序列，顺序有讲究（07 §3.6）───────────────────────────────── */

    /* 1. 客户端半途死掉时 send() 不要把自己打死（S5 就摆在规格规定的位置，S7 用上了）。 */
    signal(SIGPIPE, SIG_IGN);

    /* 2. SIGTERM / SIGINT：只置 g_stop，不带 SA_RESTART（文件头 ③） */
    {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = on_stop;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0;
        sigaction(SIGTERM, &sa, NULL);
        sigaction(SIGINT,  &sa, NULL);
    }

    /* 3. 开 spidev。失败要立刻可见，不静默降级成 sim。 */
    ws2812b_ctx  *ctx  = NULL;
    led_sink_fn   sink = sim_sink;
    void         *self = NULL;

    if (!sim) {
        ctx = ws2812b_open(dev, enc, (size_t)n_led);
        if (!ctx) {
            fprintf(stderr, "ledd: 打不开 %s —— 看权限：ls -l %s（通常要 root，"
                            "或把设备节点 chmod 660 并加进对应用户组）\n", dev, dev);
            return 1;
        }
        /* 4. bufsiz 比对：超了立刻退，别等第一帧才失败。读不到只警告（文件头 ④）。 */
        {
            size_t need = ws2812b_frame_bytes(ctx, (size_t)n_led);
            long   have = spidev_bufsiz();
            if (have > 0 && need > (size_t)have) {
                fprintf(stderr, "ledd: 整帧 %zu 字节 > spidev bufsiz %ld —— "
                                "改 --enc n3，或抬 bufsiz（模块：modprobe spidev bufsiz=%zu；"
                                "内建：内核 cmdline 加 spidev.bufsiz=%zu）\n",
                        need, have, need, need);
                ws2812b_close(ctx);
                return 1;
            }
            if (have <= 0 && verbose)
                fprintf(stderr, "ledd: 读不到 /sys/module/spidev/parameters/bufsiz，"
                                "跳过比对（spidev 编进内核时本来就没有这个路径）；整帧 %zu 字节\n",
                        need);
        }
        sink = spi_sink; self = ctx;
        if (verbose)
            fprintf(stderr, "ledd: 编码 %s，实际 SCLK %.6f MHz，整帧 %zu 字节\n",
                    ws2812b_enc_name(ctx), ws2812b_sclk_hz(ctx) / 1e6,
                    ws2812b_frame_bytes(ctx, (size_t)n_led));
    }

    /* 5/6. bind + listen（S7）。三种失败的处置见文件头 ⑧。 */
    struct srv srv;
    memset(&srv, 0, sizeof srv);
    srv.bound_path = sock_path;
    srv.enc        = enc;
    srv.layout     = layout == LED_LAYOUT_RING ? "ring" : "strip";
    srv.fps        = (uint8_t)(fps > 255 ? 255 : fps);
    srv.verbose    = verbose;
    srv.nfds       = 1;

    {
        int lfd = sock_listen(sock_path, sock_name, verbose);
        if (lfd == -1) { if (ctx) ws2812b_close(ctx); return 1; }
        if (lfd == -2) { lfd = -1; srv.bound_path = NULL; }   /* 无 socket 继续渲染 */
        srv.pfds[0].fd      = lfd;
        srv.pfds[0].events  = POLLIN;
        srv.pfds[0].revents = 0;
        if (lfd < 0) srv.nfds = 0;                            /* poll 一个 fd 都不带 */
    }

    /* 7. 引擎起来就是极暗暖白呼吸，不等 App 连上。
     *    led_engine_init 内部已经调过 boot_scene，这里按 07 §3.6 第 7 步再调一次；
     *    同一个 now_ms 下它是幂等的（只写 base 与 base_t0_ms）。 */
    led_engine eng;
    led_config cfg = { .n_led     = (size_t)n_led,
                       .layout    = layout,
                       .gamma     = gamma,
                       .budget_mA = (uint32_t)budget,
                       .pixel_cap = (uint16_t)pixel_cap };
    led_engine_init(&eng, &cfg, now_ms());
    led_engine_boot_scene(&eng, now_ms());

    /* 8. 主循环 */
    uint8_t rgb[LED_MAX_LED * 3];
    unsigned long long frames = 0, late = 0;
    long  maxjit_us = 0;
    int   sink_fail = 0;

    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    struct timespec stat_at = next;
    stat_at.tv_sec += STAT_PERIOD_S;

    while (!g_stop) {
        long to = ms_until(&next);
        if (to > 0) {
            /* srv.nfds==0（抽象 bind 失败、文件头 ⑧）时 poll 退化成一次可被信号打断的
             * 精确睡眠 —— 这正是 S5 验的那条路径，主循环形状两种情况共用。 */
            for (int i = 0; i < srv.nfds; i++) srv.pfds[i].revents = 0;
            if (poll(srv.nfds ? srv.pfds : NULL, (nfds_t)srv.nfds, (int)to) > 0)
                service_sockets(&eng, &srv);
            if (eng.dirty)                                  /* 新命令立刻生效， */
                clock_gettime(CLOCK_MONOTONIC, &next);      /* 不等到下个 1 Hz 刻 */
            led_engine_watchdog(&eng, now_ms());            /* 文件头 ⑩ */
            continue;
        }

        /* 抖动 = 真正出帧的时刻比计划晚了多少（负数说明提前，夹到 0 不计） */
        struct timespec cur;
        clock_gettime(CLOCK_MONOTONIC, &cur);
        long jit_us = (long)((cur.tv_sec - next.tv_sec) * 1000000L
                           + (cur.tv_nsec - next.tv_nsec) / 1000L);
        if (jit_us > maxjit_us) maxjit_us = jit_us;

        led_engine_tick(&eng, now_ms(), rgb);
        if (sink(self, rgb, cfg.n_led) < 0) {
            if (sink_fail % SINK_LOG_EVERY == 0)
                fprintf(stderr, "ledd: 送帧失败（第 %d 次），降到 1 Hz 重试\n", sink_fail + 1);
            sink_fail++;
        } else {
            if (sink_fail && verbose) fprintf(stderr, "ledd: 送帧恢复\n");
            sink_fail = 0;
        }
        frames++;

        /* 静态场景降 1 Hz；sink 正在失败时也降 1 Hz 重试（文件头 ⑤） */
        long tick_ns = (led_engine_is_animated(&eng) && !sink_fail)
                     ? (1000000000L / fps) : IDLE_NS;

        int steps = 0;
        do { ts_add(&next, tick_ns); steps++; } while (ms_until(&next) < 0);
        late += (unsigned long long)(steps - 1);   /* 落后跳帧，不追赶 */

        if (cur.tv_sec >= stat_at.tv_sec) {        /* 每 60 秒一行（文件头 ①） */
            stat_line(frames, late, maxjit_us);
            maxjit_us = 0;
            stat_at.tv_sec = cur.tv_sec + STAT_PERIOD_S;
        }
    }

    /* 退出：先打最后一行 stat，再发黑帧 —— 顺序不能反（文件头 ②）。 */
    stat_line(frames, late, maxjit_us);
    memset(rgb, 0, cfg.n_led * 3);
    sink(self, rgb, cfg.n_led);
    if (sim) { fputc('\n', stdout); fflush(stdout); }

    for (int i = srv.nfds - 1; i >= 0; i--)                  /* 含监听 fd */
        if (srv.pfds[i].fd >= 0) close(srv.pfds[i].fd);
    if (srv.bound_path) unlink(srv.bound_path);              /* 路径 socket 要自己清，文件头 ⑨ */

    if (ctx) ws2812b_close(ctx);
    return 0;
}
