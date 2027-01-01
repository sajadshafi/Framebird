import org.jetbrains.kotlin.gradle.dsl.JvmTarget

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
}

// Release builds pass the tag's version, e.g. -Pframebird.version=0.3.0 -Pframebird.build=12.
val appVersion = providers.gradleProperty("framebird.version").getOrElse("0.1.0")
val appBuild = providers.gradleProperty("framebird.build").getOrElse("1").toInt()

// The signing key belongs to the publisher and never to this repository.
val keystore = providers.environmentVariable("FRAMEBIRD_KEYSTORE").orNull

android {
    namespace = "com.birdscode.framebird"
    compileSdk = 36
    buildToolsVersion = "36.0.0"

    defaultConfig {
        applicationId = "dev.sajadshafi.framebird" // as registered in Google Play; can never change after release
        minSdk = 29
        targetSdk = 36
        versionCode = appBuild
        versionName = appVersion
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    }

    signingConfigs {
        if (keystore != null) {
            create("release") {
                storeFile = file(keystore)
                storePassword = providers.environmentVariable("FRAMEBIRD_KEYSTORE_PASSWORD").get()
                keyAlias = providers.environmentVariable("FRAMEBIRD_KEY_ALIAS").get()
                keyPassword = providers.environmentVariable("FRAMEBIRD_KEY_PASSWORD").get()
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
            signingConfig = signingConfigs.findByName("release") // unsigned without a key
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        compose = true
        buildConfig = true
    }

    androidResources {
        localeFilters += "en" // the app's only language; libraries bring dozens
    }

    packaging {
        resources.excludes += listOf("kotlin/**", "META-INF/*.version", "META-INF/**/*.kotlin_module", "DebugProbesKt.bin")
    }

    lint {
        warningsAsErrors = true
        // New library and SDK versions are adopted deliberately, not when lint hears of them.
        disable += setOf("GradleDependency", "NewerVersionAvailable", "AndroidGradlePluginVersion", "OldTargetApi")
    }
}

kotlin {
    compilerOptions {
        jvmTarget.set(JvmTarget.JVM_17)
        allWarningsAsErrors.set(true)
    }
}

dependencies {
    implementation(project(":core"))
    implementation(libs.coroutines.android)
    implementation(libs.androidx.core)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.compose)
    implementation(libs.androidx.datastore)
    implementation(libs.camera.camera2)
    implementation(libs.camera.lifecycle)
    implementation(platform(libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.material3)

    debugImplementation(libs.compose.ui.test.manifest)
    androidTestImplementation(platform(libs.compose.bom))
    androidTestImplementation(libs.compose.ui.test.junit4)
    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.rules)
    androidTestImplementation(libs.androidx.test.junit)
}
