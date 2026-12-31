plugins {
    alias(libs.plugins.kotlinMultiplatform)
    alias(libs.plugins.androidMultiplatformKotlinLibrary)
    alias(libs.plugins.kotlinSerialization)
}

extra["kotlin.mpp.enableCInteropCommonization"] = "true"

kotlin {
    jvmToolchain(25)

    android {
        namespace = "org.application.shikiapp.yggdrasil"

        minSdk = 26
        compileSdk = 37

        compilerOptions {
            jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_25)
        }

    }

    jvm()
    iosArm64()
    iosSimulatorArm64()

    val framework = rootProject.file("yggdrasil/libs/ios/Yggbridge.xcframework")
    if (System.getProperty("os.name").startsWith("Mac", ignoreCase = true)) {
        listOf(
            targets.getByName("iosArm64") to "ios-arm64",
            targets.getByName("iosSimulatorArm64") to "ios-arm64_x86_64-simulator",
        ).forEach { (target, slice) ->
            (target as org.jetbrains.kotlin.gradle.plugin.mpp.KotlinNativeTarget)
                .compilations.getByName("main").cinterops.create("Yggbridge") {
                    definitionFile.set(project.file("src/nativeInterop/cinterop/Yggbridge.def"))
                    compilerOpts("-fmodules", "-framework", "Yggbridge", "-F$framework/$slice")
                }
        }
    }

    sourceSets {
        commonMain.dependencies {
            api(libs.ktor.client.core)
            implementation(libs.kotlinx.coroutines.core)
            implementation(libs.kotlinx.serialization.json)
        }

        androidMain.dependencies {
            implementation(project(":yggdrasil:android-bridge"))
        }

        jvmMain.dependencies {
            implementation(projects.desktopPlatform)
        }
    }
}
