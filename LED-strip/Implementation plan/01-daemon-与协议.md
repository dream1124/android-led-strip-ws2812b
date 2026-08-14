# 01 · ledd 守护进程与线协议

上层设计与决策理由 → [README.md](README.md)。硬件参数 → [../rk3576_ws2812b.md](../rk3576_ws2812b.md)。

---

## 1. ledd 结构

单进程、**单线程**。命令收取和帧渲染在同一个 `poll()` 循环里，所以**没有任何锁**、
效果状态不会被并发改动 —— 这是 50 FPS 这个量级下最省心的结构。

```
ledd
├── led_proto.h      线协议（与 Kotlin 侧 LedProto.kt 一一对应）
├── ledd.c           main / poll 循环 / socket 服务 / 看门狗 / 信号处理
├── led_effects.c    12 个原语 render() + 后处理链（gamma / 抖动 / 限流）
├── ws2812b.c        P0 从 ws2812b_rk3576.c 抽出：lut_init / build_frame / spi_*
└── ledd_sim.c       --sim：把帧打成终端 ANSI 色块，Mac 上就能调效果
```

### 1.1 主循环

```c
#define TICK_NS     20000000L   /* 50 FPS —— 动画中 */
#define IDLE_NS   1000000000L   /* 1 Hz  —— 静态场景的保活刷新 */

static void ts_add(struct timespec *t, long ns) {
    t->tv_nsec += ns;
    while (t->tv_nsec >= 1000000000L) { t->tv_nsec -= 1000000000L; t->tv_sec++; }
}
static long ms_until(const struct timespec *t) {
    struct timespec n; clock_gettime(CLOCK_MONOTONIC, &n);
    return (t->tv_sec - n.tv_sec) * 1000L + (t->tv_nsec - n.tv_nsec) / 1000000L;
}

/* 绝对时刻调度：不用 sleep(20ms)，否则每帧都把处理耗时累积成漂移 */
struct timespec next;
clock_gettime(CLOCK_MONOTONIC, &next);

while (!g_stop) {
    long to = ms_until(&next);
    if (to > 0) {
        if (poll(pfds, nfds, (int)to) > 0) {
            service_sockets(&eng);              /* 只改状态，不出帧 */
            if (eng.dirty)                      /* 新命令立刻生效， */
                clock_gettime(CLOCK_MONOTONIC, &next);  /* 不等到下个 1 Hz 刻 */
        }
        watchdog_check(&eng);
        continue;
    }

    engine_tick(&eng, rgb, n_led);              /* 纯函数：状态 + 单调时间 → 像素 */
    postprocess(rgb, n_led, &eng);              /* 亮度 → gamma → 抖动 → 限流 */
    size_t len = build_frame(&scheme, rgb, n_led, txbuf);
    if (spi_send(fd, txbuf, len, scheme.hz) < 0)
        spi_backoff(&eng);                      /* 连续失败则降频重试并打日志 */

    long tick = engine_is_animated(&eng) ? TICK_NS : IDLE_NS;
    do { ts_add(&next, tick); } while (ms_until(&next) < 0);  /* 落后跳帧，不追赶 */
}
black_frame_and_exit(fd);                       /* SIGTERM / SIGINT 都走这里 */
```

三个刻意的选择：

- **落后跳帧不追赶**：一次卡顿（比如别的进程抢了 CPU）后不会补发一串帧造成动画抽搐。
- **静态场景降到 1 Hz**：`SOLID`/`OFF` 不需要 50 FPS。保留 1 Hz 而不是彻底停发，
  是为了让偶发的位错（静电、线长）在 1 秒内自愈 —— 每帧的前置 RESET 就是纠错点。
- **信号只置标志位**：`g_stop = 1`，黑帧在主循环外发。在 signal handler 里做 `ioctl` 不安全。

### 1.2 后处理链

顺序是有讲究的，写反了效果会明显变差：

