// 版本组合按「最不容易在首次构建卡住」选定，不是最新。
// 理由与 compileSdk 为什么不用 36 见 ../Implementation plan/05 §4、§5
plugins {
    id("com.android.application")             version "8.7.3"  apply false
    id("org.jetbrains.kotlin.android")        version "2.0.21" apply false
    id("org.jetbrains.kotlin.plugin.compose") version "2.0.21" apply false
}
