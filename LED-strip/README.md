# RK3576 + Android 14 用 SPI 直驱 WS2812B

**状态：已点亮验证。** 板 `rk3576_mtb761`（RK3576 / Android 14 userdebug / 内核 6.1.141）
经 `/dev/spidev1.0` 驱动 10 颗 WS2812B 灯带，颜色与通道映射全部正确。

---

## 30 秒上手

```bash
adb root
cd ws2812b_spi
zig cc -target aarch64-linux-musl -static -O2 -o ws2812b_rk3576 ws2812b_rk3576.c
adb push ws2812b_rk3576 /data/local/tmp/ && adb shell chmod 755 /data/local/tmp/ws2812b_rk3576

# 诊断图案: 1红 2绿 3蓝 4白, 其余灭
adb shell /data/local/tmp/ws2812b_rk3576 /dev/spidev1.0 10 n8 pat
# 整条同色 (R G B)
adb shell /data/local/tmp/ws2812b_rk3576 /dev/spidev1.0 10 n8 32 0 0
# 全灭
adb shell /data/local/tmp/ws2812b_rk3576 /dev/spidev1.0 10 n8 0 0 0
```

没有 zig 就 `brew install zig`（约 1.8 GB，含 llvm 依赖）。
zig 自带 `linux/spi/spidev.h`，不需要 Android NDK。

---

## 定版配置

| 项 | 值 |
|---|---|
| 设备节点 | `/dev/spidev1.0`（SPI1，MOSI = **GPIO3_C6** = gpio-118，**1.8V IO**） |
| 编码 | **n8**：LED 位 `0`→`0xC0`，位 `1`→`0xF8` |
| 请求速率 | `speed_hz = 6600000` → BAUDR 30 → **实际 6.600000 MHz** |
| SPI 参数 | Mode 0，MSB first，8 bits/word |
| 每像素 | 24 字节，通道顺序 **G→R→B** |
| 帧结构 | `[前置RESET 231B][像素数据][后置RESET 231B]` ← **前置不可省** |
| 10 颗整帧 | 702 字节（spidev bufsiz 上限 4096） |

三种编码实测都能工作，**三个都双规兼容**（经典 ∩ V5）：

| 编码 | 请求 `speed_hz` | SCLK | T0H | 经典∩V5 余量 | 字节/像素 | 4096 缓冲下上限 |
|---|---|---|---|---|---|---|
| **n8** ★余量最大 | 6600000 | 6.600000 MHz | 303.0 ns | **53.0 ns** | 24 | 151 颗 |
| **n3** ★最省内存 | 2750000 | 2.750000 MHz | 363.6 ns | **16.4 ns** | 9 | **433 颗** |
| n6 | 5500000 | 5.500000 MHz | 363.6 ns | 16.4 ns | 18 | 206 颗 |

**n3 与 n6 的四个脉宽逐项相同**（T0H 363.6 / T0L 727.3 / T1H 727.3 / T1L 363.6 ns）——
n6 只是把每个 SPI bit 再对半细分，所以 **n6 白费一倍内存、没有任何补偿**。
实际只在「余量 53.0 ns 的 n8」和「内存只要 3/8 的 n3」之间选。

n3 的编码字节与板商 `pwm-spi-customer-guide` 逐字节一致（`92 49 24` / `DB 6D B6`）。

> **n3 曾被判"仅 pre-V5 可用"，那是落点选错了。** 旧版请求 2414635 → 2.414634 MHz，
> T0H = 414 ns 超 V5 的 380 ns 上限；改成请求 2750000 → 2.750000 MHz 后 T0H = 363.6 ns，
> **编码字节一个都没变**。越界是那个时钟落点的属性，不是 N=3 的属性。

---

## 三个必须知道的坑

### 1. 帧首必须也放一段 RESET

MOSI 引脚实测 `input bias disabled`（既无上拉也无下拉），所以**帧间是浮空的**；
由"错位一位"这个症状推断它空闲时飘高，传输起始的下降沿被 WS2812B 当成一个杂散 `1` 位。
（**空闲电平本身尚未用示波器实测** —— 这与"字间空隙"是两个不同问题，后者已排除。）

