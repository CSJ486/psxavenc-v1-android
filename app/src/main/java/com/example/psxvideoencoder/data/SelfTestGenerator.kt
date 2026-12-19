package com.example.psxvideoencoder.data

import java.io.BufferedOutputStream
import java.io.File
import java.io.FileOutputStream
import java.nio.charset.StandardCharsets

/**
 * Generates a deterministic moving-pattern Y4M clip (160x120, I420 planar) for A12 self-test
 * and V4 instrumentation tests. Contains zero sleeps or mock results.
 */
object SelfTestGenerator {

    fun generateMovingPatternY4m(
        outFile: File,
        width: Int = 160,
        height: Int = 120,
        frameCount: Int = 30,
        fpsNum: Int = 15,
        fpsDen: Int = 1
    ): File {
        require(width > 0 && width % 2 == 0)
        require(height > 0 && height % 2 == 0)
        require(frameCount > 0)

        outFile.parentFile?.mkdirs()
        val ySize = width * height
        val uvWidth = width / 2
        val uvHeight = height / 2
        val uvSize = uvWidth * uvHeight
        val yPlane = ByteArray(ySize)
        val uPlane = ByteArray(uvSize)
        val vPlane = ByteArray(uvSize)
        val header = "YUV4MPEG2 W$width H$height F$fpsNum:$fpsDen Ip A1:1 C420\n"
            .toByteArray(StandardCharsets.US_ASCII)
        val frameMarker = "FRAME\n".toByteArray(StandardCharsets.US_ASCII)

        BufferedOutputStream(FileOutputStream(outFile)).use { bos ->
            bos.write(header)
            for (f in 0 until frameCount) {
                bos.write(frameMarker)
                val barX = (f * 5) % width
                val barY = (f * 3) % height
                for (y in 0 until height) {
                    val rowOff = y * width
                    val dy = kotlin.math.abs(y - barY)
                    for (x in 0 until width) {
                        val dx = kotlin.math.abs(x - barX)
                        val luma = if (dx < 14 && dy < 14) {
                            220
                        } else {
                            32 + (((x + f * 4) + (y + f * 2)) % 140)
                        }
                        yPlane[rowOff + x] = luma.toByte()
                    }
                }
                val uVal = (90 + (f * 3) % 80).toByte()
                val vVal = (170 - (f * 2) % 80).toByte()
                for (i in 0 until uvSize) {
                    uPlane[i] = uVal
                    vPlane[i] = vVal
                }
                bos.write(yPlane)
                bos.write(uPlane)
                bos.write(vPlane)
            }
            bos.flush()
        }
        return outFile
    }
}
