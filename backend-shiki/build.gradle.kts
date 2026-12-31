plugins {
    alias(libs.plugins.kotlinMultiplatform)
    alias(libs.plugins.androidMultiplatformKotlinLibrary)
    alias(libs.plugins.apollo)
}

apollo {
    service("ShikiApp") {
        srcDir("src/commonMain/graphql")
        schemaFiles.from(rootProject.file("composeApp/src/commonMain/graphql/shared/schema.graphqls"))
        packageName.set("org.application.shikiapp.generated.shikiapp")
        codegenModels.set("responseBased")
        issueSeverity("DeprecatedUsage", "ignore")
        generateApolloMetadata = false
        generateOptionalOperationVariables = false
    }
}

kotlin {
    jvmToolchain(25)

    android {
        namespace = "org.application.shikiapp.backend.shiki"
        minSdk = 26
        compileSdk {
            version = release(37) {
                minorApiLevel = 2
            }
        }
        compilerOptions {
            jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_25)
        }
    }

    jvm()
    iosArm64()
    iosSimulatorArm64()

    sourceSets {
        commonMain {
            dependencies {
                api(projects.composeApp)

                implementation(libs.compose.resources)
                implementation(libs.compose.ui.text)

                implementation(libs.apollo.api)
                implementation(libs.kotlinx.coroutines.core)

                implementation(libs.androidx.paging.compose)
                implementation(libs.ksoup)
            }
        }
    }
}