症状：发全零第一颗却亮绿；发纯红看到白、纯绿看到黄。三种编码症状完全相同。

修法：帧首放满 ≥280 µs 低电平（n8 下 231 字节 `0x00`），灯带据此复位位计数器。
**只加 1 字节 `0x00`（1.2 µs）差两个数量级，无效。**

硬件根治：数据线上加 **10 kΩ 下拉到地**。

### 2. BAUDR 取整陷阱

驱动算 `BAUDR = DIV_ROUND_UP(198e6, speed_hz)` 再偶数化。

**规则是请求值必须 ≥ 精确商 `198e6/BAUDR`** —— 整除时取等就行，
**只有精确商不是整数时才必须再 +1**。反例：想要 BAUDR 82，198e6/82 = 2414634.15，
请求 2414634 时商是 82.0000049 → 向上取整 83 → 偶数化 **84**，掉了一档。

现在三个编码的请求值**都整除 198e6**，全都取等即可，天然绕开这个陷阱：

| 编码 | 请求 `speed_hz` | BAUDR | 精确商 | 实际 SCLK |
|---|---|---|---|---|
| n8 | **6600000** | 30 | 6600000.00 ✓整除 | 6.600000 MHz |
| n6 | **5500000** | 36 | 5500000.00 ✓整除 | 5.500000 MHz |
| n3 | **2750000** | 72 | 2750000.00 ✓整除 | 2.750000 MHz |
| ~~n3 旧选~~ | ~~2414635~~ | 82 | 2414634.15 ✗ | 2.414634 MHz（须 +1 才不掉档） |

### 3. 一帧必须一次 ioctl 送完

每次传输的固定开销实测 **135.9 µs**（`SPI_IOC_MESSAGE` 计时），已超过经典 WS2812B 的
≥50 µs 复位门限（V5 要 ≥280 µs），所以拆帧会被当成 RESET 截断。
spidev 默认 `bufsiz = 4096`，超了返回 `-EMSGSIZE`；
**不能拆成两次传输**，要么抬高 `bufsiz`（内核命令行 `spidev.bufsiz=65536`），
要么换 **n3**（9 字节/像素，只有 n8 的 3/8，默认 4096 缓冲下能到 433 颗；
换到 2.750000 MHz 后同样双规合规，不再需要确认 die revision）。

---

## 电平转换：板上已有，不用外加 ✅

硬件工程师确认 **GPIO3_C6 到灯带接口之间已经做了电平转换**。

这解释了为什么 1.8V 的 SPI 引脚能干净地驱动 5V 灯带 —— WS2812B 在 VDD=5V 时
VIH 最低要求是经典 3.5V / V5 2.7V / V5-W 3.15V，1.8V 全都达不到，
所以直驱本来是不可能的。也解释了板商为何专门把这个引脚标注成"灯带类单向数据"。

**结论：不需要采购 SN74LV1T34 / 74AHCT125 之类的电平芯片。**
（顺带一句：[research §2.1](rk3576_research.md) 那份选型表是按 **3.3V 源**写的
—— SN74LV1T34 的 VIH min 是 2.02 V，1.8V 源本来就过不去。板上这颗 1.8V→5V
的转换是板商自己做的，型号未知。换板子或自制底板时别照抄。）

仍建议做的一项：数据线上加 **10 kΩ 下拉到地**。前置 RESET 是软件兜底、每帧能自我纠正，
但引脚帧间浮空这件事本身还在（转换芯片的输入侧浮空，输出也就不确定），
这个下拉成本几乎为零。

## 待确认

- **MOSI 空闲电平**尚未用示波器实测（与已排除的"字间空隙"是两个不同问题）
- V5 手册 `T1L 580ns~1µs` 那行是否印错
- **灯带 die revision**（pre-V5 还是 V5）—— 只影响 RESET 门限取 50 µs 还是 280 µs，
  本项目一律按 280 µs 补，所以不影响使用；**已不再是选 n3 的前提**
