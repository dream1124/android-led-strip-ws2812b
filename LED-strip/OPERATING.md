# 操作手册 —— 日常怎么用这套灯带

> **这份文档只管「怎么用」**：怎么把灯带点起来、App 怎么操作、哪些现象是正常的、出问题查什么。
>
> **不管「怎么改」和「为什么这么实现」** —— 那些的正本在别处，本文最后一节有指针。
> 本文与仓库里的脚本/规格冲突时，**一律以脚本和规格为准**，并回来改本文。

适用对象：RK3576 开发板（`rk3576_mtb761` / Android 14 userdebug）+ 10 颗 WS2812B 灯带，
经 `/dev/spidev1.0` 直驱。控制端是 Mac。

---

## 零、先决条件（第一次用时确认一遍）

| 项 | 怎么确认 |
|---|---|
| Mac 上有 `adb` | `adb version` |
| Mac 上有 `zig`（交叉编译 daemon 用） | `zig version`；没有就 `brew install zig` |
| 板子和 Mac 在同一网段、能 adb 连上 | 见下面第一步 |
| 板子地址 | **只在 `scripts/env.sh` 里**（`$DEV`）。换了地址只改这一处，别改别的文件 |

⚠ 所有命令都在 **Mac 上**跑，不是在板子里 —— 脚本自己会通过 adb 去操作板子。
项目根路径带空格，**命令里的引号不能省**。

---

## 一、从零到能控制灯带（三步）

### ① 体检（纯只读，不改板子上任何东西）

```bash
cd "/Users/boyunhao/androidProjects/LED strip" && bash scripts/preflight.sh
```

打六行 `k=v` 加若干 `info_*`。**先看这三个**：

| 看到 | 含义 | 处置 |
|---|---|---|
| `adb_ok=0` | 连不上板子 | 见下面「排错」第 1 条。**别花时间排查网络**，多半是板子没开机或掉线 |
| `stamp_lost=1` | **板子被整机刷过**，`/data/local/tmp` 空了 | 正常，不是故障。走第 ② 步的**完整版**（连 App 一起重装） |
| `clock_skew_ok=0` | 板机时差 > 5 分钟 | **必须先对时**。时钟错了会让夜间规则（22:00–07:00）在白天把整条灯带静默压暗到 20，而且没人会怀疑到时钟头上 |

其余三个：`spidev_present=1`（SPI 节点在）、`old_pkg=0`（板上没有 2026-08-05 那个旧原型）、
`rebooted_since_stamp=1`（只是重启过，`/data` 没被清）都是正常值。

### ② 起 daemon

**App 已经装着**（普通重启之后就是这种）：

```bash
cd "/Users/boyunhao/androidProjects/LED strip" && SKIP_APP=1 bash scripts/run_demo.sh
```

**板子被刷过 / App 没装 / 改过 App 代码**（去掉 `SKIP_APP=1`，多一次 Gradle 安装，慢几分钟）：

```bash
cd "/Users/boyunhao/androidProjects/LED strip" && bash scripts/run_demo.sh
```

脚本会：交叉编译 → 推二进制上板 → 杀掉旧实例 → `setsid` 起 daemon（`--gamma 2.6`）→
跑一次 `ledcli query` 确认。**看到这一行就是成功了**：

```
ledd v1  10 颗  n8 @6.600000MHz  layout=strip  fps=50  bri=255  budget=700mA  fx=BREATHE(base)
```

这时灯带会进入 **BOOT 暗呼吸**（暖白、3 秒一个周期）—— 那是「板子活着，但还没有 App 在管它」。

### ③ 打开 App

板子屏幕上打开 **LED Demo**（包名 `com.lzmh.ledsdemo`）。也可以用命令拉起：

```bash
cd "/Users/boyunhao/androidProjects/LED strip" && source scripts/env.sh && adb -s "$DEV" shell am start -n com.lzmh.ledsdemo/.MainActivity
```

连接指示会**自动**从「未连接」变成「已连接 · 10 颗 · n8」，**不需要重开 App**。

⚠ **App 起来不会主动接管灯带** —— 界面开关默认是关的，灯带还是 BOOT 暗呼吸。
**把开关拨开**，才会变成你选中的效果。

---

## 二、板子重启之后要做什么

**进程一定死，二进制不一定没了**，这两件事处置不一样：

| 发生什么 | daemon 进程 | `/data/local/tmp/ledd` | App | 要做什么 |
|---|---|---|---|---|
| **普通重启** | ❌ 死 | ✅ 还在 | ✅ 还在 | `SKIP_APP=1 bash scripts/run_demo.sh` |
| **整机固件升级**（userdata 一并清） | ❌ 死 | ❌ 没了 | ❌ 没了 | `bash scripts/run_demo.sh`（完整版） |

判断是哪一种就看 `preflight.sh` 的 **`stamp_lost`**：`0` = 只是重启，`1` = 被刷过。

**为什么留不住**：daemon 没有开机自启 —— 没有 `init.rc` 条目，二进制也不在 `/system` 分区，
全靠 `run_demo.sh` 手工拉起。这是 Demo 阶段有意没做的，属于「往产品走还缺什么」那张单子。

