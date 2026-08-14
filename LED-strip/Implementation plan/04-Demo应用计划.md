# 04 · Demo 应用计划

**目标**：一个 Android Demo App，界面上开关灯带 + 选三种灯效（跑马灯 / 呼吸灯 / 常亮灯）。

**定位**：这不是一次性玩具，而是 [README.md](README.md) 里 **P0 + P1 + P2 的垂直切片** ——
daemon、线协议、Kotlin SDK 全部按最终形态写，只是效果先做 4 个（OFF/常亮/呼吸/跑马）、
场景编排层（`LedSceneCoordinator` / `AppLedState`）整个不做。后面接真实场景时，
新增效果和接状态流都是**叠加**，不是重写。

---

## 1. 已确认的环境事实（2026-08-05 实测）

| 项 | 值 | 对 Demo 的影响 |
|---|---|---|
| 设备 | `rk3576_mtb761`，网络 adb `192.168.0.107:5555` | 通 |
| 系统 | Android 14 / API **34** / `userdebug` | `compileSdk 35` + `targetSdk 34`（[05 §5](05-工程结构与任务分解.md) 说明为什么不是 36） |
| SELinux | **Permissive** | Demo 阶段零权限工作量 |
| `/dev/spidev1.0` | `crw------- root root`，标签 `u:object_r:device:s0` | 只有 root 能开 → **必须走 daemon** |
| `/data/local/tmp` | `drwxrwx--x shell shell`（0771） | 可推二进制；但 **之前推的二进制已不在**，需重推 |
| `spidev bufsiz` | 4096 | 10 颗 n8 整帧 702 B，远够 |
| 灯带 | **直条 10 颗** | `--layout strip`；跑马灯走到末端会重新出现 |
| 主机 JDK | 17 / 21 可用 | AGP 够用（`signapk.jar` 要 JDK 8，本次用不上） |
| 主机 SDK | `platforms/android-36.1`、`build-tools 37.0.0` | 够用；无 `cmdline-tools`，不用装 |
| 主机 zig | 0.16.0 | 交叉编译 daemon 用 |

**基线已复验并人工确认**（2026-08-05）：重新编译推送 `ws2812b_rk3576` 跑 `pat`，
整帧 702 字节、编码校验 `0x00→C0…` / `0xFF→F8…` 正常，
灯带显示 **1红 2绿 3蓝 4白、5–10 灭** ✅。

---

## 2. 两个决定：不用签名，用抽象命名空间 socket

### 2.1 平台签名：用 —— 但比想的简单

> ⚠ **本节原来写的是「Demo 不需要平台签名」，2026-08-06 已被负责人推翻。**
> 完整理由与实测依据见 [08 §2](08-决策登记.md)。

技术上 Demo 确实**不需要**它：App 不碰 `/dev/spidev1.0`（碰不到，`crw------- root root`），
只连抽象命名空间 socket（不受任何权限管辖），SELinux 又是 Permissive。
负责人要求用，理由是前瞻性 —— 以后做成预装 priv-app 时管线已在位。

**关键发现：`rockchip.jks` 与 `platform.pk8`/`platform.x509.pem` 是同一把钥匙**
（SHA-256 指纹已核对一致）。所以不用 `signapk.jar`、不用切 JDK 8、不用 openssl 转格式：
Gradle `signingConfig` 直接指向 `rockchip.jks`（别名 `key0`，口令 `123456`），
debug/release 都签，`./gradlew installDebug` 出来就是平台签名 APK。

配置见 [demo_app/app/build.gradle.kts](../demo_app/app/build.gradle.kts)。

### 2.2 socket 用抽象命名空间（`ABSTRACT`），不用文件路径

抽象命名空间的 unix socket 没有文件系统路径（`sun_path[0] = '\0'`），
**完全绕开目录权限**。三个好处，对 Demo 都是直接省事：

| | 文件路径 socket（`/data/local/tmp/ledd.sock`） | **抽象命名空间（选这个）** |
|---|---|---|
| App 能不能连 | 要 App 能穿过 `/data/local/tmp`（0771，靠 `o=x` 勉强可以） | 无关，直接连 |
| 进程死后残留 | 留下 sock 文件，下次启动要判断该不该 `unlink` | **自动消失**，无残留 |
| 单实例互斥 | 要自己写探活逻辑 | `bind()` 直接 `EADDRINUSE`，天然互斥 |

C 侧：

```c
struct sockaddr_un a; memset(&a, 0, sizeof a);
a.sun_family = AF_UNIX;
a.sun_path[0] = '\0';                                  /* 抽象命名空间标志 */
memcpy(a.sun_path + 1, name, strlen(name));
socklen_t len = offsetof(struct sockaddr_un, sun_path) + 1 + strlen(name);
bind(fd, (struct sockaddr *)&a, len);
```

