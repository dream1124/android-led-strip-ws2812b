# 进度

**2026-08-04：已点亮。** 板 `rk3576_mtb761` 经 `/dev/spidev1.0` 驱动 10 颗 WS2812B，
`10 n8 pat` 显示 1红 2绿 3蓝 4白、5–10 全灭，通道映射与颜色全部正确。

**2026-08-13：Demo 全部完成（S0–S16 十七步全部已验）。**
daemon（`ledd`）+ CLI（`ledcli`）+ Android App（`com.lzmh.ledsdemo`）端到端跑通，
三个灯效已由负责人在真板上定色定参，挂机 35 分钟 RSS 零增长。

| 想知道 | 看哪里 |
|---|---|
| **日常怎么用（点亮 / App 操作 / 排错）** | [OPERATING.md](OPERATING.md) ← 只想用它的人看这一份就够 |
| **做到哪了 / 每一步是怎么验的** | [Implementation plan/09-进度账本.md](Implementation%20plan/09-进度账本.md) ← 唯一权威 |
| **一眼看全表是不是还绿的** | `FAST=1 bash scripts/check.sh`（约 2.5 秒；S12–S14 有副作用，点名才跑） |
| **要接着做 App 的人从哪读起** | [Implementation plan/06-交接说明.md](Implementation%20plan/06-交接说明.md)（§6 是验收标准，已全勾） |
| **为什么是这么实现的** | [Implementation plan/07-实现规格.md](Implementation%20plan/07-实现规格.md) + [DECISIONS.md](DECISIONS.md) |
| **一条命令从零到灯亮** | `bash scripts/run_demo.sh`（板子重刷/重启后直接跑；地址只在 `scripts/env.sh`） |

入口文档 → [README.md](README.md)

---

## 目标

用 RK3576 开发板（Android 14）+ SPI 直驱 WS2812B 灯带。
**不使用** Zengge 原厂控制器 —— `unpacked/` 那批 APK 逆向产物与本目标无关，
且不在本目录（在 `../灯带控制器apk代码/unpacked/`）。

## 已完成

| 产物 | 内容 |
|---|---|
| [README.md](README.md) | 入口（191 行）：定版配置、30 秒上手、三个坑、文档索引 |
| [rk3576_ws2812b.md](rk3576_ws2812b.md) | 落地指南（230 行）：配置、编译运行、排错、接线、板级检查 |
| [rk3576_research.md](rk3576_research.md) | 研究依据（748 行）：编码推导、电气、备选方案、量化实测、被推翻的推断 |
| [WS2812B_SPI.md](WS2812B_SPI.md) | 与平台无关的编码通论（307 行） |
| [ws2812b_spi/](ws2812b_spi) | 驱动 `ws2812b_rk3576.c`（真板点亮验证）+ 2 个板上探针 `spi_probe.c`/`mosi_probe.c`（已实测出数）+ 2 个自检 `selftest.c` 7 项 / `enc_test.c` 50 项（本机跑过全通过）+ 4 个复算脚本 `sch.py`/`rk.py`/`dual.py`/`lut.py`（本机跑过）+ 2 个字面量表 `lut_N3.c`/`lut_N6.c` |

Demo 阶段（2026-08-10 → 2026-08-13，S0–S16）的产物：

| 产物 | 内容 |
|---|---|
| `ws2812b_spi/ledd.c` `ledcli.c` | 常驻渲染 daemon + 命令行客户端；32 字节定长线协议（`led_proto.h`，两侧 47 条 `offsetof` 断言钉着） |
| `ws2812b_spi/led_effects.c` `.h` | 渲染层 + 两层状态机 + 看门狗 + 后处理链（亮度→gamma/抖动→每像素上限→电流预算） |
| `ws2812b_spi/led_fx_test.c` | 主机自检 **23 条断言**，是 S3/S4/S8 的验收标准 |
| [demo_app/](demo_app) | Android App `com.lzmh.ledsdemo`：开关 + 三选一 + 亮度滑块 + 夜间模式 + 连接指示；单测 **11 条** |
| [scripts/](scripts) | `run_demo.sh`（从零到灯亮）/ `tune.sh`（定色）/ `preflight.sh`（上板体检，只读）/ `check.sh` + `verify/S1…S16.sh`（**68 条机检判据**） |
| [Implementation plan/](Implementation%20plan) | 05 工程结构 · 06 交接说明 · 07 实现规格 · 08 决策登记 · 09 进度账本 · 10 步骤卡 |
| [DECISIONS.md](DECISIONS.md) | 施工期每一个取舍的取证过程（含被推翻的推断） |