```c
/* gamma 表：感知域 0..255 → PWM 占空 0..65280（= 255<<8，给抖动留 8 位小数） */
static uint16_t gamma16[256];
static void gamma_init(double g) {          /* g 建议 2.2~2.6，做成命令行参数现场调 */
    for (int i = 0; i < 256; i++)
        gamma16[i] = (uint16_t)(pow(i / 255.0, g) * 65280.0 + 0.5);
}

static uint16_t derr[MAX_LED * 3];          /* 时域抖动的残差累加器 */

static void postprocess(uint8_t *rgb, size_t n, struct engine *e)
{
    /* ① 亮度：场景亮度 × 全局上限，都在感知域做，所以「50% 亮度」看起来真是一半 */
    unsigned k = (unsigned)e->scene_brightness * e->global_brightness;   /* 0..65025 */
    for (size_t i = 0; i < n * 3; i++)
        rgb[i] = (uint8_t)((unsigned)rgb[i] * k / 65025u);

    /* ② gamma + 一阶 sigma-delta 时域抖动
     * WS2812B 的 PWM 是线性的，直接送感知值会「一半亮度看起来还是很亮」。
     * 但 gamma 之后低端量化很凶（感知 10 → 占空 0），极暗呼吸会一段段跳。
     * 把 16 位占空的低 8 位攒进 derr 摊到后续帧，50 FPS 下肉眼看不到闪，等效多 8 位分辨率。 */
    for (size_t i = 0; i < n * 3; i++) {
        uint32_t acc = (uint32_t)derr[i] + gamma16[rgb[i]];   /* ≤ 65280+255，不溢出 */
        rgb[i]  = (uint8_t)(acc >> 8);
        derr[i] = (uint16_t)(acc & 0xFF);
    }

    /* ③ 电流限幅：放 gamma 之后，因为电流正比于占空而不是感知值
     * 满白每颗 60 mA = 每通道 20 mA（../rk3576_ws2812b.md §5） */
    uint32_t sum = 0;
    for (size_t i = 0; i < n * 3; i++) sum += rgb[i];
    uint32_t mA = sum * 20u / 255u;
    if (e->budget_mA && mA > e->budget_mA) {
        for (size_t i = 0; i < n * 3; i++)
            rgb[i] = (uint8_t)((uint32_t)rgb[i] * e->budget_mA / mA);
    }
}
```

10 颗的默认 `budget_mA` 给 700（满白 600 mA 不触发限幅）。灯珠数上去以后这个值必须按
实际供电改小，否则拍照的白闪会把 5 V 轨拉垮 —— 电压跌下去板子可能直接复位。

> 后处理链还应该有**第四步：每像素输出上限**（防刺眼，与整条电流预算是两件不同的事）。
> 这一步是在 Demo 阶段补上的，完整实现见 [07 §3.5 ③](07-实现规格.md)。
> 另外**时域抖动只能在动画态开**，见 [04 §6 末尾的修正](04-Demo应用计划.md)。

### 1.3 看门狗与降级

| 事件 | ledd 的动作 | 理由 |
|---|---|---|
| 客户端 3 s 内无任何命令/`PING`（且 base 层是客户端设的） | 回落到 `BOOT_SCENE`（极暗暖白呼吸） | **不回落到黑帧**：暗呼吸 = "板子活着但 App 没在管我"，现场一眼能分清是 App 挂了还是板子挂了 |
| socket 断开 | 同上 | App 崩溃/被杀走这条 |
| `spi_send` 连续失败 3 次 | 降到 1 Hz 重试 + `ALOGE` | 别用 50 FPS 刷满日志 |
| `SIGTERM`/`SIGINT` | 发一帧全黑再退出 | 否则灯带保持最后一帧亮着 |
| 启动时 `open(spidev)` 失败 | 打印节点权限并退出（非 0） | 权限问题要立刻可见，不要静默降级 |
| 已有实例在跑 | 先 `connect()` 探活，活着就报错退出，死了才 `unlink()` 重绑 | 防止误踢正在工作的实例，也防止残留 sock 文件锁死启动 |

**socket 传输被 `LedTransport` 挡在 App 侧一层之下**（[03 §3](03-Android接入与验证.md)），
所以以后要换 Binder/AIDL，只改 `LedTransport` 和 `ledd.c` 的 socket 部分，
协议语义和上层代码不动。

