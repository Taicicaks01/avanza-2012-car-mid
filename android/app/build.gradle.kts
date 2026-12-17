import org.gradle.api.tasks.JavaExec

plugins {
    id("com.android.application")
}

android {
    namespace = "id.avanzamid.companion"
    compileSdk = 36
    buildToolsVersion = "36.1.0"

    defaultConfig {
        applicationId = "id.avanzamid.companion"
        minSdk = 26
        targetSdk = 36
        versionCode = 4
        versionName = "2.0.0-tahap10"
    }

    buildTypes {
        release {
            isMinifyEnabled = false
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    implementation("androidx.core:core-ktx:1.13.1")
    implementation("androidx.activity:activity:1.8.1")
    implementation("androidx.lifecycle:lifecycle-runtime:2.7.0")
    implementation("androidx.lifecycle:lifecycle-common:2.7.0")
    implementation("androidx.lifecycle:lifecycle-viewmodel:2.7.0")
    implementation("androidx.savedstate:savedstate:1.2.1")
    implementation("androidx.collection:collection:1.1.0")
    implementation("androidx.annotation:annotation-jvm:1.9.1")
    implementation("androidx.annotation:annotation-experimental:1.4.0")
    implementation("androidx.arch.core:core-common:2.2.0")
    implementation("androidx.arch.core:core-runtime:2.2.0")
    implementation("androidx.concurrent:concurrent-futures:1.1.0")
    implementation("androidx.startup:startup-runtime:1.1.1")
    implementation("androidx.profileinstaller:profileinstaller:1.3.1")
    implementation("androidx.tracing:tracing:1.2.0")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.7.1")
}

// Task verifikasi unit test protokol & anti-spam TTS secara murni (berjalan 100% offline di JDK)
afterEvaluate {
    val testTask = tasks.findByName("compileDebugUnitTestKotlin")
    val debugJavaTask = tasks.findByName("compileDebugKotlin")
    if (testTask != null && debugJavaTask != null) {
        tasks.register<JavaExec>("verifyProtocolTests") {
            group = "verification"
            description = "Menjalankan unit test protokol BLE & anti-spam TTS Car MID"
            dependsOn(testTask, debugJavaTask)
            mainClass.set("id.avanzamid.companion.ProtocolSelfTestRunnerKt")
            classpath = files(
                testTask.outputs.files,
                debugJavaTask.outputs.files,
                configurations.getByName("debugRuntimeClasspath")
            )
        }
    }
}
