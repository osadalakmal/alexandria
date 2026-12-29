plugins {
    id("org.jetbrains.kotlin.jvm")
}

kotlin {
    jvmToolchain(17)
}

dependencies {
    implementation("com.squareup.okhttp3:okhttp:4.12.0")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-core:1.9.0")
    // Android provides its own org.json classes at runtime (so :app only needed this for
    // tests); plain desktop/JVM has nothing built in, so :shared needs the real artifact.
    implementation("org.json:json:20240303")

    testImplementation("junit:junit:4.13.2")
}

tasks.test {
    useJUnit()
}