---

## 2. 线协议

`SOCK_SEQPACKET`：**一次 `write()` = 一条消息**，内核保留边界，不需要长度前缀和拆包状态机。

> **Kotlin 侧的坑**：一定要直接对 `LocalSocket.getOutputStream()` 写整条 32 字节，
> **不要套 `BufferedOutputStream`** —— 它会把多条命令攒成一个包，对端一次 `recv()` 只能拿到
> 头 32 字节，其余静默丢失。

小端、不做字节序转换：两侧同机同架构（arm64 LE），这是刻意的简化。

### 2.1 命令表

```c
/* led_proto.h —— App 与 ledd 共用；Kotlin 侧 LedProto.kt 必须逐字段对齐 */
#define LED_MAGIC   0xA5
#define LED_VER     1
#define LED_MSG_SZ  32

enum led_cmd {
    LED_CMD_SCENE      = 1,  /* 设 base 层场景（常驻） */
    LED_CMD_OVERLAY    = 2,  /* 一次性动效，duration_ms 到期自动回落 base */
    LED_CMD_LEVEL      = 3,  /* 参数流：音量/进度，20~30 Hz，不要 ack */
    LED_CMD_FRAME      = 4,  /* 逐像素原始帧，payload = n_led*3 跟在头后面（逃生舱） */
    LED_CMD_BRIGHTNESS = 5,  /* 全局亮度上限：夜间压暗 / 用户关灯 */
    LED_CMD_OFF        = 6,  /* 立刻黑帧并清空两层 */
    LED_CMD_PING       = 7,  /* 心跳，看门狗靠它判活 */
    LED_CMD_QUERY      = 8,  /* 查版本/灯数/编码/当前效果 */
};

struct led_msg {          /* 偏移 · 定长 32 字节 */
    uint8_t  magic;       /*  0  LED_MAGIC，不匹配直接丢包 */
    uint8_t  ver;         /*  1  LED_VER */
    uint8_t  cmd;         /*  2  enum led_cmd */
    uint8_t  layer;       /*  3  0=base 1=overlay */
    uint16_t seq;         /*  4  客户端自增，ack 回带 */
    uint16_t flags;       /*  6  bit0=需要 ack */
    uint8_t  effect;      /*  8  enum led_fx，见 02 §1 */
    uint8_t  r, g, b;     /*  9  主色（sRGB / 感知域，gamma 由 daemon 做） */
    uint8_t  r2, g2, b2;  /* 12  副色：渐变终点 / 彗尾尾色 */
    uint8_t  brightness;  /* 15  本场景亮度 0..255，再乘全局上限 */
    uint16_t period_ms;   /* 16  动画周期 */
    uint16_t duration_ms; /* 18  0=常驻；>0 到期回落（overlay 必填） */
    uint8_t  repeat;      /* 20  闪/脉冲次数，0=无限 */
    uint8_t  level;       /* 21  参数流的值（LED_CMD_LEVEL 专用） */
    uint8_t  dir;         /* 22  0=正向 1=反向 */
    uint8_t  ease;        /* 23  0=线性 1=正弦 2=指数 */
    uint8_t  param;       /* 24  效果专用参数，逐效果含义见 02 §2 字段复用表 */
    uint8_t  pad[7];      /* 25  必须置 0，留扩展 */
};
_Static_assert(sizeof(struct led_msg) == LED_MSG_SZ, "线协议长度变了，Kotlin 侧要同步");

struct led_ack {          /* 定长 8 字节，只在 flags bit0 置位时回 */
    uint8_t  magic;       /* 0 */
    uint8_t  ver;         /* 1 */
    uint8_t  status;      /* 2  0=OK，其余见 LED_E_* */
    uint8_t  fx;          /* 3  当前 base 效果，调试用 */
    uint16_t seq;         /* 4  回带请求的 seq */
    uint16_t n_led;       /* 6  daemon 实际驱动的灯数 */
};
```

字段全部按偶数偏移排布，编译器不会插空洞；`_Static_assert` 兜住以后改字段忘了同步。

