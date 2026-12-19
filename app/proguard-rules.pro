# Keep JNI bridge, native methods, and callback types invoked from C (B6)
-keep class com.example.psxvideoencoder.nativebridge.** { *; }
-keepclasseswithmembernames,includedescriptorclasses class com.example.psxvideoencoder.nativebridge.** {
    native <methods>;
}
-keepclassmembers class com.example.psxvideoencoder.nativebridge.** {
    <init>(...);
    void onProgress(...);
    void onLog(...);
}
