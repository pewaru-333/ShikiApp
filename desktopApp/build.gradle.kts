import org.jetbrains.compose.desktop.application.dsl.TargetFormat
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
val isWindows = providers.systemProperty("os.name")
    .get()
    .startsWith("Windows", ignoreCase = true)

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
    implementation(compose.desktop.currentOs)

    implementation(libs.kotlinx.coroutines.swing)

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

            from("files/codecs/windows") {
                into("windows-x64/codecs")
            }

            listOf("windows-x64", "linux-x64").forEach { target ->
                val platform = target.substringBefore('-')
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

        buildTypes.release.proguard {
            isEnabled = false
        }

        nativeDistributions {
            packageName = appName
            packageVersion = providers.gradleProperty("APP_VERSION_NAME")
                .map { it.removePrefix("alpha-").substringBefore('-') }
                .get()

            appResourcesRootDir.fileProvider(stageProductResources.map(Sync::getDestinationDir))

            if (isWindows) {
                targetFormats(TargetFormat.Exe)
            }

            modules(
                "java.instrument",
                "java.management",
                "java.net.http",
                "jdk.httpserver",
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

                val releaseImage = tasks.named<AbstractJPackageTask>("createReleaseDistributable").flatMap { it.destinationDir.dir(appName) }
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