### 2.2 ack 策略

| 命令 | 要 ack 吗 | 原因 |
|---|---|---|
| `SCENE` / `OVERLAY` / `OFF` / `BRIGHTNESS` | 要 | 低频，且失败必须知道 |
| `QUERY` | 要 | 本来就是取数据 |
| `LEVEL` | **不要** | 25 Hz，ack 只会让 App 侧多一条要 drain 的流；丢一两帧音量无感 |
| `FRAME` | 可选 | 高频用法就别要 |
| `PING` | 要 | 顺便当连通性探测 |

App 侧写 `LEVEL` 用**非阻塞写，`EAGAIN` 直接丢**：音量是"当前值"语义，
排队补发一个 200 ms 前的音量没有意义，反而会让灯条看起来延迟。

### 2.3 ledcli 调试 CLI

**这个工具的价值不低于 daemon 本身** —— 有它就能在 App 还没接的时候把 12 个原语和全部配色
调定，也能在 App 跑着的时候临场改一个颜色看效果。

```bash
ledcli scene breathe --color 255,120,40 --period 4000 --bri 60
ledcli overlay flash  --color 255,255,255 --duration 150
ledcli overlay blink  --color 255,0,0 --repeat 3 --period 300
ledcli level 200
ledcli bri 40          # 全局亮度上限，夜间模式验证
ledcli off
ledcli query
```

同时接了 App 又用 `ledcli` 调，是**后到覆盖**（协议里同层 last-writer-wins）。
调参时先把 App 的 Coordinator 停掉，否则它下一次状态变化就把你的颜色盖回去了。

### 2.4 --sim 终端模拟器

Mac 上不接板子就能调效果，`ledd --sim --leds 10 --layout ring`：

```c
static int sim_send(const uint8_t *rgb, size_t n) {
    fputs("\r", stdout);
    for (size_t i = 0; i < n; i++)
        printf("\x1b[48;2;%u;%u;%um  \x1b[0m", rgb[i*3], rgb[i*3+1], rgb[i*3+2]);
    fflush(stdout);
    return 0;
}
```

> `--sim` 要打**后处理之前**（gamma 之前）的感知域值。终端本来就按 sRGB 解释颜色，
> 再喂 gamma 后的占空值会整体偏暗，看着像效果错了。
> 所以 sim 验证的是**动画逻辑**（相位、方向、时长、回落），不是颜色保真度 —— 颜色必须上真板定。

---

## 3. 权限与产品化

现在这块板是 `userdebug` + root + **SELinux Permissive**，
所以**开发期什么都不用改就能跑**。下面三条路径按"何时用"排：

### 路径 C：开发期（P0–P3，今天就能用）

```bash
zig cc -target aarch64-linux-musl -static -O2 -o ledd ledd.c ledd_sim.c led_effects.c ws2812b.c -lm
adb root && adb push ledd ledcli /data/local/tmp/ && adb shell chmod 755 /data/local/tmp/led{d,cli}
adb shell /data/local/tmp/ledd --dev /dev/spidev1.0 --leds 10 --enc n8 \
          --sock /data/local/tmp/ledd.sock --sock-mode 0666 &
```

App 侧用 `LocalSocketAddress("/data/local/tmp/ledd.sock", Namespace.FILESYSTEM)`。
`untrusted_app` 能连上，靠的是 0666 的 DAC + **Permissive 没拦 MAC**。
**这条路不能上产品**（Enforcing 后必然断），但它让 P0–P3 完全不阻塞。

### 路径 A：产品化（推荐）—— daemon 进 system 分区，App 做平台签名 priv-app

两边都在 system 侧，绕开 Treble 对 `vendor domain ↔ app` 的 `neverallow`。

`Android.bp`：

```
cc_binary {
    name: "ledd",
    srcs: ["ledd.c", "led_effects.c", "ws2812b.c"],
    shared_libs: ["liblog", "libcutils"],   // libcutils: android_get_control_socket()
    init_rc: ["ledd.rc"],
    cflags: ["-Wall", "-Werror"],
}
```

`ledd.rc`：