- **`rk3576_findings.json` 那 85 条原始结论尚未做内容级审查** —— 只清点过条数，
  没有逐条比对原文与文档转述。已抓到 2 例失真（`0.90 ms` 帧时长、`pin19` 针号），
  所以 research 里标 `[TRM]` / `[内核]` 的断言应读作「agent 说它来自那里，但没人回去核对过」。
  详见 [research 顶部警示框与 §6.3](rk3576_research.md)

---

## 文档索引

| 文件 | 内容 |
|---|---|
| **[OPERATING.md](OPERATING.md)** | ★ **要用它的人看这个**：怎么点亮、App 怎么操作、哪些现象是正常的、出问题查什么 |
| **[STATUS.md](STATUS.md)** | ★ **先看这个**：做到哪了、还剩什么 |
| **[Implementation plan/06-交接说明.md](Implementation%20plan/06-交接说明.md)** | ★ **要接着做 Demo App 的人从这里开始**（App 里选灯效控制灯带）。整个方案目录见 [Implementation plan/README.md](Implementation%20plan/README.md) |
| **[rk3576_ws2812b.md](rk3576_ws2812b.md)** | RK3576 落地指南：定版配置、编译运行、板级检查、接线、排错 |
| [rk3576_research.md](rk3576_research.md) | 研究依据：**编码推导**、TRM/内核源码引用、电气、备选方案评估、量化实测、被推翻的推断 |
| [WS2812B_SPI.md](WS2812B_SPI.md) | 与平台无关的 WS2812B→SPI 编码通论（方案选择表、查表生成、自检） |
| [ws2812b_spi/](ws2812b_spi) | 全部代码与复算脚本 |
| `unpacked/` | Zengge APK 逆向产物 —— **不在本目录**，在 `../灯带控制器apk代码/unpacked/`；与本目标无关，可用信息已提炼进上表 |

### Demo（daemon + Android App，2026-08-13 已全部完成）

| 文件 | 内容 |
|---|---|
| **[Implementation plan/09-进度账本.md](Implementation%20plan/09-进度账本.md)** | ★ **「做到哪了」的唯一权威**：17 步的状态、验收命令、期望输出、实耗，外加全部施工日志 |
| [Implementation plan/07-实现规格.md](Implementation%20plan/07-实现规格.md) | 线协议、C 侧四个效果与后处理链、App 侧七个文件、**34 条测试断言表** |
| [Implementation plan/05-工程结构与任务分解.md](Implementation%20plan/05-工程结构与任务分解.md) | 目录全景、文件清单、Gradle 配置、三个脚本的形状与理由 |
| [Implementation plan/08-决策登记.md](Implementation%20plan/08-决策登记.md) | 定死的决定 + §9 那两张「原来写错了」更正表（37 条） |
| [DECISIONS.md](DECISIONS.md) | 施工期每一个取舍的取证过程 —— 判据为什么这么写、哪些推断被实测推翻 |
| [CLAUDE.md](CLAUDE.md) | 新对话开场协议（本项目跨多次对话分步推进） |

```bash
# 一条命令从零到灯亮（板子重刷 / 重启后直接跑；地址只在 scripts/env.sh）
bash scripts/run_demo.sh
# 一次打印全表机检状态（约 2.5 秒）
FAST=1 bash scripts/check.sh
```

### 代码与脚本

