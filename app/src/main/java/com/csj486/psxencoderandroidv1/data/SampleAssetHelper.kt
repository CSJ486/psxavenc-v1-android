package com.csj486.psxencoderandroidv1.data

import android.content.Context
import android.net.Uri
import java.io.File
import java.io.FileOutputStream

/**
 * Extracts the bundled 5-second uncompressed sample video (SAMPLE.AVI:
 * rawvideo I420 320x240 @ 24 fps + pcm_s16le 44.1 kHz stereo) from assets/
 * into app cache so Encoder and Preview can open it with a real seekable FD.
 */
object SampleAssetHelper {
    const val SAMPLE_VIDEO_ASSET_NAME = "SAMPLE.AVI"
    private const val SAMPLES_DIR = "samples"

    fun extractSampleVideo(context: Context): File {
        val dir = File(context.cacheDir, SAMPLES_DIR).apply { mkdirs() }
        val target = File(dir, SAMPLE_VIDEO_ASSET_NAME)
        val expectedSize = runCatching {
            context.assets.openFd(SAMPLE_VIDEO_ASSET_NAME).use { it.length }
        }.getOrDefault(-1L)

        if (target.exists() && target.length() > 0L && (expectedSize <= 0L || target.length() == expectedSize)) {
            return target
        }

        val tmp = File(dir, "$SAMPLE_VIDEO_ASSET_NAME.tmp")
        try {
            context.assets.open(SAMPLE_VIDEO_ASSET_NAME).use { input ->
                FileOutputStream(tmp).use { output ->
                    val buffer = ByteArray(256 * 1024)
                    while (true) {
                        val read = input.read(buffer)
                        if (read < 0) break
                        if (read > 0) output.write(buffer, 0, read)
                    }
                    output.flush()
                    output.fd.sync()
                }
            }
            if (target.exists()) target.delete()
            if (!tmp.renameTo(target)) {
                tmp.copyTo(target, overwrite = true)
                tmp.delete()
            }
        } catch (t: Throwable) {
            tmp.delete()
            throw t
        }
        return target
    }

    fun sampleVideoUri(context: Context): Uri = Uri.fromFile(extractSampleVideo(context))
}
