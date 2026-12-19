package com.example.psxvideoencoder.nativebridge

object NativePsxAvEnc {

    @Volatile
    var loadError: String? = null
        private set

    @Volatile
    var isLoaded: Boolean = false
        private set

    init {
        try {
            System.loadLibrary("psxavenc")
            isLoaded = true
            loadError = null
        } catch (t: UnsatisfiedLinkError) {
            isLoaded = false
            loadError = t.message ?: "Failed to load native library libpsxavenc.so"
        } catch (t: SecurityException) {
            isLoaded = false
            loadError = t.message ?: "Security error loading native library libpsxavenc.so"
        }
    }

    private fun unavailableError(stage: String): NativeErrorInfo =
        NativeErrorInfo(
            statusCode = NativeStatus.NATIVE_UNAVAILABLE.code,
            statusName = NativeStatus.NATIVE_UNAVAILABLE.name,
            stage = stage,
            frameIndex = -1,
            sectorIndex = -1,
            sysErrno = 0,
            ffmpegErr = 0,
            ffmpegText = "",
            message = loadError ?: "Native library libpsxavenc.so is not packaged in this build. Build FFmpeg per ABI via tools/build-ffmpeg-android.sh and compile with -PforceNativeBuild=true."
        )

    fun safeBuildInfo(): Result<String> {
        if (!isLoaded) {
            return Result.failure(IllegalStateException(loadError ?: "libpsxavenc.so not loaded"))
        }
        return try {
            Result.success(nativeBuildInfo())
        } catch (t: UnsatisfiedLinkError) {
            Result.failure(t)
        }
    }

    fun safeCancel() {
        if (!isLoaded) return
        try {
            nativeCancel()
        } catch (_: UnsatisfiedLinkError) {
            // Native library unavailable; caller already tracks service-level cancel flag.
        }
    }

    fun safeProbe(inFd: Int, nameHint: String?): ProbeOutcome {
        if (!isLoaded) {
            val err = unavailableError("probe")
            return ProbeOutcome(err.statusCode, err.statusName, null, err)
        }
        return try {
            nativeProbe(inFd, nameHint)
        } catch (t: UnsatisfiedLinkError) {
            val err = unavailableError("probe")
            ProbeOutcome(err.statusCode, err.statusName, null, err)
        }
    }

    fun safeValidate(options: EncodeOptions, probe: ProbeInfo?): ValidateOutcome {
        if (!isLoaded) {
            val err = unavailableError("validate")
            return ValidateOutcome(err.statusCode, err.statusName, null, err)
        }
        return try {
            nativeValidate(options, probe)
        } catch (t: UnsatisfiedLinkError) {
            val err = unavailableError("validate")
            ValidateOutcome(err.statusCode, err.statusName, null, err)
        }
    }

    fun safeRun(
        options: EncodeOptions,
        inFd: Int,
        nameHint: String?,
        outFd: Int,
        callbacks: EncodeCallbacks?
    ): RunOutcome {
        if (!isLoaded) {
            val err = unavailableError("run")
            return RunOutcome(err.statusCode, err.statusName, null, err)
        }
        return try {
            nativeRun(options, inFd, nameHint, outFd, callbacks)
        } catch (t: UnsatisfiedLinkError) {
            val err = unavailableError("run")
            RunOutcome(err.statusCode, err.statusName, null, err)
        }
    }

    fun safeVerify(fd: Int, format: Int, params: VerifyParams?): VerifyOutcome {
        if (!isLoaded) {
            val err = unavailableError("verify")
            return VerifyOutcome(err.statusCode, err.statusName, null, err)
        }
        return try {
            nativeVerify(fd, format, params)
        } catch (t: UnsatisfiedLinkError) {
            val err = unavailableError("verify")
            VerifyOutcome(err.statusCode, err.statusName, null, err)
        }
    }

    external fun nativeBuildInfo(): String
    external fun nativeCancel()
    external fun nativeProbe(inFd: Int, nameHint: String?): ProbeOutcome
    external fun nativeValidate(options: EncodeOptions, probe: ProbeInfo?): ValidateOutcome
    external fun nativeRun(
        options: EncodeOptions,
        inFd: Int,
        nameHint: String?,
        outFd: Int,
        callbacks: EncodeCallbacks?
    ): RunOutcome
    external fun nativeVerify(fd: Int, format: Int, params: VerifyParams?): VerifyOutcome
}
