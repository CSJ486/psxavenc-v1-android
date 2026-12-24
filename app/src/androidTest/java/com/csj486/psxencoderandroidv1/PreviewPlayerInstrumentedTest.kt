package com.csj486.psxencoderandroidv1

import android.content.Context
import android.graphics.PixelFormat
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.media.ImageReader
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.EGLSurface
import android.opengl.GLES20
import android.os.Build
import android.os.ParcelFileDescriptor
import android.util.Log
import androidx.test.core.app.ApplicationProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.csj486.psxencoderandroidv1.data.BsCodec
import com.csj486.psxencoderandroidv1.data.EncodeOptions
import com.csj486.psxencoderandroidv1.data.PsxFormat
import com.csj486.psxencoderandroidv1.data.SelfTestGenerator
import com.csj486.psxencoderandroidv1.nativebridge.NativePsxAvEnc
import com.csj486.psxencoderandroidv1.preview.PreviewController
import com.csj486.psxencoderandroidv1.preview.PreviewManualConfig
import com.csj486.psxencoderandroidv1.preview.PreviewPlaybackState
import com.csj486.psxencoderandroidv1.preview.PreviewScaleMode
import com.csj486.psxencoderandroidv1.preview.PreviewSettings
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer

@RunWith(AndroidJUnit4::class)
class PreviewPlayerInstrumentedTest {

    private val tag = "PreviewInstrumentedTest"
    private fun context(): Context = ApplicationProvider.getApplicationContext()

    // -------------------------------------------------------------------------
    // 1. OpenGL ES 2.0 Offscreen Rendering & Shader Tests
    // -------------------------------------------------------------------------

