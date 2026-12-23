# Keep JNI bridge, native methods, and callback types invoked from C (B6)
-keep class com.csj486.psxencoderandroidv1.nativebridge.** { *; }
-keepclasseswithmembernames,includedescriptorclasses class com.csj486.psxencoderandroidv1.nativebridge.** {
    native <methods>;
}
-keepclassmembers class com.csj486.psxencoderandroidv1.nativebridge.** {
    <init>(...);
    void onProgress(...);
    void onLog(...);
}
