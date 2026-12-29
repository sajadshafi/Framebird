import org.jetbrains.kotlin.gradle.dsl.JvmTarget

// Everything that needs no Android API: protocol, pairing, TLS, the session state
// machine and quality decisions. A plain JVM library, so its tests run on any computer
// and can talk to the desktop's real receiver.
plugins {
    alias(libs.plugins.kotlin.jvm)
}

java {
    sourceCompatibility = JavaVersion.VERSION_17
    targetCompatibility = JavaVersion.VERSION_17
}

kotlin {
    compilerOptions {
        jvmTarget.set(JvmTarget.JVM_17)
        allWarningsAsErrors.set(true)
    }
}

dependencies {
    api(libs.coroutines.core)
    testImplementation(libs.junit)
    testImplementation(libs.coroutines.test)
}

tasks.test {
    systemProperty("framebird.golden", rootDir.resolve("../docs/golden/messages.txt").path)
    // Set to framebird-receiver-probe.exe to include the tests against the desktop's receiver.
    val probe = providers.environmentVariable("FRAMEBIRD_RECEIVER_PROBE")
    probe.orNull?.let { systemProperty("framebird.probe", it) }
    inputs.file(rootDir.resolve("../docs/golden/messages.txt"))
    inputs.property("probe", probe.orElse(""))
    testLogging { events("failed", "skipped") }
}
