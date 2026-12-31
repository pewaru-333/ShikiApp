import org.jetbrains.compose.desktop.application.tasks.AbstractCreateDistributableTask
import org.jetbrains.compose.desktop.application.tasks.AbstractJPackageTask

plugins {
    alias(libs.plugins.composeCompiler)
    alias(libs.plugins.composeMultiplatform)
    alias(libs.plugins.kotlinJetbrainsJvm)
}

val product = providers.gradleProperty("userAgent").getOrElse("ShikiApp")
val isShikiRip = product == "DarkShiki"
val appName = if (isShikiRip) "ShikiRip" else "ShikiApp"
val productSourceDir = layout.projectDirectory.dir("src/$product")
val osName = providers.systemProperty("os.name").get()
val platform = when {
    osName.startsWith("Windows", ignoreCase = true) -> "windows"
    osName.equals("Linux", ignoreCase = true) -> "linux"
    else -> null
}
val isWindows = platform == "windows"
val isX64 = providers.systemProperty("os.arch").get().lowercase() in setOf("amd64", "x86_64")

kotlin {
    jvmToolchain(25)
    sourceSets.named("main") {
        kotlin.srcDir(productSourceDir.dir("kotlin"))
    }
}

dependencies {
    implementation(projects.composeApp)
    if (isShikiRip) {
        implementation(projects.backendDark)
        implementation(projects.yggdrasil)
        implementation(projects.desktopAuthWebview)
    } else {
        implementation(projects.backendShiki)
    }

    implementation(libs.compose.resources)
    implementation(libs.compose.runtime)
    implementation(libs.compose.ui)

    // Coil
    implementation(libs.coil.compose)
}

compose.desktop {
    application {
        val appResources = layout.buildDirectory.dir("productResources/$appName")
        val stageProductResources = tasks.register<Sync>("stageProductResources") {
            description = "Stage native resources for $appName by OS and architecture"
            from("files") {
                into("common")
                exclude("yggbridge/**", "player/**", "codecs/**")
            }

            if (platform != null && isX64) {
                val target = "$platform-x64"

                if (isWindows) {
                    from("files/codecs/windows") {
                        into("$target/codecs")
                    }
                }

                from("files/player/$platform") {
                    into("$target/player/$platform")
                }

                if (isShikiRip) {
                    from("files/yggbridge/$target") {
                        into("$target/yggbridge/$target")
                    }
                }
            }

            into(appResources)
        }

        tasks.withType<AbstractJPackageTask>().configureEach {
            inputs.files(appResourcesDir)
                .withPropertyName("productResources")
                .withPathSensitivity(PathSensitivity.RELATIVE)
        }

        mainClass = "org.application.shikiapp.shared.MainKt"
        javaHome = javaToolchains
            .launcherFor(java.toolchain)
            .get()
            .metadata
            .installationPath.asFile.absolutePath

        jvmArgs(
            "-Xms128m",
            "-Xmx2048m",
            "-XX:+UseCompactObjectHeaders",
            "--enable-native-access=ALL-UNNAMED"
        )

        buildTypes.release {
            proguard {
                isEnabled = false
            }
        }

        nativeDistributions {
            packageName = appName
            packageVersion = providers.gradleProperty("APP_VERSION_NAME")
                .map { it.removePrefix("alpha-").substringBefore('-') }
                .get()

            appResourcesRootDir.fileProvider(stageProductResources.map(Sync::getDestinationDir))

            modules(
                "java.instrument",
                "java.management",
                "java.net.http",
                "jdk.localedata",
                "jdk.unsupported"
            )

            val icons = productSourceDir.dir("packaging/icons")

            windows {
                iconFile.set(icons.file("icon.ico"))
            }

            linux {
                iconFile.set(icons.file("icon.png"))
            }
        }

        if (isWindows) {
            tasks.register<Zip>("packageZipDistributable") {
                group = "compose desktop"
                description = "Create Windows portable ZIP for $appName"

                val releaseImage = tasks.named<AbstractCreateDistributableTask>("createReleaseDistributable")
                    .flatMap { it.destinationDir.dir(appName) }
                from(releaseImage) {
                    into(appName)
                }

                destinationDirectory.set(layout.buildDirectory.dir("distributions"))
                archiveFileName.set("$appName-windows-portable.zip")

                doLast {
                    println("Archive is ready at: ${archiveFile.get().asFile}")
                }
            }
        }
    }
}