Kotlin 侧：`LocalSocketAddress("ledd", LocalSocketAddress.Namespace.ABSTRACT)`。

> **产品化时要换回 `/dev/socket/ledd`（`Namespace.RESERVED`）** —— 抽象命名空间没有 DAC，
> 任何进程都能连也能抢着 bind，Enforcing 下只能靠 SELinux 兜。Demo 阶段无所谓，
> 产品阶段不行。传输层被 `LedTransport` 包着，换的时候只改一个构造参数。

---

## 3. 分步计划

| 步 | 内容 | 产出 | 估时 |
|---|---|---|---|
| **D0** | 基线确认 | ✅ 已完成：二进制重推、`pat` 跑通、灯带显示人工确认 | 已做 |
| **D1** | 驱动库化（= 计划里的 P0） | `ws2812b.c/h`，现有 CLI 改为调用它 | 0.5 d |
| **D2** | `ledd`-lite（= P1 子集） | daemon + 完整协议 + 4 个效果 + `ledcli` + `--sim` + 主机自检 | 1 d |
| **D3** | Demo App | Compose 工程 + `led/` SDK 包 + 4 按钮界面 | 1 d |
| **D4** | 联调定色 | 三个效果的周期/尾长/gamma/亮度现场调定 | 0.5 d |

合计 **3 天**，其中 D1/D2 的产出 100% 是产品代码。

### D1 · 驱动库化

把已验证的 `ws2812b_rk3576.c` 拆成库，**时序参数一个不改**：

```c
ws2812b_ctx *ws2812b_open(const char *dev, const char *enc, size_t max_led);
int          ws2812b_show(ws2812b_ctx *c, const uint8_t *rgb, size_t n_led);
void         ws2812b_close(ws2812b_ctx *c);
```

`lut` 从文件级 `static` 挪进 ctx，`open` 时建一次。
**回归**：`ws2812b_rk3576 /dev/spidev1.0 10 n8 pat` 逐颗与 D0 一致 + `enc_test` 50 项全过。

### D2 · ledd-lite

**协议按 [07 §2.1](07-实现规格.md) 完整实现，一个字段都不裁** ——
32 字节定长，后面加效果不用改协议、不用改 App 传输层。
（07 是协议的权威版本：比 01 多了 `QUERY` 的 32 字节 `led_info` 应答和 `LED_E_*` 错误码。）

效果只做 4 个（引擎结构照 [02 §1](02-灯效与场景映射.md)，剩下 8 个是往表里加行）：

| Demo 选项 | 原语 | 参数 |
|---|---|---|
| 关 | `OFF` | — |
| 常亮灯 | `SOLID` | 暖白；每像素上限由 daemon 统一压（不在主题里另设） |
| 呼吸灯 | `BREATHE` | period 3000，下限 20 |
| 跑马灯 | `COMET` | period 1200，尾长 4，`strip` 布局 |

> **跑马灯的两种理解**：`COMET` 是带渐隐尾巴的（好看），`param=1` 就退化成经典的
> 硬边跑马灯（一个亮点在跑）。D4 联调时你看哪个更像你要的。

后处理链完整实现（gamma + 时域抖动 + 电流限幅）—— **呼吸灯好不好看全靠这个**。
`--gamma` 做成命令行参数，D4 现场扫 2.2 / 2.4 / 2.6。

同时做 `ledcli`（[07 §3.7](07-实现规格.md)）和 `--sim`（Mac 上先把动画调对再上板）。

### D3 · Demo App

工程位置 **`LED strip/demo_app/`** ✅（和 C 代码放一起，这个项目的东西不散开）。
包名 **`com.lzmh.ledsdemo`**。完整文件清单与代码骨架见
[05 §3](05-工程结构与任务分解.md) 和 [07 §4](07-实现规格.md)。

界面（够用就好，不做设计）：

```
┌────────────────────────────────┐
│  灯带           [ ●━━ ]  开/关  │   ← Switch
├────────────────────────────────┤
│  ○ 常亮灯                       │
│  ● 呼吸灯                       │   ← RadioButton 三选一
│  ○ 跑马灯                       │
├────────────────────────────────┤
│  亮度  ━━━━━━━━●━  255         │   ← Slider → CMD_BRIGHTNESS（全局调光）
├────────────────────────────────┤
│  ledd: 已连接 ●  (10 颗 / n8)   │   ← 必须有！见下
└────────────────────────────────┘
```

