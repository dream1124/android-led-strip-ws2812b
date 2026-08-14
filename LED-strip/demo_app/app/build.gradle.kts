plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// ---- 平台签名 ----------------------------------------------------------------
// rockchip.jks 与 platform.pk8 / platform.x509.pem 是同一把钥匙
// （SHA-256 指纹已核对一致，2026-08-06），所以直接让 Gradle 签，
// 不需要 signapk.jar、也不需要切 JDK 8。
//
// 口令不是秘密：板商的 readme.txt 里就是明文，且这是 AOSP 公开测试密钥
// （DN = CN=Android, O=Android）。真正的产品密钥绝不能这么放。
//
// 换机器时在 gradle.properties 或 ~/.gradle/gradle.properties 里覆盖：
//   platform.keystore=/你的路径/rockchip.jks
val platformKeystore: String = providers.gradleProperty("platform.keystore")
    .getOrElse("/Users/boyunhao/androidProjects/rockchip安卓加签文件/rockchip.jks")

// 口令按团队纪律不写入版本库（即便这把是公开测试密钥）。
// 在 ~/.gradle/gradle.properties 或本项目 gradle.properties 里设：
//   platform.storePassword=<口令>
//   platform.keyPassword=<口令>
// 或导出环境变量 PLATFORM_STORE_PASSWORD / PLATFORM_KEY_PASSWORD。
val platformStorePassword: String = providers.gradleProperty("platform.storePassword")
    .orElse(providers.environmentVariable("PLATFORM_STORE_PASSWORD"))
    .getOrElse("")
val platformKeyPassword: String = providers.gradleProperty("platform.keyPassword")
    .orElse(providers.environmentVariable("PLATFORM_KEY_PASSWORD"))
    .getOrElse(platformStorePassword)

android {
    namespace = "com.lzmh.ledsdemo"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.lzmh.ledsdemo"
        minSdk = 26          // 目标只有 Android 14，但留低一点便于在普通手机上验界面
        targetSdk = 34       // 板子是 Android 14 / API 34
        versionCode = 1
        versionName = "0.1"
    }

    signingConfigs {
        create("platform") {
            storeFile = file(platformKeystore)
            storePassword = platformStorePassword
            keyAlias = "key0"
            keyPassword = platformKeyPassword
        }
    }

    buildTypes {
        // debug 也用平台签名 —— 这样 ./gradlew installDebug 出来的就是平台签名 APK，
        // 不用再手工过一遍 signapk
        getByName("debug") {
            signingConfig = signingConfigs.getByName("platform")
        }
        getByName("release") {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("platform")
        }
    }

    buildFeatures { compose = true }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

kotlin { jvmToolchain(17) }   // 顶层块，不在 android {} 里面

dependencies {
    implementation(platform("androidx.compose:compose-bom:2024.10.01"))
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.8.7")
    // S10 决定 ①：显式钉住协程依赖。在此之前能编只是靠 Compose runtime 的一条传递 api 边，
    // 动一次 compose-bom 就整体不编。1.7.3 已在本机 ~/.gradle 缓存里，零下载。
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.7.3")
    debugImplementation("androidx.compose.ui:ui-tooling")
    testImplementation("junit:junit:4.13.2")
}