---

## 三、App 怎么用

界面五件东西：

| 控件 | 作用 |
|---|---|
| **开关** | 开 = 把当前选中的效果推给灯带；关 = 发 `CMD_OFF`，灯带真的熄灭（不是把亮度调到 0） |
| **三选一** | 常亮灯 / 呼吸灯 / 跑马灯，切换即时生效 |
| **亮度滑块** | **总调光器**（全局亮度上限）。效果本身的亮度由主题固定，所以切效果不会把你调好的亮度冲掉 |
| **夜间模式开关** | 一拨就压暗到 20。这是自动时间规则的手动代理 —— 22:00–07:00 会自动压暗，开关让你随时能演示这件事 |
| **连接指示** | 「未连接」/「已连接 · 10 颗 · n8」。daemon 一起来就自动变，不用重开 App |

三个效果的参数（2026-08-12 在真板上定案，不是起点值）：

| 效果 | 颜色 | 参数 |
|---|---|---|
| 常亮灯 SOLID | `#FFB060` | 满亮 |
| 呼吸灯 BREATHE | `#FFB060` | 周期 4000 ms，谷值下限 60，满亮 |
| 跑马灯 MARQUEE | `#00D0FF`（背景黑） | 周期 1200 ms，尾长 4，亮度 200 |

---

## 四、不开 App，直接用命令行控制

daemon 起着的时候，`ledcli` 在板上，可以直接发命令。**调参时先把 App 关掉** ——
同一层后到的命令覆盖先到的，daemon 不做仲裁，App 下一次状态变化会把你的颜色盖回去。

```bash
cd "/Users/boyunhao/androidProjects/LED strip" && source scripts/env.sh && adb -s "$DEV" shell /data/local/tmp/ledcli query
```

常用子命令（都接在 `adb -s "$DEV" shell /data/local/tmp/ledcli` 后面）：

| 命令 | 作用 |
|---|---|
| `query` | 打一行状态：灯珠数 / 编码 / 频率 / 布局 / 帧率 / 全局亮度 / 电流预算 / 当前效果 |
| `scene solid --color 255,176,96` | 常亮（`--bri` 不写默认 255） |
| `scene breathe --color 255,176,96 --period 4000 --param 60` | 呼吸，`--param` 是谷值下限 |
| `scene comet --color 0,208,255 --period 1200 --param 4` | 跑马，`--param` 是尾长（`1` = 硬边跑马灯，无尾巴） |
| `bri 40` | 只改全局亮度上限 |
| `off` | 熄灭 |

⚠ **`ledcli` 发完就退出，而看门狗 3 秒不收到命令就把灯带收回 BOOT 暗呼吸。**
所以手工发一条 `scene` 之后灯带只亮 3 秒是**正常的** —— 要停住就得有人持续喂狗
（App 连着的时候会周期性发 PING，所以用 App 不会有这个问题）。

---

## 五、这些是正常的，别当故障

| 现象 | 为什么 |
|---|---|
| daemon 一起来，灯带就在**暗暖白呼吸** | BOOT 场景。含义是「板子活着，但没有 App 在管」。现场一眼能分清是 App 挂了还是板子挂了 |
| App 被杀掉 / 退到后台太久，**3 秒内**灯带回落暗呼吸 | 看门狗。它量的是「App 还在不在」 |
| 手工 `ledcli scene …` 之后只亮 3 秒 | 同上，没人喂狗 |
| **切换效果时闪一下** | 已由负责人判定为正常，**不修**。要重开这件事得有新的决定，别自己去查 |
| 常亮白**看着比 `pat` 图案第 4 颗那颗白暗**（约 1/3） | 每像素上限在工作：满白 `255,255,255` 被压到约 `85,85,85`。这是要求，不是 bug |
| 低亮度段（尤其 BOOT 暗呼吸）**有台阶感** | 低端刻意不做时域抖动 —— 抖动在那个亮度只有 2 Hz，人眼看到的是闪烁，比台阶难受得多。台阶是慢变化，是选出来的代价 |
| 22:00–07:00 整条自动变暗 | 夜间规则，压到 20。白天也这样就去查板子时钟（`clock_skew_ok`） |
| `FAST=1 bash scripts/check.sh` 里 **S15 是红的** | 挂机判据要求「采样和当前是同一次开机」，板子重启过就必然红。**不是回归**，要绿只能重挂 30+ 分钟，日常不必管 |

---

## 六、排错

### 1. `adb_ok=0` / 连不上板子

```bash
cd "/Users/boyunhao/androidProjects/LED strip" && source scripts/env.sh && adb connect "$DEV" && adb devices -l
```

- 期望看到 `product:rk3576_mtb761`。
- **刚刷完机的板子连不上是预期的** —— 网络 adb 授权被清了，要拿 USB 线接一次、在板子上点「允许调试」、再 `adb tcpip 5555`。
- IP 变了：只改 `scripts/env.sh` 的 `$DEV`。

### 2. App 一直显示「未连接」

九成是 **daemon 没在跑**。确认：

```bash
cd "/Users/boyunhao/androidProjects/LED strip" && source scripts/env.sh && adb -s "$DEV" shell pidof ledd
```

