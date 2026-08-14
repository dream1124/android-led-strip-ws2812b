# LED 灯带控制（WS2812B / Android + NDK）

RK 平台 Android 设备驱动 WS2812B 可编程灯带的两版实现，含 SPI 时序编码、
灯效后处理与宿主守护进程。

## 内容

| 路径 | 说明 |
|---|---|
| `LED-strip/` | 主版本：Kotlin/Compose 演示应用 + C 编码核心（`ws2812b_spi/`）+ 验收脚本体系 |
| `LED strip v2.0/LED strip/apk_integration/` | APK 集成层：`ledd.c` 守护进程、`led_core.c` 灯效核心、`led_client.c` 客户端、`proto.h` 协议定义、`core_test.c` 自测，以及 `LedStrip.java` / `Marquee.java` 的 Java 封装 |
| `LED strip v2.0/LED strip/rockchip/` | 平台签名工具与说明（密钥本身不入库） |

`LED-strip/` 采用规格驱动的分步施工流程，相关文档：

- `Implementation plan/` —— 规格、步骤卡、进度账本
- `DECISIONS.md` —— 取舍与踩坑记录
- `CLAUDE.md` —— 该子项目的协作约定
- `scripts/verify/` —— 每步的可执行验收脚本

## 技术栈

- **应用层**：Kotlin + Jetpack Compose（`demo_app/`）
- **原生层**：C（SPI 时序编码 `ws2812b_spi/`，含 `enc_test` 回归基线）
- **平台**：Android 14 / API 34，RK 平台，SPI 输出
- **构建**：Gradle（AGP + Kotlin DSL）

## 归档说明

本仓库为工作归档，提交时按以下规则做了裁剪（原始文件均保留在本地）：

- **平台签名密钥** —— `rockchip.jks`、`platform.pk8`、`platform.x509.pem`、
  `local.properties` 不入库。这把是板商提供的 AOSP 公开测试密钥
  （`DN = CN=Android, O=Android`），但按纪律仍不放版本库。
- **签名口令改为注入式** —— `demo_app/app/build.gradle.kts` 原先硬编码
  `storePassword = "123456"`，已改为读 gradle property 或环境变量：

  ```
  platform.storePassword=<口令>     # ~/.gradle/gradle.properties 或项目 gradle.properties
  PLATFORM_STORE_PASSWORD=<口令>    # 或环境变量
  ```

  要在本地继续构建，需先设置其中一种；未设置时签名配置口令为空。
- **构建产物** —— `build/`、`.gradle/`、`.cxx/`、`*.apk`、`*.so`、`*.class`、
  Kotlin 增量编译缓存等。

裁剪规则见 [`.gitignore`](.gitignore)。
