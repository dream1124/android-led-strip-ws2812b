# APK 集成方案：so 库 + 灯带服务

让 Android APK 用 `.so` 的方式控制 WS2812B 灯带。驱动层与编码完全复用
[../ws2812b_spi/ws2812b_rk3576.c](../ws2812b_spi/ws2812b_rk3576.c)，
编码逐字节一致（有自检对撞，见下方 §5）。

**当前状态：开发期形态已完整，出厂形态缺一行 ROM 权限。**

---

## 1. 先看清一件事：为什么不是「so 直接 open spidev」

把 C 代码编成 `.so` 打进 APK，**不改变进程的 uid，也不改变 SELinux domain**。
so 跑在 APK 进程里，`open("/dev/spidev1.0")` 用的还是 `u0_aXXX`，而该节点实测是：

```
crw------- root root  /dev/spidev1.0
```

DAC 第一层就 `EACCES`，SELinux 还没轮到出场。平台签名拿到的 system uid（1000）
也不是 root，同样开不了 `root:root 0600`。而节点权限由 ROM 里的 `ueventd.rc`
决定 —— **那是唯一能改它的地方**（依据：[../rk3576_research.md](../rk3576_research.md) §4.2）。

另外 AOSP 14 **没有给应用用的官方 SPI HAL**（Android Things 已停）。

所以本方案分两种形态，**Java 侧 API 完全相同**：

| | 开发期（现在可用） | 出厂（需要一行 ROM 改动） |
|---|---|---|
| 后端 | `libledclient.so` → abstract socket → `ledd` → spidev | `libledclient.so` 直接 open spidev |
| ROM 改动 | **零** | `ueventd.rc` 加一行 |
| APK 身份 | 任意 | 平台签名 system uid |
| 起 daemon | `adb root` 手动起 | 不需要 daemon |
| 切换方式 | 默认 | `cmake -DLED_DIRECT_SPI=ON` |
| Java 代码改动 | — | **一行都不用改** |

开发期能零 ROM 改动跑起来，靠的是 **abstract namespace unix socket**（`sun_path[0]='\0'`）：
它不占文件系统、不受文件权限约束、进程自己 bind 就能用，所以不需要 init 在 `.rc` 里
声明 socket 节点。Android 自己的 `LocalSocket` 用的就是这个命名空间。

> ⚠ **abstract socket 没有文件权限这一层，任何进程都能连上**，SELinux Permissive 下
> 也没有 MAC 兜着。这是开发期的自觉取舍，**不能出厂**。出厂两条路选一条：
> ① 走直驱（推荐，少一个进程少一层 IPC）；
> ② 保留 daemon，但换成 init.rc 声明的 `/dev/socket/ledd`（0660 system system）+ sepolicy。

---

## 2. 30 秒上手（开发期）

**① 起 daemon**（需要 zig，沿用主项目做法；`brew install zig`）

```bash
cd apk_integration && ./build_ledd.sh 10 n8
```

脚本会：本机跑一遍编码自检 → `zig cc` 交叉编译 → `adb push` → 前台启动。
成功后应看到：

```
[ledd] /dev/spidev1.0 n8 10 颗 | BAUDR 30 -> SCLK 6.600000 MHz | 整帧 702 B (上限 151 颗)
[ledd] 就绪, 监听 abstract socket "ledd"
```

后台跑：

```bash
adb shell "/data/local/tmp/ledd /dev/spidev1.0 10 n8 &"
```

**② APK 侧**

`app/build.gradle`：

```gradle
android {
    defaultConfig {
        ndk { abiFilters "arm64-v8a" }          // RK3576 是 aarch64
    }
    externalNativeBuild {
        cmake { path "../apk_integration/CMakeLists.txt" }
    }
    sourceSets.main.java.srcDirs += "../apk_integration/java"
}
```

**③ 代码**

```java
LedStrip strip = LedStrip.open(10);          // 10 颗, n8
Marquee m = new Marquee(strip)
        .setMode(Marquee.Mode.COMET)         // 彗尾跑马
        .setColor(Color.RED)
        .setFps(30);
m.start();
// ...
m.stop();        // 停动画并熄灭
strip.close();
```

