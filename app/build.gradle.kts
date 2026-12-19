plugins {
  alias(libs.plugins.android.application)
}

val supportedAbis = listOf("arm64-v8a", "armeabi-v7a", "x86", "x86_64")
val ffmpegRoot = file("src/main/cpp/ffmpeg-android")
val hasAllFfmpegAbis = supportedAbis.all { abi ->
  file("$ffmpegRoot/$abi/lib/libavformat.a").exists()
}
val enableNativeBuild = hasAllFfmpegAbis || project.hasProperty("forceNativeBuild")

android {
  namespace = "com.example"
  compileSdk = 36

  if (enableNativeBuild) {
    ndkVersion = "30.0.16248370"
  }

  defaultConfig {
    applicationId = "com.aistudio.psxvideoencoder.m8q4tv"
    minSdk = 24
    targetSdk = 36
    versionCode = 1
    versionName = "1.0"

    testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    buildConfigField("boolean", "NATIVE_BUILD_ENABLED", enableNativeBuild.toString())

    if (enableNativeBuild) {
      ndk {
        abiFilters += supportedAbis
      }
      externalNativeBuild {
        cmake {
          arguments += listOf(
            "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON",
            "-DPSXAVENC_UPSTREAM_COMMIT=510b11ba44725037ce0b8ab043819fab6b16a33c"
          )
          cFlags += listOf("-std=c11", "-O2", "-Werror=implicit-function-declaration")
        }
      }
    }
  }

  // Do not remove or modify these signingConfigs. They are necessary for building, installing,
  // and updating Android apps in AI Studio.
  signingConfigs {
    create("release") {
      val keystorePath = System.getenv("KEYSTORE_PATH") ?: "${rootDir}/my-upload-key.jks"
      storeFile = file(keystorePath)
      storePassword = System.getenv("STORE_PASSWORD")
      keyAlias = "upload"
      keyPassword = System.getenv("KEY_PASSWORD")
    }
    create("debugConfig") {
      storeFile = file("${rootDir}/debug.keystore")
      storePassword = "android"
      keyAlias = "androiddebugkey"
      keyPassword = "android"
    }
  }

  buildTypes {
    release {
      isCrunchPngs = false
      isMinifyEnabled = false
      proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
      // Do not remove or modify this signingConfig assignment. It is necessary for Android apps in
      // AI Studio.
      signingConfig = signingConfigs.getByName("release")
    }
    debug {
      // Do not remove or modify this signingConfig assignment. It is necessary for Android apps in
      // AI Studio.
      signingConfig = signingConfigs.getByName("debugConfig")
    }
  }

  compileOptions {
    sourceCompatibility = JavaVersion.VERSION_17
    targetCompatibility = JavaVersion.VERSION_17
  }

  kotlin {
    compilerOptions {
      jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17)
    }
  }

  buildFeatures {
    viewBinding = true
    buildConfig = true
  }

  if (enableNativeBuild) {
    externalNativeBuild {
      cmake {
        path = file("src/main/cpp/CMakeLists.txt")
        version = "3.22.1"
      }
    }
  }

  testOptions {
    unitTests {
      isIncludeAndroidResources = true
    }
  }

  dependenciesInfo {
    includeInApk = false
    includeInBundle = true
  }
}

dependencies {
  implementation(libs.androidx.core.ktx)
  implementation(libs.androidx.appcompat)
  implementation(libs.google.material)
  implementation(libs.androidx.activity.ktx)
  implementation(libs.androidx.constraintlayout)
  implementation(libs.androidx.lifecycle.runtime.ktx)
  implementation(libs.androidx.lifecycle.viewmodel.ktx)
  implementation(libs.androidx.lifecycle.service)
  implementation(libs.kotlinx.coroutines.android)
  implementation(libs.kotlinx.coroutines.core)

  testImplementation(libs.junit)
  testImplementation(libs.androidx.core)
  testImplementation(libs.androidx.junit)
  testImplementation(libs.kotlinx.coroutines.test)
  testImplementation(libs.robolectric)

  androidTestImplementation(libs.androidx.junit)
  androidTestImplementation(libs.androidx.runner)
  androidTestImplementation(libs.androidx.espresso.core)
  androidTestImplementation(libs.kotlinx.coroutines.test)
}