```
service ledd /system/bin/ledd --dev /dev/spidev1.0 --leds 10 --enc n8
    class main
    user system
    group system
    socket ledd seqpacket 0660 system system
    oneshot false
    onrestart write /sys/...    # 不需要
```

socket 由 init 创建并把 fd 传进来，daemon 里用
`int fd = android_get_control_socket("ledd");` 拿到（不要自己 `bind`）。

sepolicy（`BOARD_VENDOR_SEPOLICY_DIRS` 或 device sepolicy 目录）：

```
# ---- ledd.te ----
type ledd, domain;
type ledd_exec, exec_type, file_type, system_file_type;
type ledd_socket, file_type;
init_daemon_domain(ledd)
allow ledd spidev_device:chr_file rw_file_perms;

# ---- device.te（AOSP 没有 spidev_device 这个 type，要自己声明）----
type spidev_device, dev_type;

# ---- file_contexts ----
/system/bin/ledd            u:object_r:ledd_exec:s0
/dev/socket/ledd            u:object_r:ledd_socket:s0
/dev/spidev[0-9]+\.[0-9]+   u:object_r:spidev_device:s0

# ---- 客户端（你的 App 的自有 domain，下面用 my_app 代指）----
allow my_app ledd_socket:sock_file write;
allow my_app ledd:unix_stream_socket connectto;
```

> **两个容易卡住的点**
>
> 1. **`SOCK_SEQPACKET` 在 SELinux 里归 `unix_stream_socket` 类**，不是
>    `unix_dgram_socket`、也没有独立的 seqpacket 类（内核
>    `socket_type_to_security_class()` 把 `SOCK_STREAM` 和 `SOCK_SEQPACKET`
>    一起映射到 `SECCLASS_UNIX_STREAM_SOCKET`）。写成 dgram 会一直 denied 却看不出为什么。
> 2. **App 必须不是 `untrusted_app`** —— 平台签名 + `priv-app` + 自己的 `seapp_contexts`
>    条目给它一个独立 domain。给 `untrusted_app` 开这个权限等于任何装上来的 App 都能操灯。

**现在就把策略需求收齐**：Permissive 下 AVC denial 仍然照常记录，所以在 P1–P3 跑通之后、
切 Enforcing 之前，先跑一遍全部场景再收集：

```bash
adb shell dmesg | grep 'avc: *denied' > avc.txt
# 有 audit2allow 的话直接生成候选规则；没有就按 avc.txt 里的 scontext/tcontext/class/perm 手写
```

### 路径 B：daemon 进 vendor 分区

`/vendor/bin/ledd` 在分区语义上更"对"（板级外设归 vendor），但 Treble 对
vendor domain 和 app domain 之间的直接 IPC 有 `neverallow` 约束。
要走这条又要过 CTS/GMS 认证，正规做法是 **vendor AIDL HAL + system 侧 service + 自定义权限**,
工作量比路径 A 大一个量级。**自研整机、不追 GMS 认证的话没必要。**

---

## 4. P0 重构清单（改现有代码）

现有 `ws2812b_rk3576.c` 已经把最难的部分（编码表、帧结构、BAUDR 落点）做对了，
P0 只是把它拆成可复用的库，**不改任何时序参数**：

| 现在 | 改成 |
|---|---|
| `lut` 是文件级 `static uint8_t lut[256][8]` | 放进 `struct ws2812b_ctx`，支持多实例 |
| `build_frame()` 内嵌 G→R→B 换序 | 保留原样（通道序是器件属性，不该让调用方管） |
| `main()` 里 open/setup/send 一条龙 | 拆 `ws2812b_open(dev, scheme) → ctx` / `ws2812b_show(ctx, rgb, n)` |
| 颜色来自 argv | 收 `const uint8_t *rgb`，长度 `n*3` |
| 每次调用都 `lut_init` | 只在 `open` 时建一次 |

回归验收：`ws2812b_rk3576 /dev/spidev1.0 10 n8 pat` 显示必须和今天**逐颗一致**
（1 红 2 绿 3 蓝 4 白、5–10 灭），`enc_test` 50 项断言全通过。