不用动画就直接写帧：

```java
strip.setAll(Color.BLUE);                    // 整条同色
strip.setBrightness(64);                     // 全局亮度 0..255
strip.setPixels(new int[]{ Color.RED, Color.GREEN, Color.BLUE });  // 逐像素, 不足补黑
strip.off();
```

**别在主线程调** —— 10 颗 n8 单帧约 1 ms（851 µs 传输 + 135.9 µs ioctl 开销），
连续刷新会拖 UI。`Marquee` 自带 HandlerThread。

---

## 3. 出厂迁移：一行权限 + 一个开关

**① 找板商在 vendor 的 `ueventd.rc` 加一行**

```
/dev/spidev1.0   0660   system   system
```

就这一行。不碰设备树、不碰内核、不碰签名。板子 SELinux 现为 Permissive，
所以**暂时不需要 sepolicy**；转 Enforcing 时再补：

```
# file_contexts
/dev/spidev1\.0    u:object_r:spidev_device:s0
# 给 system_app domain 加
allow system_app spidev_device:chr_file rw_file_perms;
```

> ⚠ 两个必须同时告知决策人的代价：
> ① 这行放开后，**机器上所有 system uid 的进程都能读写这条 SPI 总线**，不只是你的 APK。
>    如果 system uid 下还跑着第三方代码，就得回到 daemon 方案把权限收回单个进程。
> ② `system_app` 直接访问 vendor 设备节点，在 Enforcing 下有撞 AOSP neverallow 的风险，
>    需要实测。撞了就只能走 daemon + vendor domain。

**② APK 声明平台签名 system uid**

```xml
<manifest xmlns:android="http://schemas.android.com/apk/res/android"
    package="com.lzmh.ledstrip"
    android:sharedUserId="android.uid.system">
```

并用平台密钥签名（`build/target/product/security/platform.pk8`）。

**③ 切 so 后端**

```gradle
externalNativeBuild {
    cmake {
        path "../apk_integration/CMakeLists.txt"
        arguments "-DLED_DIRECT_SPI=ON"
    }
}
```

`ledd` 从此不需要，Java 代码不动。运行时可用 `LedStrip.isDirectMode()` 确认切换生效。

---

## 4. 文件清单

| 文件 | 用途 | 编译到哪 |
|---|---|---|
| [led_core.h](led_core.h) / [led_core.c](led_core.c) | 编码 + 帧组装 + 电流限流，可反复调用 | ledd；直驱模式下也进 so |
| [proto.h](proto.h) | 线协议，daemon 与 so 共用 | 两边 |
| [ledd.c](ledd.c) | 常驻服务：独占 spidev，从 abstract socket 收 RGB | ledd |
| [led_client.c](led_client.c) | JNI 库，两种后端由 `LED_DIRECT_SPI` 切换 | `libledclient.so` |
| [java/…/LedStrip.java](java/com/lzmh/ledstrip/LedStrip.java) | Java 门面 | APK |
| [java/…/Marquee.java](java/com/lzmh/ledstrip/Marquee.java) | 跑马灯动画（4 种模式） | APK |
| [core_test.c](core_test.c) | 自检：证明 led_core 与原版编码逐字节一致 | 本机 |
| [CMakeLists.txt](CMakeLists.txt) | so 构建 | — |
| [build_ledd.sh](build_ledd.sh) | daemon 交叉编译 + 推送 + 启动 | — |
| [stub_win/](stub_win) | Windows 上跑自检用的 `sys/ioctl.h` 桩 | 仅自检 |

**与原版驱动的关系**：`led_core.c` 是从 `../ws2812b_spi/ws2812b_rk3576.c` 抽出的重构，
方案表、LUT、帧结构、BAUDR 计算全部照搬，只把「发一帧就退出」改成常驻
（LUT 与缓冲一次分配，之后每帧只 build + 一次 ioctl —— 跑马灯每秒 30 次，
不能反复 malloc/lut_init）。新增的只有全局亮度和电流限流两项。