| 文件 | 用途 |
|---|---|
| `ws2812b_spi/ledd.c` `ledcli.c` | 常驻渲染 daemon（`AF_UNIX` 抽象命名空间 socket）+ 命令行客户端 |
| `ws2812b_spi/led_proto.h` | 32 字节定长线协议，C 与 Kotlin 逐字节一致（47 条 `offsetof` 静态断言） |
| `ws2812b_spi/led_effects.c` `.h` | 渲染层 + 两层状态机 + 看门狗 + 后处理链 |
| `ws2812b_spi/led_fx_test.c` | 主机自检 23 条断言（不需要板子） |
| `ws2812b_spi/build_ledd.sh` | 交叉编译四个二进制 + 跑主机自检（分数从真实输出里抽，不写死） |
| `scripts/run_demo.sh` `tune.sh` `preflight.sh` | 从零到灯亮 / 定色定参 / 上板体检（纯只读） |
| `scripts/check.sh` `verify/S1…S16.sh` | 68 条机检判据，一次打印全表 |
| `ws2812b_spi/ws2812b_rk3576.c` | 驱动程序，支持 n3/n6/n8 三种编码 + `pat` 诊断图案 |
| `ws2812b_spi/spi_probe.c` | 测 BAUDR 量化、字间空隙、固定开销（不用示波器） |
| `ws2812b_spi/mosi_probe.c` | 用万用表在排针上定位某个 spidev 的 MOSI 引脚 |
| `ws2812b_spi/selftest.c` | 平台无关的 N=3 参考实现自检（7 项判定），对应 WS2812B_SPI.md §5 |
| `ws2812b_spi/enc_test.c` | **本项目实际编码**的自检（50 项断言）：BAUDR 落点、双规余量、RESET、帧结构、灯数上限 |
| `ws2812b_spi/lut_N3.c` `lut_N6.c` | N=3 / N=6 的字面量查表（不想运行时初始化时用） |
| `ws2812b_spi/sch.py` `rk.py` `dual.py` | 时序窗口 / BAUDR 落点 / 双规包络的复算 |
| `ws2812b_spi/lut.py` | 生成并自检查表（256/256 往返一致）；补零长度按**标称**时钟算 |
| `ws2812b_spi/rk3576_findings.json` | 6 路并行查证的原始结论（85 条）—— **⚠ 尚未做内容级审查**，只清点过条数，见 [research 顶部警示框](rk3576_research.md) |

复算全部结论：

```bash
cd ws2812b_spi
python3 sch.py && python3 rk.py && python3 dual.py && python3 lut.py
cc -Wall -Wextra -O2 -Istub -o selftest selftest.c && ./selftest
cc -Wall -Wextra -O2 -Istub -o enc_test enc_test.c -lm && ./enc_test
```

---

## 关于 `unpacked/`（**不在本目录**）

那是 Zengge `com.zengge.blev2` APK 的逆向产物（设备协议、IC 型号表、BLE 传输层等）。
**它不在本目录下，而在同级的另一个项目里**：`../灯带控制器apk代码/unpacked/`。

本项目**不使用**原厂控制器，所以那部分与目标无关。唯一有价值的部分
（WS2812B 的编码与时序）早已提炼进 [WS2812B_SPI.md](WS2812B_SPI.md)，
所以本目录不需要它。文档里凡是写 `unpacked/xxx` 的地方都是指那个路径，
**别在本目录下找**。

---

## 下一步

⚠ 本文顶部那段「当前程序只能整条同色或跑固定图案」说的是 `ws2812b_rk3576` 这个**裸驱动**。
**Demo 阶段（2026-08-13 完成）已经把原来那张缺口清单的前三条做掉了** ——
逐像素 API、常驻 daemon（`ledd`）、软件限流（每像素上限 + 电流预算）都在
[Implementation plan/](Implementation%20plan) 那套里，进度看 [STATUS.md](STATUS.md)。

从 Demo 走向产品还剩：

1. **sepolicy** —— 当前板子 SELinux 是 Permissive，正式镜像转 Enforcing 后要补策略
   （APK 摸不到 `/dev/spidev` 本来就被 **DAC 权限**拦着，Enforcing 会再叠一层）
2. **开机自启** —— 现在靠 `scripts/run_demo.sh` 手工拉起（`/data/local/tmp` 每次重刷都清空），
   产品阶段走 `init.rc` + daemon 进 `/system` 分区
3. **双缓冲** —— 10 颗用不上；灯珠数上去之后才是问题
