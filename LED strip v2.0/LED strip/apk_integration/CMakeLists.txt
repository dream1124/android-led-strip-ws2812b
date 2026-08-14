# libledclient.so —— APK 侧 JNI 库
#
# 放进 app/build.gradle:
#   android {
#     defaultConfig {
#       externalNativeBuild { cmake { arguments "-DANDROID_STL=none" } }
#       ndk { abiFilters "arm64-v8a" }        # RK3576 是 aarch64
#     }
#     externalNativeBuild { cmake { path "../apk_integration/CMakeLists.txt" } }
#   }
#
# 切到直驱后端（拿到那行 ueventd.rc 权限之后）:
#   cmake { arguments "-DLED_DIRECT_SPI=ON" }
# Java 侧代码一行都不用改。

cmake_minimum_required(VERSION 3.18)
project(ledclient C)

option(LED_DIRECT_SPI "so 内直接 open /dev/spidev1.0，不经 ledd" OFF)

set(CMAKE_C_STANDARD 11)
add_compile_options(-Wall -Wextra -O2)

set(SRC led_client.c)

if(LED_DIRECT_SPI)
    # 直驱模式要把编码核心也编进 so
    list(APPEND SRC led_core.c)
    add_compile_definitions(LED_DIRECT_SPI)
    message(STATUS "ledclient: 直驱后端（需要 ueventd.rc 权限 + 平台签名 system uid）")
else()
    message(STATUS "ledclient: socket 后端（需要 ledd 在跑）")
endif()

add_library(ledclient SHARED ${SRC})
target_include_directories(ledclient PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ledclient log)