---

## 5. 自检

```bash
cd apk_integration
# macOS / Linux
cc -Wall -Wextra -O2 -I../ws2812b_spi/stub -o core_test core_test.c led_core.c && ./core_test
# Windows (mingw, 需要 stub_win 补 sys/ioctl.h)
gcc -Wall -Wextra -O2 -Istub_win -I../ws2812b_spi/stub -o core_test.exe \
    core_test.c led_core.c stub_win/ioctl_stub.c && ./core_test.exe
```

**47 项，已在 Windows/mingw 上跑过全通过。** 覆盖：

- 三个方案表参数与原版逐项一致
- BAUDR 落点一致，含取整陷阱的两个反例（请求 2414634 掉到 84 / 2414635 落 82）
- 灯数上限 151 / 206 / 433 与文档一致
- **整帧逐字节对撞**：n3/n6/n8 × 1/10/151 颗 × 伪随机数据，与原版全等
  （n8 10 颗 = 702 字节，与文档对得上）
- 帧结构首尾 RESET 全零、数据段紧接其后
- 通道顺序 G→R→B
- 亮度缩放、电流限流（10 颗满白估算 600 mA，与文档「约 0.6 A」一致）
- 越界参数被拒

---

## 6. 已验证 / 未验证

**已验证**

- `led_core.c` 编码与原版逐字节一致 —— core_test 47 项，本机跑过
- `proto.h` 结构体布局 8/4 字节，`_Static_assert` 钉死

**未验证（本机编不了，需要在目标环境上编）**

- `ledd.c` —— 需要 POSIX `sys/un.h`，Windows/mingw 没有。要在 mac/linux 上
  `zig cc -target aarch64-linux-musl` 编。逻辑已人工复查（读满、边界、SIGPIPE、兜底熄灭）。
- `led_client.c` —— 需要 `jni.h` / `android/log.h`，要在 Android Studio 里编。
  JNI 函数签名与 `LedStrip.java` 的 native 声明已逐个人工对齐。
- 端到端点灯 —— 需要真板 + adb。

**继承主项目的未确认项**（见 [../STATUS.md](../STATUS.md)）：MOSI 空闲电平未上示波器、
V5 手册 `T1L` 那行是否印错、灯带 die revision、`rk3576_findings.json` 85 条未做内容级审查。

---

## 7. 安全点清单

| 项 | 现状 | 出厂要求 |
|---|---|---|
| spidev 节点权限 | `crw------- root root`，靠 `adb root` 绕过 | `ueventd.rc` 一行 0660 system system |
| socket 可达性 | abstract socket，**任何进程可连** | 直驱（无 socket）或 `/dev/socket/ledd` 0660 + sepolicy |
| SELinux | Permissive，没有 MAC 兜底 | Enforcing + `allow ... spidev_device:chr_file` |
| 协议输入校验 | 已做：magic/ver/cmd 校验，`n_led` 双重上界检查，坏包即断连 | 保持 |
| daemon 权限 | root（开发期） | 直驱则无 daemon；保留则收到专用 vendor domain |
| 电流限流 | 已实现，默认关（`budget_ma=0`） | 长灯带必须开 —— 10 颗满白 600 mA，150 颗约 9 A |

`ledd` 以 root 运行且解析来自客户端的数据，所以协议里**每个字段都当成不可信**处理：
`n_led` 同时校验「不超过会话灯数」和「不超过接收缓冲」两条，任一不过就断连而不是截断。

---

## 8. 下一步

- [ ] 争取那一行 `ueventd.rc`，然后切 `-DLED_DIRECT_SPI=ON` 验证直驱
- [ ] 真板端到端：起 ledd → APK 跑 COMET 模式 → 确认无错位、无闪
- [ ] 转 Enforcing 时补 sepolicy，并实测 `system_app` 访问 vendor 设备是否撞 neverallow
- [ ] 数据线加 10 kΩ 下拉到地（主项目建议项，成本几乎为零）
- [ ] 灯数超过 151 时切 n3，或抬 `spidev.bufsiz`
