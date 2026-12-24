plugins {
  alias(libs.plugins.android.application)
  alias(libs.plugins.kotlin.compose)
}

val supportedAbis = listOf("arm64-v8a", "armeabi-v7a", "x86", "x86_64")
val ffmpegRoot = file(System.getenv("FFMPEG_ROOT") ?: "${rootDir}/.build/ffmpeg")
val hasAllFfmpegAbis = supportedAbis.all { abi ->
  file("$ffmpegRoot/$abi/lib/libavformat.a").exists()
}
val usePrebuiltJniLibs = project.hasProperty("usePrebuiltJniLibs") && !project.hasProperty("forceNativeBuild")
val enableNativeBuild = !usePrebuiltJniLibs && (hasAllFfmpegAbis || project.hasProperty("forceNativeBuild"))
val nativePackagingEnabled = enableNativeBuild || usePrebuiltJniLibs

if (usePrebuiltJniLibs) {
  supportedAbis.forEach { abi ->
    val prebuilt = file("src/main/jniLibs/$abi/libpsxavenc.so")
    if (!prebuilt.exists() || prebuilt.length() <= 0L) {
      throw GradleException(
        "Missing prebuilt native library at ${prebuilt.path} while -PusePrebuiltJniLibs=true is set."
      )
    }
  }
}

android {
  namespace = "com.csj486.psxencoderandroidv1"
  compileSdk = 36

  if (enableNativeBuild) {
    ndkVersion = "30.0.16248370"
  }

  defaultConfig {
    applicationId = "com.csj486.psxencoderandroidv1"
    minSdk = 23
    targetSdk = 28
    versionCode = 2
    versionName = "2.0"

    testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
    buildConfigField("boolean", "NATIVE_BUILD_ENABLED", nativePackagingEnabled.toString())
    buildConfigField("String", "UPSTREAM_REPO", "\"https://github.com/John-Spier/psxavenc-adp\"")
    buildConfigField("String", "UPSTREAM_COMMIT", "\"d014a2f322238f31ae46304f37f6dc69241372a6\"")
    buildConfigField("String", "FFMPEG_VERSION", "\"8.0.1\"")

    if (nativePackagingEnabled) {
      ndk {
        abiFilters += supportedAbis
      }
    }
    if (enableNativeBuild) {
      externalNativeBuild {
        cmake {
          arguments += listOf(
            "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON",
            "-DFFMPEG_ROOT=${ffmpegRoot.absolutePath}",
            "-DPSXAVENC_UPSTREAM_COMMIT=d014a2f322238f31ae46304f37f6dc69241372a6"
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
    compose = true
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

  lint {
    // targetSdk = 28 is explicitly pinned for this project (sideload/legacy build, not Play Store).
    disable += "ExpiredTargetSdkVersion"
  }
}

dependencies {
  implementation(libs.androidx.core.ktx)
  implementation(libs.androidx.appcompat)
  // Core Holo Dark screens use classic Views; AboutActivity uses Jetpack Compose Material 3.
  implementation(libs.androidx.activity.ktx)
  implementation(libs.androidx.activity.compose)
  implementation(platform(libs.androidx.compose.bom))
  implementation(libs.androidx.compose.ui)
  implementation(libs.androidx.compose.ui.graphics)
  implementation(libs.androidx.compose.ui.tooling.preview)
  implementation(libs.androidx.compose.material3)
  implementation(libs.androidx.compose.material.icons.extended)
  implementation(libs.androidx.constraintlayout)
  implementation(libs.androidx.lifecycle.runtime.ktx)
  implementation(libs.androidx.lifecycle.runtime.compose)
  implementation(libs.androidx.lifecycle.viewmodel.ktx)
  implementation(libs.androidx.lifecycle.viewmodel.compose)
  implementation(libs.androidx.lifecycle.service)
  implementation(libs.kotlinx.coroutines.android)
  implementation(libs.kotlinx.coroutines.core)

  debugImplementation(libs.androidx.compose.ui.tooling)
  debugImplementation(libs.androidx.compose.ui.test.manifest)

  testImplementation(libs.junit)
  testImplementation(libs.androidx.core)
  testImplementation(libs.androidx.junit)
  testImplementation(libs.kotlinx.coroutines.test)
  testImplementation(libs.robolectric)
  testImplementation(platform(libs.androidx.compose.bom))
  testImplementation(libs.androidx.compose.ui.test.junit4)

  androidTestImplementation(libs.androidx.junit)
  androidTestImplementation(libs.androidx.runner)
  androidTestImplementation(libs.androidx.espresso.core)
  androidTestImplementation(libs.kotlinx.coroutines.test)
  androidTestImplementation(platform(libs.androidx.compose.bom))
  androidTestImplementation(libs.androidx.compose.ui.test.junit4)
}