没输出就是没跑 → 回到第一节第 ② 步。

### 3. daemon 起不来

`run_demo.sh` 失败时会自己把日志打出来。也可以手工看：

```bash
cd "/Users/boyunhao/androidProjects/LED strip" && source scripts/env.sh && adb -s "$DEV" shell cat /data/local/tmp/ledd.log
```

常见两种：

- **`EADDRINUSE`** —— 已经有一个实例在跑（socket 名被占）。`run_demo.sh` 会先 `pkill`，
  正常不该撞上；真撞上就手工 `adb -s "$DEV" shell pkill -f /data/local/tmp/ledd` 再跑一次。
- **打不开 spidev / 权限** —— 检查 `preflight.sh` 的 `spidev_present`，以及脚本有没有 `adb root` 成功。

### 4. 灯带整条比预期暗

按这个顺序查：夜间开关是不是拨着 → 板子现在几点（22:00–07:00 会自动压）→
`preflight.sh` 的 `clock_skew_ok` → 亮度滑块位置。

### 5. 呼吸灯的波谷是纯黑，不是微光

`param × bri / 255` 掉到闸门（γ=2.6 下是 24）以下了。低端不抖动之后**波谷要么亮要么全黑，没有中间态**。
定案值 `param=60 / bri=255` 远高于闸门；**把 `param` 调到 40 以下、或把 `bri` 压到 170 以下就会掉下去**。

### 6. 想确认「整套东西还是好的」

```bash
cd "/Users/boyunhao/androidProjects/LED strip" && FAST=1 bash scripts/check.sh
```

约 2.5 秒打全表。S9/S10/S11 在 `FAST=1` 下跳过（要 Gradle），
**S12/S13/S14 永远跳过**（有副作用、要人到场，点名才跑 —— 别为了核一个数去点名跑它们）。

---

## 七、要改东西，改哪里（落点只有一处，别改第二处）

| 改什么 | 落点 |
|---|---|
| 板子地址 | `scripts/env.sh` 的 `$DEV` |
| SPI 节点 | `scripts/env.sh` 的 `$SPIDEV` |
| 三个效果的颜色 / 周期 / 尾长 / 谷值下限 | `demo_app/.../led/LedTheme.kt`（带 `// 定案 20…` 的那几行） |
| **gamma** | `scripts/run_demo.sh` 的 daemon 启动行 `--gamma`。**不在 `LedTheme.kt`** —— 32 字节协议里根本没有这个字段 |
| 夜间规则的时段与亮度 | `LedTheme.kt` 的 `NIGHT_BRI` / `NIGHT_START` / `NIGHT_END` |
| 每像素亮度上限 | daemon 的 `--pixel-cap`（默认 255）。**别在 App 侧另设一套**，两处都限很难对账 |
| 灯珠数 | `run_demo.sh` 启动行的 `--leds`。⚠ 改了要重算 `--budget`（60 颗 1.2 A、151 颗 3 A） |

⚠⚠ **改 gamma 必须同时改 BOOT 亮度。** 现值 `--gamma 2.6` 与 BOOT 的 `brightness 87` 是绑死的：
同样是 87，γ=2.4 已经会重新打开低端抖动、γ=2.2 更早。**把 gamma 调回 2.4 或更低，就必须把 87 也降回去**，
否则开机呼吸会重新出现低端闪烁。理由在 `Implementation plan/07-实现规格.md` §3.3。

---

## 八、别做这几件事

- **别在仓库根 `adb install app-debug.apk`** —— 那是 2026-08-05 的旧原型（包名 `com.lzmh.leddemo`，
  比真产物少一个 s，且用同一把平台密钥签），已挪进 `archive/`。
  **别靠签名区分两者，唯一可靠的是包名。**
- **别顺手跑 `bash scripts/check.sh S12` / `S13` / `S14`** —— 它们有副作用（S13 第一条命令是 `adb reboot`），
  而且要人在灯带跟前。要核某个数就直接跑对应的那几条 `grep`。
- **别手工把仓库里的 `ws2812b_rk3576` 推上板当基线** —— 每次都要现编（`build_ledd.sh` 会做）。
- **别改 `demo_app/gradle.properties` 的 JDK 钉子**，不动 AGP/Gradle/Kotlin 版本。
- **别在 App 侧再加一套亮度上限**。

---

## 九、想再深入，去哪读

| 想知道 | 读哪里 |
|---|---|
| 做到哪了、每一步是怎么验的 | `Implementation plan/09-进度账本.md`（唯一权威） |
| 接着开发 App 从哪起步 | `Implementation plan/06-交接说明.md`（§6 是验收标准） |
| 线协议 / 效果数学 / 后处理链 / App 各文件的规格 | `Implementation plan/07-实现规格.md` |
| 为什么是这么实现的、哪些推断被实测推翻 | `DECISIONS.md` |
| 硬件侧：SPI 编码推导、时序、接线、板级排错 | `rk3576_ws2812b.md`、`rk3576_research.md`、`WS2812B_SPI.md` |
| 项目整体进度与下一步 | `STATUS.md` |