**连接状态指示器不是装饰，是必需的。** daemon 没起来的时候，App 所有操作都会静默丢弃
（[03 §3.1](03-Android接入与验证.md) 的降级设计），界面上没提示的话你会以为是灯效写错了。
状态来自连接本身 + 连上后立刻发的 `LED_CMD_QUERY`，应答是 32 字节的 `led_info`
（[07 §2.1](07-实现规格.md)），里面带灯数、编码、布局。

**Demo 与产品 App 的唯一结构差异**：不做 `LedSceneCoordinator` / `AppLedState` / `resolveBase()`。
那三个是给"灯效跟随场景自动切换"用的；Demo 是用户手选，直接
`LedController.apply(scene)`。也不引 Hilt —— 一个 `object` 单例够了。

技术选型：Compose、`minSdk 26`、`targetSdk 34`、`compileSdk 35`（版本组合的理由见 [05 §4](05-工程结构与任务分解.md)）。
**App 侧零 JNI、零 native 代码** —— 这是走 daemon 架构换来的。

### D4 · 联调定色

我给 `ledcli` 命令，你看灯反馈，定完抄进 `LedTheme`。要定的四组值：

1. 常亮的暖白到底是什么值（`#FFFFFF` 在 WS2812B 上会偏绿偏冷，通常要 `#FF9640` 那种夸张值）
2. 呼吸的 period 和下限（3000/20 是起点）
3. 跑马灯的 period 和尾长（1200/4 是起点；要不要退化成硬边）
4. `--gamma` 取值

---

## 4. 运行方式（Demo 的实际操作）

**每次板子重启后要做两件事**（userdebug 板上不改镜像没法自启动，产品阶段由 P4 的 `init.rc` 解决）：

```bash
adb -s 192.168.0.107:5555 root
```

```bash
adb -s 192.168.0.107:5555 shell "setsid /data/local/tmp/ledd --abstract ledd --dev /dev/spidev1.0 --leds 10 --enc n8 --layout strip </dev/null >/data/local/tmp/ledd.log 2>&1 &"
```

`setsid` + 重定向是为了让 daemon **活过 adb 连接断开**；不加的话 shell 一退它就被带走。
D2 会附一个 `run_demo.sh` 把「推二进制 + 起 daemon + 装 APK」串成一条命令。

---

## 5. 需要你定的 3 件事

1. **包名**：`com.lzmh.ledsdemo`？还是你有命名规范。
2. ~~灯带 5V 供电~~ ✅ **供电够**（2026-08-05）。但亮度另有约束：
   **以 `pat` 图案最亮像素为上限** = 每像素 `sum(r+g+b) ≤ 255`
   （`--pixel-cap 255`，见 [07 §3.5 ③](07-实现规格.md)）。满白会被压到约 `85,85,85`。
3. ~~工程位置~~ ✅ 定为 `LED strip/demo_app/`。

---

## 6. 风险与已知坑

| 项 | 说明 | 处置 |
|---|---|---|
| **`/data/local/tmp` 会被清** | 之前推的 `ws2812b_rk3576` 已经不在了（重刷或清数据） | `run_demo.sh` 每次重推，不假设二进制在 |
| **重启后 daemon 不自启** | userdebug 板无法免镜像修改地自启动 | Demo 接受手动起；产品靠 P4 `init.rc` |
| 常亮白色刺眼 | 裸灯珠满白 10 颗朝人很难受 | ✅ `--pixel-cap 255`（= `pat` 最亮像素）统一压；顺带把整条最大电流从 600 mA 降到 200 mA |
| SELinux 现在是 Permissive | 转 Enforcing 后 App 连 socket 会被拦 | Demo 不管；产品前按 [01 §3](01-daemon-与协议.md) 收 AVC |
| `/dev/spidev*` 标签是通用 `device` 类型 | 不是独立的 `spidev_device`，写策略会过宽 | P4 要在 device sepolicy 里新增 type + `file_contexts` |
| 抽象命名空间无访问控制 | 任何进程都能连、能抢 bind | Demo 可接受；产品换 `/dev/socket/ledd` |

### 一个对 [01 §1.2](01-daemon-与协议.md) 的修正

**时域抖动必须只在动画态开启。** 静态场景（`SOLID`/`OFF`）主循环降到 1 Hz，
而 sigma-delta 抖动依赖连续帧摊平残差 —— 1 Hz 下残差每秒才翻一次，
会变成**肉眼可见的 1 Hz 闪烁**，比不抖动更糟。

```c
if (engine_is_animated(e))  dither(rgb, n);      /* 50 FPS，抖动有效 */
else                        round_nearest(rgb, n), memset(derr, 0, sizeof derr);
```

静态色差 1/255 是看不出来的（抖动本来是为了消除**渐变过程**的断层，比如呼吸灯的低端），
所以静态态直接四舍五入、并清空残差累加器避免下次进动画时带着旧偏移。