    @Test
    fun glRenderingTestsEglContextShadersYuvUploadAndReadPixels() {
        val width = 160
        val height = 120

        // 1. Setup EGL 1.4 offscreen pbuffer surface
        val eglDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        assertTrue("eglGetDisplay failed", eglDisplay != EGL14.EGL_NO_DISPLAY)

        val major = IntArray(1)
        val minor = IntArray(1)
        assertTrue("eglInitialize failed", EGL14.eglInitialize(eglDisplay, major, 0, minor, 0))
        Log.i(tag, "EGL initialized: version ${major[0]}.${minor[0]}")

        val configAttribs = intArrayOf(
            EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
            EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
            EGL14.EGL_RED_SIZE, 8,
            EGL14.EGL_GREEN_SIZE, 8,
            EGL14.EGL_BLUE_SIZE, 8,
            EGL14.EGL_NONE
        )
        val configs = arrayOfNulls<EGLConfig>(1)
        val numConfigs = IntArray(1)
        assertTrue(
            "eglChooseConfig failed",
            EGL14.eglChooseConfig(eglDisplay, configAttribs, 0, configs, 0, 1, numConfigs, 0)
        )
        val config = configs[0] ?: throw AssertionError("No valid EGL config found")

        val pbufferAttribs = intArrayOf(
            EGL14.EGL_WIDTH, width,
            EGL14.EGL_HEIGHT, height,
            EGL14.EGL_NONE
        )
        val eglSurface = EGL14.eglCreatePbufferSurface(eglDisplay, config, pbufferAttribs, 0)
        assertTrue("eglCreatePbufferSurface failed", eglSurface != EGL14.EGL_NO_SURFACE)

        val contextAttribs = intArrayOf(
            EGL14.EGL_CONTEXT_CLIENT_VERSION, 2,
            EGL14.EGL_NONE
        )
        val eglContext = EGL14.eglCreateContext(eglDisplay, config, EGL14.EGL_NO_CONTEXT, contextAttribs, 0)
        assertTrue("eglCreateContext failed", eglContext != EGL14.EGL_NO_CONTEXT)

        assertTrue(
            "eglMakeCurrent failed",
            EGL14.eglMakeCurrent(eglDisplay, eglSurface, eglSurface, eglContext)
        )

        try {
            // 2. Query and inspect OpenGL environment
            val glVendor = GLES20.glGetString(GLES20.GL_VENDOR) ?: "Unknown"
            val glRenderer = GLES20.glGetString(GLES20.GL_RENDERER) ?: "Unknown"
            val glVersion = GLES20.glGetString(GLES20.GL_VERSION) ?: "Unknown"
            val isSoftwareRenderer = glRenderer.contains("SwiftShader", ignoreCase = true) ||
                glRenderer.contains("llvmpipe", ignoreCase = true) ||
                glRenderer.contains("software", ignoreCase = true)

            Log.i(tag, "GL_VENDOR: $glVendor")
            Log.i(tag, "GL_RENDERER: $glRenderer (Software/Emulated: $isSoftwareRenderer)")
            Log.i(tag, "GL_VERSION: $glVersion")

            // 3. Compile BT.601 YUV420P -> RGB Shader Program
            val vertShaderSrc = """
                attribute vec4 a_pos;
                attribute vec2 a_tex;
                varying vec2 v_tex;
                void main() {
                    gl_Position = a_pos;
                    v_tex = a_tex;
                }
            """.trimIndent()

            val fragShaderSrc = """
                precision mediump float;
                varying vec2 v_tex;
                uniform sampler2D u_y;
                uniform sampler2D u_u;
                uniform sampler2D u_v;
                void main() {
                    float y = texture2D(u_y, v_tex).r;
                    float u = texture2D(u_u, v_tex).r - 0.5;
                    float v = texture2D(u_v, v_tex).r - 0.5;
                    float r = y + 1.402 * v;
                    float g = y - 0.344136 * u - 0.714136 * v;
                    float b = y + 1.772 * u;
                    gl_FragColor = vec4(clamp(r, 0.0, 1.0), clamp(g, 0.0, 1.0), clamp(b, 0.0, 1.0), 1.0);
                }
            """.trimIndent()

            val program = createGlProgram(vertShaderSrc, fragShaderSrc)
            assertTrue("GL shader program creation failed", program != 0)
            GLES20.glUseProgram(program)

            val aPos = GLES20.glGetAttribLocation(program, "a_pos")
            val aTex = GLES20.glGetAttribLocation(program, "a_tex")
            val uY = GLES20.glGetUniformLocation(program, "u_y")
            val uU = GLES20.glGetUniformLocation(program, "u_u")
            val uV = GLES20.glGetUniformLocation(program, "u_v")

            // Quad geometry
            val quadVertices = floatArrayOf(
                -1f,  1f, 0f, 0f,
                -1f, -1f, 0f, 1f,
                 1f,  1f, 1f, 0f,
                 1f, -1f, 1f, 1f
            )
            val vertexBuffer = ByteBuffer.allocateDirect(quadVertices.size * 4)
                .order(ByteOrder.nativeOrder()).asFloatBuffer().put(quadVertices)
            vertexBuffer.position(0)

            val textures = IntArray(3)
            GLES20.glGenTextures(3, textures, 0)
            for (texId in textures) {
                GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, texId)
                GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_NEAREST)
                GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_NEAREST)
                GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE)
                GLES20.glTexParameteri(GLES20.GL_TEXTURE_2D, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE)
            }

            GLES20.glViewport(0, 0, width, height)
            val readBuf = ByteBuffer.allocateDirect(width * height * 4).order(ByteOrder.nativeOrder())

            // -------------------------------------------------------------
            // Test Frame 1: Black frame (Y=16, U=128, V=128)
            // -------------------------------------------------------------
            renderYuvFrame(textures, width, height, yVal = 16, uVal = 128, vVal = 128, aPos, aTex, uY, uU, uV, vertexBuffer)
            readBuf.position(0)
            GLES20.glReadPixels(0, 0, width, height, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, readBuf)
            val blackR = readBuf.get(0).toInt() and 0xFF
            val blackG = readBuf.get(1).toInt() and 0xFF
            val blackB = readBuf.get(2).toInt() and 0xFF
            Log.i(tag, "Black Frame RGB sample: ($blackR, $blackG, $blackB)")
            assertTrue("Expected near-black R < 35", blackR < 35)
            assertTrue("Expected near-black G < 35", blackG < 35)
            assertTrue("Expected near-black B < 35", blackB < 35)

            // -------------------------------------------------------------
            // Test Frame 2: White frame (Y=235, U=128, V=128)
            // -------------------------------------------------------------
            renderYuvFrame(textures, width, height, yVal = 235, uVal = 128, vVal = 128, aPos, aTex, uY, uU, uV, vertexBuffer)
            readBuf.position(0)
            GLES20.glReadPixels(0, 0, width, height, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, readBuf)
            val whiteR = readBuf.get(0).toInt() and 0xFF
            val whiteG = readBuf.get(1).toInt() and 0xFF
            val whiteB = readBuf.get(2).toInt() and 0xFF
            Log.i(tag, "White Frame RGB sample: ($whiteR, $whiteG, $whiteB)")
            assertTrue("Expected near-white R > 200", whiteR > 200)
            assertTrue("Expected near-white G > 200", whiteG > 200)
            assertTrue("Expected near-white B > 200", whiteB > 200)

            // -------------------------------------------------------------
            // Test Frame 3: Color Bars
            // Red bar: Y=81, U=90, V=240
            // -------------------------------------------------------------
            renderYuvFrame(textures, width, height, yVal = 81, uVal = 90, vVal = 240, aPos, aTex, uY, uU, uV, vertexBuffer)
            readBuf.position(0)
            GLES20.glReadPixels(0, 0, width, height, GLES20.GL_RGBA, GLES20.GL_UNSIGNED_BYTE, readBuf)
            val redR = readBuf.get(0).toInt() and 0xFF
            val redG = readBuf.get(1).toInt() and 0xFF
            val redB = readBuf.get(2).toInt() and 0xFF
            Log.i(tag, "Red Bar RGB sample: ($redR, $redG, $redB)")
            assertTrue("Expected high Red channel ($redR)", redR > 180)
            assertTrue("Expected low Green channel ($redG)", redG < 60)
            assertTrue("Expected low Blue channel ($redB)", redB < 60)

            // Clean up GL textures & program
            GLES20.glDeleteTextures(3, textures, 0)
            GLES20.glDeleteProgram(program)
        } finally {
            EGL14.eglMakeCurrent(eglDisplay, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
            EGL14.eglDestroySurface(eglDisplay, eglSurface)
            EGL14.eglDestroyContext(eglDisplay, eglContext)
            EGL14.eglTerminate(eglDisplay)
        }
    }

    private fun renderYuvFrame(
        textures: IntArray, width: Int, height: Int,
        yVal: Int, uVal: Int, vVal: Int,
        aPos: Int, aTex: Int, uY: Int, uU: Int, uV: Int, vertexBuffer: FloatBuffer
    ) {
        val yBuf = ByteBuffer.allocateDirect(width * height)
        for (i in 0 until width * height) yBuf.put(yVal.toByte())
        yBuf.position(0)

        val uvW = width / 2
        val uvH = height / 2
        val uBuf = ByteBuffer.allocateDirect(uvW * uvH)
        for (i in 0 until uvW * uvH) uBuf.put(uVal.toByte())
        uBuf.position(0)

        val vBuf = ByteBuffer.allocateDirect(uvW * uvH)
        for (i in 0 until uvW * uvH) vBuf.put(vVal.toByte())
        vBuf.position(0)

        // Upload Y
        GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, textures[0])
        GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, GLES20.GL_LUMINANCE, width, height, 0, GLES20.GL_LUMINANCE, GLES20.GL_UNSIGNED_BYTE, yBuf)
        GLES20.glUniform1i(uY, 0)

        // Upload U
        GLES20.glActiveTexture(GLES20.GL_TEXTURE1)
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, textures[1])
        GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, GLES20.GL_LUMINANCE, uvW, uvH, 0, GLES20.GL_LUMINANCE, GLES20.GL_UNSIGNED_BYTE, uBuf)
        GLES20.glUniform1i(uU, 1)

        // Upload V
        GLES20.glActiveTexture(GLES20.GL_TEXTURE2)
        GLES20.glBindTexture(GLES20.GL_TEXTURE_2D, textures[2])
        GLES20.glTexImage2D(GLES20.GL_TEXTURE_2D, 0, GLES20.GL_LUMINANCE, uvW, uvH, 0, GLES20.GL_LUMINANCE, GLES20.GL_UNSIGNED_BYTE, vBuf)
        GLES20.glUniform1i(uV, 2)

        vertexBuffer.position(0)
        GLES20.glVertexAttribPointer(aPos, 2, GLES20.GL_FLOAT, false, 16, vertexBuffer)
        GLES20.glEnableVertexAttribArray(aPos)

        vertexBuffer.position(2)
        GLES20.glVertexAttribPointer(aTex, 2, GLES20.GL_FLOAT, false, 16, vertexBuffer)
        GLES20.glEnableVertexAttribArray(aTex)

        GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)
        GLES20.glFinish()
    }

    private fun createGlProgram(vertexSrc: String, fragmentSrc: String): Int {
        val vert = compileShader(GLES20.GL_VERTEX_SHADER, vertexSrc)
        val frag = compileShader(GLES20.GL_FRAGMENT_SHADER, fragmentSrc)
        val prog = GLES20.glCreateProgram()
        GLES20.glAttachShader(prog, vert)
        GLES20.glAttachShader(prog, frag)
        GLES20.glLinkProgram(prog)
        val linkStatus = IntArray(1)
        GLES20.glGetProgramiv(prog, GLES20.GL_LINK_STATUS, linkStatus, 0)
        if (linkStatus[0] == 0) {
            val log = GLES20.glGetProgramInfoLog(prog)
            GLES20.glDeleteProgram(prog)
            throw RuntimeException("Program link failed: $log")
        }
        return prog
    }

    private fun compileShader(type: Int, src: String): Int {
        val shader = GLES20.glCreateShader(type)
        GLES20.glShaderSource(shader, src)
        GLES20.glCompileShader(shader)
        val status = IntArray(1)
        GLES20.glGetShaderiv(shader, GLES20.GL_COMPILE_STATUS, status, 0)
        if (status[0] == 0) {
            val log = GLES20.glGetShaderInfoLog(shader)
            GLES20.glDeleteShader(shader)
            throw RuntimeException("Shader compilation failed: $log")
        }
        return shader
    }

    // -------------------------------------------------------------------------
    // 2. Android AudioTrack MODE_STREAM & DirectByteBuffer Streaming
    // -------------------------------------------------------------------------

    @Test
    fun audioTrackStreamingLifecycleAndPlaybackHeadProgression() {
        val sampleRate = 44100
        val channels = 2
        val channelConfig = AudioFormat.CHANNEL_OUT_STEREO
        val audioFormat = AudioFormat.ENCODING_PCM_16BIT

        val minBufSize = AudioTrack.getMinBufferSize(sampleRate, channelConfig, audioFormat)
        assertTrue("getMinBufferSize must be > 0", minBufSize > 0)
        val bufferSize = (minBufSize * 2).coerceAtLeast(8192)

        val audioTrack = AudioTrack.Builder()
            .setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
                    .build()
            )
            .setAudioFormat(
                AudioFormat.Builder()
                    .setEncoding(audioFormat)
                    .setSampleRate(sampleRate)
                    .setChannelMask(channelConfig)
                    .build()
            )
            .setBufferSizeInBytes(bufferSize)
            .setTransferMode(AudioTrack.MODE_STREAM)
            .build()

        assertNotNull("AudioTrack failed to initialize", audioTrack)
        assertEquals(AudioTrack.STATE_INITIALIZED, audioTrack.state)

        try {
            // Generate 0.5s of 440 Hz test sine wave into DirectByteBuffer
            val numFrames = sampleRate / 2
            val bytesTotal = numFrames * channels * 2
            val directBuf = ByteBuffer.allocateDirect(bytesTotal).order(ByteOrder.nativeOrder())
            for (i in 0 until numFrames) {
                val s = (Math.sin(2.0 * Math.PI * 440.0 * i / sampleRate) * 16000.0).toInt().toShort()
                directBuf.putShort(s)
                directBuf.putShort(s)
            }
            directBuf.position(0)

            // Start playback
            audioTrack.play()
            assertEquals(AudioTrack.PLAYSTATE_PLAYING, audioTrack.playState)

            // Stream chunks
            val chunkSize = 4096
            var written = 0
            while (directBuf.hasRemaining()) {
                val toWrite = minOf(directBuf.remaining(), chunkSize)
                val ret = audioTrack.write(directBuf, toWrite, AudioTrack.WRITE_BLOCKING)
                assertTrue("AudioTrack.write must write bytes", ret > 0)
                written += ret
            }
            assertEquals(bytesTotal, written)

            // Verify playback head advances
            Thread.sleep(150)
            val headPos = audioTrack.playbackHeadPosition
            Log.i(tag, "AudioTrack playback head position: $headPos frames")
            assertTrue("Expected playback head > 0 after streaming", headPos > 0)

            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
                val underruns = audioTrack.underrunCount
                Log.i(tag, "AudioTrack underrun count: $underruns")
            }

            // Pause
            audioTrack.pause()
            assertEquals(AudioTrack.PLAYSTATE_PAUSED, audioTrack.playState)

            // Resume
            audioTrack.play()
            assertEquals(AudioTrack.PLAYSTATE_PLAYING, audioTrack.playState)

            // Stop
            audioTrack.stop()
            assertEquals(AudioTrack.PLAYSTATE_STOPPED, audioTrack.playState)
        } finally {
            audioTrack.release()
        }
    }

    // -------------------------------------------------------------------------
    // 3. PSX Preview Controller Playback Integration with Deterministic Fixtures
    // -------------------------------------------------------------------------

    @Test
    fun previewControllerIntegrationWithSyntheticStrcdAndAdpFixtures() {
        val controller = PreviewController(
            context = context(),
            onNoisyOrFocusLoss = {},
            onFocusGainResume = {},
            onLog = { msg -> Log.d(tag, "[ControllerLog] $msg") }
        )

        val dir = context().cacheDir
        val y4mFile = File(dir, "it_prev_${System.nanoTime()}.y4m")
        val strFile = File(dir, "it_prev_${System.nanoTime()}.str")
        val wavFile = File(dir, "it_prev_tone_${System.nanoTime()}.wav")
        val adpFile = File(dir, "it_prev_adp_${System.nanoTime()}.adp")

        try {
            // Test 3A: Empty/Nonexistent media open handling
            val invalidInfo = controller.openFd(-1, "missing.str", PreviewManualConfig())
            assertFalse("Expected invalid fd to fail", invalidInfo.ok)
            assertNotNull(invalidInfo.error)

            if (!NativePsxAvEnc.isLoaded) {
                Log.w(tag, "libpsxavenc.so is not bundled in this test environment; verified graceful fallbacks.")
                return
            }

            // 1. Generate and encode STRCD fixture
            SelfTestGenerator.generateMovingPatternY4m(y4mFile, width = 160, height = 128, frameCount = 15, fpsNum = 15, fpsDen = 1)
            val encRes = ParcelFileDescriptor.open(y4mFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(
                    strFile,
                    ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
                ).use { outPfd ->
                    NativePsxAvEnc.safeEncodeFd(
                        inPfd.fd, outPfd.fd, y4mFile.name,
                        EncodeOptions(format = PsxFormat.STRCD, width = 160, height = 128, fpsNum = 15, fpsDen = 1, cdSpeed = 2),
                        strFile.name, null
                    )
                }
            }
            assertTrue("STRCD encode failed: ${encRes.message}", encRes.isOk)

            // 2. Open STRCD in PreviewController
            val strInfo = ParcelFileDescriptor.open(strFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                controller.openFd(pfd.fd, strFile.name, PreviewManualConfig())
            }
            assertTrue("Expected STRCD open to succeed: ${strInfo.error}", strInfo.ok)
            assertTrue("Expected video stream", strInfo.hasVideo)
            assertEquals(160, strInfo.width)
            assertEquals(128, strInfo.height)

            // 3. Start STRCD preview playback
            val started = controller.start(
                strInfo,
                PreviewSettings(scaleMode = PreviewScaleMode.FIT, audioOnly = false, performanceMode = false),
                volume = 1.0f,
                muted = false
            )
            assertTrue("Expected preview playback start", started)

            // 4. Poll statistics
            Thread.sleep(100)
            val stats = controller.pollStats()
            Log.i(
                tag,
                "Preview playback stats: state=${stats.state}, pos=${stats.positionMs}ms, " +
                    "srcFps=${stats.sourceFps}, decFps=${stats.decodedFps}, presFps=${stats.presentedFps}, " +
                    "decMs=${stats.decodeTimeMs}, renMs=${stats.renderTimeMs}, dropped=${stats.framesDropped}, " +
                    "surface=${stats.surfaceStatus}, egl=${stats.eglStatus}, dec=${stats.decoderStatus}, " +
                    "renderer=${stats.glRenderer}"
            )
            assertTrue(
                "State must be READY, PLAYING, OPENED, WAITING_FOR_SURFACE, or COMPLETED (was ${stats.state})",
                stats.state == PreviewPlaybackState.READY ||
                    stats.state == PreviewPlaybackState.PLAYING ||
                    stats.state == PreviewPlaybackState.OPENED ||
                    stats.state == PreviewPlaybackState.WAITING_FOR_SURFACE ||
                    stats.state == PreviewPlaybackState.COMPLETED
            )

            // 5. Pause, resume, stop
            controller.pause()
            controller.resume(strInfo.hasAudio)
            controller.stop()

            // 6. Generate and encode ADP audio fixture
            SelfTestGenerator.writeSineWav(wavFile, sampleRate = 37800, channels = 2, durationSec = 1.0, freqHz = 440.0)
            val adpRes = ParcelFileDescriptor.open(wavFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(
                    adpFile,
                    ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
                ).use { outPfd ->
                    NativePsxAvEnc.safeEncodeFd(
                        inPfd.fd, outPfd.fd, wavFile.name,
                        EncodeOptions(format = PsxFormat.ADP, audioFrequency = 37800, audioChannels = 2, audioBitDepth = 4),
                        adpFile.name, null
                    )
                }
            }
            assertTrue("ADP encode failed: ${adpRes.message}", adpRes.isOk)

            // 7. Open ADP in PreviewController
            val adpInfo = ParcelFileDescriptor.open(adpFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                controller.openFd(pfd.fd, adpFile.name, PreviewManualConfig())
            }
            assertTrue("Expected ADP open to succeed: ${adpInfo.error}", adpInfo.ok)
            assertTrue("Expected audio stream", adpInfo.hasAudio)
            assertEquals(37800, adpInfo.sampleRate)
            assertEquals(2, adpInfo.channels)

            // 8. Start ADP preview audio playback
            val adpStarted = controller.start(
                adpInfo,
                PreviewSettings(scaleMode = PreviewScaleMode.FIT, audioOnly = true, performanceMode = false),
                volume = 0.8f,
                muted = false
            )
            assertTrue("Expected ADP playback start", adpStarted)

            Thread.sleep(150)
            val adpStats = controller.pollStats()
            Log.i(tag, "ADP playback stats: state=${adpStats.state}, audioBytes=${adpStats.audioBufferBytes}")
            controller.stop()
        } finally {
            controller.release()
            y4mFile.delete()
            strFile.delete()
            wavFile.delete()
            adpFile.delete()
        }
    }

    // -------------------------------------------------------------------------
    // 4. Synthetic FOREST.STR-equivalent STRCD Regression & Negative BS Tests
    //    NOTE: Uses a synthetic fixture generated via SelfTestGenerator — NOT
    //    the user's original FOREST.STR asset.
    // -------------------------------------------------------------------------

    @Test
    fun previewSyntheticForestEquivalentStrcdRegressionAndNegativeBsTest() {
        if (!NativePsxAvEnc.isLoaded) {
            Log.w(tag, "Skipping native regression test: libpsxavenc.so not loaded.")
            return
        }

        val controller = PreviewController(
            context = context(),
            onNoisyOrFocusLoss = {},
            onFocusGainResume = {},
            onLog = { msg -> Log.d(tag, "[RegressionLog] $msg") }
        )

        val dir = context().cacheDir
        val y4mFile = File(dir, "it_forest_synth_${System.nanoTime()}.y4m")
        val strFile = File(dir, "FOREST_synth_${System.nanoTime()}.str")
        val badBsFile = File(dir, "it_bad_bs9_${System.nanoTime()}.str")
        val corruptFile = File(dir, "it_corrupt_${System.nanoTime()}.str")
        var reader: ImageReader? = null

        try {
            // 4A. Corrupt tiny file must fail cleanly without crashing
            corruptFile.writeBytes(byteArrayOf(0x00, 0xFF.toByte(), 0x12, 0x34, 0x56, 0x78))
            val corruptInfo = ParcelFileDescriptor.open(corruptFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                controller.openFd(pfd.fd, corruptFile.name, PreviewManualConfig())
            }
            assertFalse("Corrupt file should be rejected", corruptInfo.ok)
            assertTrue("Corrupt file should report an error message", corruptInfo.error.isNotBlank())

            // 4B. Synthetic STRCD sector with unsupported BS version 9 must reject cleanly
            val sector = ByteArray(2352)
            // Mode 2 CD sync pattern
            sector[0] = 0x00
            for (i in 1..10) sector[i] = 0xFF.toByte()
            sector[11] = 0x00
            // Subheader at offset 16 (file=1, ch=1, submode=0x62 VIDEO|EOR, coding=0)
            sector[16] = 0x01; sector[17] = 0x01; sector[18] = 0x62; sector[19] = 0x00
            sector[20] = 0x01; sector[21] = 0x01; sector[22] = 0x62; sector[23] = 0x00
            // STR video chunk header at payload offset 24
            val p = 24
            sector[p + 0] = 0x60; sector[p + 1] = 0x01 // magic 0x0160
            sector[p + 2] = 0x01; sector[p + 3] = 0x80.toByte() // type 0x8001
            sector[p + 4] = 0x00; sector[p + 5] = 0x00 // chunk index 0
            sector[p + 6] = 0x01; sector[p + 7] = 0x00 // chunk count 1
            sector[p + 8] = 0x01; sector[p + 9] = 0x00 // frame_no = 1
            sector[p + 12] = 0x20; sector[p + 13] = 0x00 // bytes used
            sector[p + 16] = 0x40; sector[p + 17] = 0x01 // width 320
            sector[p + 18] = 0xF0.toByte(); sector[p + 19] = 0x00 // height 240
            // Mirror BS header with unsupported version 9 (offset +22..+23)
            sector[p + 20] = 0x08; sector[p + 21] = 0x00
            sector[p + 22] = 0x00; sector[p + 23] = 0x38
            sector[p + 24] = 0x02; sector[p + 25] = 0x00
            sector[p + 26] = 0x09; sector[p + 27] = 0x00 // unsupported bs_ver = 9
            // Payload BS header at +32
            sector[p + 32] = 0x08; sector[p + 33] = 0x00
            sector[p + 34] = 0x00; sector[p + 35] = 0x38
            sector[p + 36] = 0x02; sector[p + 37] = 0x00
            sector[p + 38] = 0x09; sector[p + 39] = 0x00
            badBsFile.writeBytes(sector)

            val badBsInfo = ParcelFileDescriptor.open(badBsFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                controller.openFd(pfd.fd, badBsFile.name, PreviewManualConfig())
            }
            if (badBsInfo.ok) {
                // If demuxer opens header, playback must report a decoder/BS error rather than silent black screen
                val started = controller.start(badBsInfo, PreviewSettings(), 1.0f, false)
                if (started) {
                    Thread.sleep(150)
                    val badStats = controller.pollStats()
                    Log.i(tag, "BS v9 stats: state=${badStats.state}, stage=${badStats.failureStage}, err=${badStats.lastError}")
                    assertTrue(
                        "Expected ERROR or error message for unsupported BS v9",
                        badStats.state == PreviewPlaybackState.ERROR ||
                            badStats.failureStage.contains("BS", ignoreCase = true) ||
                            badStats.decoderErrors > 0 ||
                            badStats.lastError.isNotBlank()
                    )
                    controller.stop()
                }
            } else {
                Log.i(tag, "BS v9 rejected on open: stage=${badBsInfo.failureStage}, err=${badBsInfo.error}")
                assertTrue(badBsInfo.error.isNotBlank())
            }

            // 4C. Synthetic FOREST-equivalent 320x240 @ 24fps STRCD playback check
            SelfTestGenerator.generateMovingPatternY4m(y4mFile, width = 320, height = 240, frameCount = 24, fpsNum = 24, fpsDen = 1)
            val encRes = ParcelFileDescriptor.open(y4mFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(
                    strFile,
                    ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
                ).use { outPfd ->
                    NativePsxAvEnc.safeEncodeFd(
                        inPfd.fd, outPfd.fd, y4mFile.name,
                        EncodeOptions(format = PsxFormat.STRCD, width = 320, height = 240, fpsNum = 24, fpsDen = 1, cdSpeed = 2),
                        strFile.name, null
                    )
                }
            }
            assertTrue("Synthetic STRCD encode failed: ${encRes.message}", encRes.isOk)

            val strInfo = ParcelFileDescriptor.open(strFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                controller.openFd(pfd.fd, strFile.name, PreviewManualConfig())
            }
            assertTrue("Synthetic FOREST-equivalent STRCD open failed: ${strInfo.error}", strInfo.ok)
            assertEquals(320, strInfo.width)
            assertEquals(240, strInfo.height)

            reader = ImageReader.newInstance(320, 240, PixelFormat.RGBA_8888, 2)
            controller.setSurface(reader.surface)

            assertTrue(
                "Expected synthetic STRCD playback to start",
                controller.start(strInfo, PreviewSettings(scaleMode = PreviewScaleMode.FIT), 1.0f, false)
            )
            Thread.sleep(350)
            val stats = controller.pollStats()
            Log.i(
                tag,
                "Synthetic FOREST_synth.STR stats: state=${stats.state}, pos=${stats.positionMs}ms, " +
                    "framesDec=${stats.framesDecoded}, framesRen=${stats.framesRendered}, dropped=${stats.framesDropped}, " +
                    "srcFps=${stats.sourceFps}, decFps=${stats.decodedFps}, presFps=${stats.presentedFps}, " +
                    "avgFrameMs=${stats.avgFrameTimeMs}, maxFrameMs=${stats.maxFrameTimeMs}, " +
                    "surface=${stats.surfaceStatus}, egl=${stats.eglStatus}, renderer=${stats.glRenderer}, err=${stats.lastError}"
            )
            assertTrue("Expected at least 1 decoded frame on synthetic 320x240 STRCD", stats.framesDecoded > 0)
            controller.pause()
            controller.resume(strInfo.hasAudio)
            Thread.sleep(100)
            controller.stop()
        } finally {
            controller.setSurface(null)
            reader?.close()
            controller.release()
            y4mFile.delete()
            strFile.delete()
            badBsFile.delete()
            corruptFile.delete()
        }
    }

    // -------------------------------------------------------------------------
    // 5. Surface Detach / Reattach Stress Loop (5 cycles)
    // -------------------------------------------------------------------------

    @Test
    fun previewSurfaceDetachAndReattachStressLifecycle() {
        if (!NativePsxAvEnc.isLoaded) {
            Log.w(tag, "Skipping surface stress test: libpsxavenc.so not loaded.")
            return
        }

        val controller = PreviewController(
            context = context(),
            onNoisyOrFocusLoss = {},
            onFocusGainResume = {},
            onLog = { msg -> Log.d(tag, "[SurfaceStress] $msg") }
        )

        val dir = context().cacheDir
        val y4mFile = File(dir, "it_surf_stress_${System.nanoTime()}.y4m")
        val strFile = File(dir, "it_surf_stress_${System.nanoTime()}.str")
        val readers = mutableListOf<ImageReader>()

        try {
            SelfTestGenerator.generateMovingPatternY4m(y4mFile, width = 160, height = 128, frameCount = 30, fpsNum = 24, fpsDen = 1)
            val encRes = ParcelFileDescriptor.open(y4mFile, ParcelFileDescriptor.MODE_READ_ONLY).use { inPfd ->
                ParcelFileDescriptor.open(
                    strFile,
                    ParcelFileDescriptor.MODE_READ_WRITE or ParcelFileDescriptor.MODE_CREATE or ParcelFileDescriptor.MODE_TRUNCATE
                ).use { outPfd ->
                    NativePsxAvEnc.safeEncodeFd(
                        inPfd.fd, outPfd.fd, y4mFile.name,
                        EncodeOptions(format = PsxFormat.STRCD, width = 160, height = 128, fpsNum = 24, fpsDen = 1, cdSpeed = 2),
                        strFile.name, null
                    )
                }
            }
            assertTrue("Encode failed: ${encRes.message}", encRes.isOk)

            val strInfo = ParcelFileDescriptor.open(strFile, ParcelFileDescriptor.MODE_READ_ONLY).use { pfd ->
                controller.openFd(pfd.fd, strFile.name, PreviewManualConfig())
            }
            assertTrue("Open failed: ${strInfo.error}", strInfo.ok)

            val firstReader = ImageReader.newInstance(160, 128, PixelFormat.RGBA_8888, 4)
            readers.add(firstReader)
            controller.setSurface(firstReader.surface)
            assertTrue(controller.start(strInfo, PreviewSettings(), 1.0f, true))

            var activeReader = firstReader
            for (cycle in 1..5) {
                Thread.sleep(60)
                try { activeReader.acquireLatestImage()?.close() } catch (_: Throwable) {}
                controller.setSurface(null)
                Thread.sleep(50)
                val lostStats = controller.pollStats()
                Log.i(tag, "Stress cycle $cycle detach: state=${lostStats.state}, surfaceLost=${lostStats.surfaceLost}, status=${lostStats.surfaceStatus}, egl=${lostStats.eglStatus}, err=${lostStats.lastError}")

                val nextReader = ImageReader.newInstance(160, 128, PixelFormat.RGBA_8888, 4)
                readers.add(nextReader)
                activeReader = nextReader
                controller.setSurface(nextReader.surface)
                controller.reattachSurface()
                Thread.sleep(100)
                try { activeReader.acquireLatestImage()?.close() } catch (_: Throwable) {}
                val backStats = controller.pollStats()
                Log.i(tag, "Stress cycle $cycle reattach: state=${backStats.state}, surfaceLost=${backStats.surfaceLost}, status=${backStats.surfaceStatus}, egl=${backStats.eglStatus}, stage=${backStats.failureStage}, dec=${backStats.framesDecoded}, ren=${backStats.framesRendered}, err=${backStats.lastError}")
                assertFalse(
                    "surfaceLost should clear after reattaching valid surface (cycle $cycle): state=${backStats.state}, status=${backStats.surfaceStatus}, egl=${backStats.eglStatus}, stage=${backStats.failureStage}, err=${backStats.lastError}",
                    backStats.surfaceLost
                )
                assertTrue(
                    "Player must not enter ERROR after surface recreation (cycle $cycle): ${backStats.lastError}",
                    backStats.state != PreviewPlaybackState.ERROR
                )
            }
            controller.stop()
        } finally {
            controller.setSurface(null)
            readers.forEach { it.close() }
            controller.release()
            y4mFile.delete()
            strFile.delete()
        }
    }
}
