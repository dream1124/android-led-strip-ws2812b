// 镜像放最前，官方源兜底 —— 本机 Gradle 缓存里没有任何 Android 依赖，
// 首次构建要全量下载（见 ../Implementation plan/05 §5）
pluginManagement {
    repositories {
        maven("https://maven.aliyun.com/repository/gradle-plugin")
        maven("https://maven.aliyun.com/repository/google")
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}
dependencyResolutionManagement {
    repositories {
        maven("https://maven.aliyun.com/repository/google")
        maven("https://maven.aliyun.com/repository/public")
        google()
        mavenCentral()
    }
}

rootProject.name = "leddemo"
include(":app")
