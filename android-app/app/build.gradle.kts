plugins {
    id("com.android.application")
}

android {
    namespace = "com.tugou.adbfp"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.tugou.adbfp"
        minSdk = 25
        targetSdk = 34
        versionCode = 3
        versionName = "2.1.0"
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
    implementation("dev.rikka.shizuku:api:13.1.5")
    implementation("dev.rikka.shizuku:provider:13.1.5")
}