技术上已确定并实测：
- SPI 父时钟 **198 MHz**（`gpll 1188 / div6`），BAUDR 只能偶数、驱动向上取整；
  请求值规则是 **≥ 精确商 `198e6/BAUDR`**（整除取等，非整除才 +1）
- 默认编码 **n8**（`0`→`0xC0`，`1`→`0xF8`）@ 6.600000 MHz，双规余量 53 ns
- 省内存编码 **n3** @ **2.750000 MHz**（9 B/像素，双规余量 16.4 ns，默认 4096 缓冲能到 433 颗）
  —— 与 n6 波形逐项相同但内存只要一半，所以 **n6 已无使用理由**
- 帧结构必须 `[前置RESET][数据][后置RESET]` —— MOSI 帧间浮空会造成一位错位
- 板商出厂已使能 SPI0/1/2 + `rockchip,spidev`，SELinux Permissive，`userdebug` 可 root
  → 设备树 / sepolicy 都不用改
- 字间空隙已排除（8 位字 vs 16 位字吞吐比实测 0.998 / 1.003 / 0.990），SPI 能产出连续位流

## 已确认 ✅

**电平转换：板上已有。** 硬件工程师确认 GPIO3_C6 到灯带接口之间有转换电路（型号未知）——
这正是 1.8V SPI 引脚能干净驱动 5V 灯带的原因（WS2812B 在 VDD=5V 时 VIH 最低
经典 3.5V / V5 2.7V / V5-W 3.15V，1.8V 全都达不到）。**不需要采购电平芯片。**
注意 [research §2.1](rk3576_research.md) 那份选型表是按 **3.3V 源**写的
（SN74LV1T34 的 VIH min 2.02 V，1.8V 过不去），换板子时别照抄。

## 待确认

- MOSI 空闲电平尚未用示波器实测（与已排除的"字间空隙"是两个不同问题）
- V5 手册 `T1L 580ns~1µs` 那行是否印错
- 灯带 die revision（pre-V5 还是 V5）—— 只影响 RESET 门限取 50 µs 还是 280 µs，
  本项目一律按 280 µs，**已不再是选 n3 的前提**
- 排针针号：MOSI 落在哪一针，板商资料未给，需用 `mosi_probe.c` 实测
- **`ws2812b_spi/rk3576_findings.json` 85 条原始结论未做内容级审查** —— 只清点过条数。
  已抓到 2 例转述失真（帧时长 `0.90 ms`、`pin19` 是 Radxa ROCK 4D 的针号），
  所以 [research](rk3576_research.md) 里的 `[TRM]` / `[内核]` 标签目前只表示
  「agent 声称的来源」，不表示已核对原文。这是一轮独立的活，见 research §6.3 末行

## 建议的硬件改动

数据线上加 **10 kΩ 下拉到地**。前置 RESET 是软件兜底，能让每帧自我纠正，
但帧间浮空仍受温度/线长影响，这个下拉成本几乎为零。

## 下一步

原来那张「往产品走还缺什么」的清单，前三条已经在 Demo 里做掉了：

| 原缺口 | 现状 |
|---|---|
| **逐像素 API** | ✅ `led_effects.c` 的渲染层按像素出 RGB，四个效果 + overlay 两层 |
| **常驻 daemon** | ✅ `ledd`（抽象命名空间 `AF_UNIX` socket，App 用 `LocalSocket` 连）+ 看门狗回落 |
| **软件限流** | ✅ 每像素上限 `sum(r+g+b) ≤ 255` + 整条电流预算 `budget_mA`（[07 §3.5](Implementation%20plan/07-实现规格.md) ③④） |

真正还剩的，都是**从 Demo 走向产品**才需要的：

1. **sepolicy** —— 当前板子 SELinux 是 Permissive，正式镜像转 Enforcing 后要补策略
2. **开机自启** —— 现在靠 `run_demo.sh` 手工拉起（`/data/local/tmp` 每次重刷都清空），
   产品阶段走 `init.rc` + daemon 进 `/system` 分区
3. **双缓冲** —— 10 颗用不上；灯珠数上去之后才是问题
4. **`rk3576_findings.json` 的内容级审查** —— 见下面「待确认」最后一条
