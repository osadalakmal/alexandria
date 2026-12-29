import org.jetbrains.compose.desktop.application.dsl.TargetFormat

plugins {
    id("org.jetbrains.kotlin.jvm")
    id("org.jetbrains.kotlin.plugin.compose")
    id("org.jetbrains.compose")
}

kotlin {
    jvmToolchain(17)
}

dependencies {
    implementation(project(":shared"))
    implementation(compose.desktop.currentOs)
    implementation(compose.material3)
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-swing:1.9.0")
}

// Builds libbookend_adept.so for the host directly with g++: no CMake, no NDK, just the
// same JNI bridge and vendored libgourou/pugixml/uPDFParser sources the Android build
// uses (see app/src/main/cpp/CMakeLists.txt), compiled against the JDK's own jni.h instead
// of the Android NDK's.
val cppRoot = rootProject.file("app/src/main/cpp")
val nativeOutDir = layout.buildDirectory.dir("native").get().asFile
val nativeLib = File(nativeOutDir, "libbookend_adept.so")

val buildNativeLib = tasks.register<Exec>("buildNativeLib") {
    group = "build"
    description = "Compiles libbookend_adept.so for the host via g++."

    val javaHome = System.getenv("JAVA_HOME") ?: System.getProperty("java.home")
    val gourouSrc = fileTree(cppRoot.resolve("third_party/libgourou/src")) { include("*.cpp") }
    val updfSrc = fileTree(cppRoot.resolve("third_party/uPDFParser/src")) { include("*.cpp") }

    inputs.dir(cppRoot)
    outputs.file(nativeLib)
    doFirst { nativeOutDir.mkdirs() }

    commandLine(buildList {
        add("g++"); add("-std=c++14"); add("-fPIC"); add("-shared"); add("-O2")
        add("-I$javaHome/include"); add("-I$javaHome/include/linux")
        add("-I${cppRoot.resolve("third_party/libgourou/include")}")
        add("-I${cppRoot.resolve("third_party/pugixml/src")}")
        add("-I${cppRoot.resolve("third_party/uPDFParser/include")}")
        add(cppRoot.resolve("android_client.cpp").path)
        add(cppRoot.resolve("adept_jni.cpp").path)
        addAll(gourouSrc.files.map { it.path })
        add(cppRoot.resolve("third_party/pugixml/src/pugixml.cpp").path)
        addAll(updfSrc.files.map { it.path })
        add("-o"); add(nativeLib.path)
    })
}

tasks.matching { it.name == "run" }.configureEach { dependsOn(buildNativeLib) }

compose.desktop {
    application {
        mainClass = "com.osadalakmal.bookend.desktop.MainKt"
        jvmArgs += listOf("-Djava.library.path=${nativeOutDir.path}")
        nativeDistributions {
            targetFormats(TargetFormat.Deb, TargetFormat.AppImage)
            packageName = "bookend"
            packageVersion = "0.1.0"
        }
    }
}
