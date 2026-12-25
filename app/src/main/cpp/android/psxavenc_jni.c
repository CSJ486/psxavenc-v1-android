#include "psxavenc_api.h"
#include "psxavenc_log.h"
#include "psxavenc_preview.h"

#include <android/native_window_jni.h>
#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	JavaVM *vm;
	jobject callback;
	jmethodID on_progress_mid;
	jmethodID on_log_mid;
} jni_cb_ctx_t;

static JNIEnv *attach_env(JavaVM *vm, bool *did_attach) {
	JNIEnv *env = NULL;
	*did_attach = false;
	if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) == JNI_OK) {
		return env;
	}
	if ((*vm)->AttachCurrentThread(vm, &env, NULL) == JNI_OK) {
		*did_attach = true;
		return env;
	}
	return NULL;
}

static void jni_progress_cb(const psxavenc_progress_t *p, void *ud) {
	jni_cb_ctx_t *ctx = (jni_cb_ctx_t *)ud;
	if (!ctx || !ctx->callback || !ctx->on_progress_mid) return;
	bool attached = false;
	JNIEnv *env = attach_env(ctx->vm, &attached);
	if (!env) return;

	jstring stage = (*env)->NewStringUTF(env, p->stage);
	(*env)->CallVoidMethod(env, ctx->callback, ctx->on_progress_mid,
	                       (jlong)p->bytes_read, (jlong)p->bytes_written,
	                       (jlong)p->frames_written, (jlong)p->sectors_written,
	                       (jdouble)p->avg_qscale, (jdouble)p->elapsed_sec,
	                       (jdouble)p->media_sec, (jdouble)p->total_duration_sec,
	                       (jint)p->progress_percent, stage);
	if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
	if (stage) (*env)->DeleteLocalRef(env, stage);
	if (attached) (*ctx->vm)->DetachCurrentThread(ctx->vm);
}

static void jni_log_cb(int level, const char *msg, void *ud) {
	jni_cb_ctx_t *ctx = (jni_cb_ctx_t *)ud;
	if (!ctx || !ctx->callback || !ctx->on_log_mid) return;
	bool attached = false;
	JNIEnv *env = attach_env(ctx->vm, &attached);
	if (!env) return;

	jstring jmsg = (*env)->NewStringUTF(env, msg ? msg : "");
	(*env)->CallVoidMethod(env, ctx->callback, ctx->on_log_mid, (jint)level, jmsg);
	if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
	if (jmsg) (*env)->DeleteLocalRef(env, jmsg);
	if (attached) (*ctx->vm)->DetachCurrentThread(ctx->vm);
}

static void get_str_into(JNIEnv *env, jstring s, char *dst, size_t dst_size) {
	if (!dst || dst_size == 0) return;
	dst[0] = '\0';
	if (!s) return;
	const char *c = (*env)->GetStringUTFChars(env, s, NULL);
	if (!c) return;
	snprintf(dst, dst_size, "%s", c);
	(*env)->ReleaseStringUTFChars(env, s, c);
}

static jstring jni_get_build_info_json(JNIEnv *env, jclass clazz) {
	(void)clazz;
	char buf[1024];
	psxavenc_get_build_info_json(buf, sizeof(buf));
	return (*env)->NewStringUTF(env, buf);
}

static jstring jni_get_converter_caps_json(JNIEnv *env, jclass clazz) {
	(void)clazz;
	char buf[2048];
	psxavenc_get_converter_caps_json(buf, sizeof(buf));
	return (*env)->NewStringUTF(env, buf);
}

static void jni_cancel(JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	psxavenc_cancel();
}

static jstring jni_probe_fd(JNIEnv *env, jclass clazz, jint fd, jstring nameHint) {
	(void)clazz;
	char hint[128];
	get_str_into(env, nameHint, hint, sizeof(hint));
	psxavenc_probe_t probe;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_probe_fd(fd, hint[0] ? hint : "input.bin", &probe, &err);
	char json[1536];
	snprintf(json, sizeof(json),
	         "{\"status\":\"%s\",\"error\":\"%s\",\"container\":\"%s\",\"durationSec\":%.3f,"
	         "\"bitRate\":%lld,\"streamCount\":%d,\"hasVideo\":%s,\"videoStreamIndex\":%d,"
	         "\"videoCodec\":\"%s\",\"width\":%d,\"height\":%d,\"fpsNum\":%d,\"fpsDen\":%d,"
	         "\"hasAudio\":%s,\"audioStreamIndex\":%d,\"audioCodec\":\"%s\","
	         "\"sampleRate\":%d,\"channels\":%d,\"audioBitRate\":%lld,\"loopPointMs\":%d}",
	         psxavenc_status_name(st), err.message, probe.container, probe.duration_sec,
	         (long long)probe.bit_rate, probe.stream_count, probe.has_video ? "true" : "false",
	         probe.video_stream_index, probe.video_codec, probe.width, probe.height,
	         probe.fps_num, probe.fps_den, probe.has_audio ? "true" : "false",
	         probe.audio_stream_index, probe.audio_codec, probe.sample_rate, probe.channels,
	         (long long)probe.audio_bit_rate, probe.loop_point_ms);
	return (*env)->NewStringUTF(env, json);
}

static jstring jni_compute_plan_json(JNIEnv *env, jclass clazz,
                                     jint format, jint bsCodec, jint w, jint h,
                                     jint fpsNum, jint fpsDen, jint cdSpeed,
                                     jint freq, jint ch, jint bits,
                                     jint xaFile, jint xaChan, jint interleave,
                                     jint loopMs, jint strVidId, jint strAudId,
                                     jint align, jint flags,
                                     jint hasVideo, jint hasAudio, jstring outName) {
	(void)clazz;
	psxavenc_options_t opts;
	psxavenc_default_options(format, &opts);
	opts.bs_codec = bsCodec;
	opts.video_width = w; opts.video_height = h;
	opts.fps_num = fpsNum; opts.fps_den = fpsDen; opts.cd_speed = cdSpeed;
	opts.audio_frequency = freq; opts.audio_channels = ch; opts.audio_bit_depth = bits;
	opts.xa_file = xaFile; opts.xa_channel = xaChan; opts.audio_interleave = interleave;
	opts.audio_loop_ms = loopMs; opts.str_video_id = strVidId; opts.str_audio_id = strAudId;
	opts.alignment = align; opts.flags = flags;
	get_str_into(env, outName, opts.output_name, sizeof(opts.output_name));

	psxavenc_plan_t plan;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_compute_plan(&opts, hasVideo, hasAudio, &plan, &err);

	char json[2048];
	snprintf(json, sizeof(json),
	         "{\"status\":\"%s\",\"error\":\"%s\",\"supported\":%s,"
	         "\"sectorSize\":%d,\"interleave\":%d,\"audioSectors\":%d,\"videoSectors\":%d,"
	         "\"frameSectorBudget\":%.2f,\"summary\":\"%s\",\"cmdline\":\"%s\"}",
	         psxavenc_status_name(st), err.message, plan.supported ? "true" : "false",
	         plan.sector_size, plan.interleave, plan.audio_sectors_per_block,
	         plan.video_sectors_per_block, plan.frame_sector_budget,
	         plan.summary, plan.equivalent_cmdline);
	return (*env)->NewStringUTF(env, json);
}

static jstring jni_encode_fd(JNIEnv *env, jclass clazz,
                             jint inFd, jint outFd, jstring nameHint,
                             jint format, jint bsCodec, jint w, jint h,
                             jint fpsNum, jint fpsDen, jint cdSpeed,
                             jint freq, jint ch, jint bits,
                             jint xaFile, jint xaChan, jint interleave,
                             jint loopMs, jint strVidId, jint strAudId,
                             jint align, jint flags,
                             jint prefAud, jint prefVid,
                             jstring swrOpts, jstring swsOpts, jstring outName,
                             jobject callback) {
	(void)clazz;
	psxavenc_options_t opts;
	psxavenc_default_options(format, &opts);
	opts.bs_codec = bsCodec;
	opts.video_width = w; opts.video_height = h;
	opts.fps_num = fpsNum; opts.fps_den = fpsDen; opts.cd_speed = cdSpeed;
	opts.audio_frequency = freq; opts.audio_channels = ch; opts.audio_bit_depth = bits;
	opts.xa_file = xaFile; opts.xa_channel = xaChan; opts.audio_interleave = interleave;
	opts.audio_loop_ms = loopMs; opts.str_video_id = strVidId; opts.str_audio_id = strAudId;
	opts.alignment = align; opts.flags = flags;
	opts.preferred_audio_stream = prefAud;
	opts.preferred_video_stream = prefVid;
	get_str_into(env, swrOpts, opts.swresample_options, sizeof(opts.swresample_options));
	get_str_into(env, swsOpts, opts.swscale_options, sizeof(opts.swscale_options));
	get_str_into(env, outName, opts.output_name, sizeof(opts.output_name));

	char hint[128];
	get_str_into(env, nameHint, hint, sizeof(hint));

	jni_cb_ctx_t cbctx;
	memset(&cbctx, 0, sizeof(cbctx));
	if (callback) {
		(*env)->GetJavaVM(env, &cbctx.vm);
		cbctx.callback = (*env)->NewGlobalRef(env, callback);
		jclass cbcls = (*env)->GetObjectClass(env, callback);
		cbctx.on_progress_mid = (*env)->GetMethodID(env, cbcls, "onProgress", "(JJJJDDDDILjava/lang/String;)V");
		cbctx.on_log_mid = (*env)->GetMethodID(env, cbcls, "onLog", "(ILjava/lang/String;)V");
		(*env)->DeleteLocalRef(env, cbcls);
	}

	psxavenc_progress_t stats;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_run_fd(inFd, outFd, hint[0] ? hint : "input.bin", &opts,
	                                       callback ? jni_progress_cb : NULL,
	                                       callback ? jni_log_cb : NULL,
	                                       callback ? &cbctx : NULL,
	                                       &stats, &err);

	if (cbctx.callback) (*env)->DeleteGlobalRef(env, cbctx.callback);

	char json[1536];
	snprintf(json, sizeof(json),
	         "{\"status\":\"%s\",\"stage\":\"%s\",\"message\":\"%s\","
	         "\"bytesWritten\":%lld,\"framesWritten\":%lld,\"sectorsWritten\":%lld,"
	         "\"avgQscale\":%.2f,\"elapsedSec\":%.3f}",
	         psxavenc_status_name(st), err.stage, err.message,
	         (long long)stats.bytes_written, (long long)stats.frames_written,
	         (long long)stats.sectors_written, stats.avg_qscale, stats.elapsed_sec);
	return (*env)->NewStringUTF(env, json);
}

static jstring jni_verify_fd(JNIEnv *env, jclass clazz,
                             jint inFd, jint format, jint w, jint h,
                             jint align, jboolean checkEcc) {
	(void)clazz;
	psxavenc_verify_t rep;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_verify_fd(inFd, format, w, h, align, checkEcc ? 1 : 0, &rep, &err);
	char json[5600];
	snprintf(json, sizeof(json),
	         "{\"status\":\"%s\",\"error\":\"%s\",\"passed\":%s,"
	         "\"errorCount\":%d,\"warningCount\":%d,\"fileSize\":%lld,"
	         "\"totalSectors\":%lld,\"videoSectors\":%lld,\"audioSectors\":%lld,"
	         "\"videoFrames\":%lld,\"bsVersion\":%d,\"width\":%d,\"height\":%d,"
	         "\"sampleRate\":%d,\"channels\":%d,\"bitsPerSample\":%d,"
	         "\"edcErrors\":%lld,\"eccErrors\":%lld,\"formatName\":\"%s\","
	         "\"summary\":\"%s\",\"issues\":%s}",
	         psxavenc_status_name(st), err.message, rep.passed ? "true" : "false",
	         rep.error_count, rep.warning_count, (long long)rep.file_size,
	         (long long)rep.total_sectors, (long long)rep.video_sectors,
	         (long long)rep.audio_sectors, (long long)rep.video_frames,
	         rep.bs_version, rep.width, rep.height, rep.sample_rate, rep.channels,
	         rep.bits_per_sample, (long long)rep.edc_errors, (long long)rep.ecc_errors,
	         rep.format_name, rep.summary, rep.issues_json[0] ? rep.issues_json : "[]");
	return (*env)->NewStringUTF(env, json);
}

static jstring jni_probe_psx_fd(JNIEnv *env, jclass clazz, jint inFd, jint formatHint,
                                jint fallbackRate, jint fallbackCh, jint fallbackInterleave) {
	(void)clazz;
	psxavenc_psx_probe_t probe;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_probe_psx_fd(inFd, formatHint, fallbackRate, fallbackCh, fallbackInterleave, &probe, &err);
	char json[1536];
	snprintf(json, sizeof(json),
	         "{\"status\":\"%s\",\"error\":\"%s\",\"detectedFormat\":%d,\"formatName\":\"%s\","
	         "\"bsVersion\":%d,\"hasVideo\":%s,\"hasAudio\":%s,"
	         "\"width\":%d,\"height\":%d,\"fpsNum\":%d,\"fpsDen\":%d,"
	         "\"sampleRate\":%d,\"channels\":%d,\"bitsPerSample\":%d,"
	         "\"sectorSize\":%d,\"interleave\":%d,\"fileSize\":%lld,"
	         "\"totalSectors\":%lld,\"durationSec\":%.3f,\"summary\":\"%s\"}",
	         psxavenc_status_name(st), err.message, probe.detected_format, probe.format_name,
	         probe.bs_version, probe.has_video ? "true" : "false", probe.has_audio ? "true" : "false",
	         probe.width, probe.height, probe.fps_num, probe.fps_den,
	         probe.sample_rate, probe.channels, probe.bits_per_sample,
	         probe.sector_size, probe.interleave, (long long)probe.file_size,
	         (long long)probe.total_sectors, probe.duration_sec, probe.summary);
	return (*env)->NewStringUTF(env, json);
}

static jstring jni_convert_fd(JNIEnv *env, jclass clazz,
                              jint inFd, jint outFd, jint psxFormat,
                              jstring container, jstring vCodec, jstring aCodec,
                              jint extractMode, jint targetW, jint targetH,
                              jint targetFpsNum, jint targetFpsDen,
                              jint sampleRate, jint channels,
                              jint vBitrateKbps, jint aBitrateKbps, jint quality,
                              jint selXaCh, jint selStrId,
                              jint fbRate, jint fbCh, jint fbIlv,
                              jint fbW, jint fbH, jint fbSbsAlign,
                              jobject callback) {
	(void)clazz;
	psxavenc_convert_options_t opts;
	psxavenc_default_convert_options(&opts);
	opts.psx_format = psxFormat;
	get_str_into(env, container, opts.output_container, sizeof(opts.output_container));
	get_str_into(env, vCodec, opts.video_codec, sizeof(opts.video_codec));
	get_str_into(env, aCodec, opts.audio_codec, sizeof(opts.audio_codec));
	opts.extract_mode = extractMode;
	opts.target_width = targetW; opts.target_height = targetH;
	opts.target_fps_num = targetFpsNum; opts.target_fps_den = targetFpsDen;
	opts.audio_sample_rate = sampleRate; opts.audio_channels = channels;
	opts.video_bitrate_kbps = vBitrateKbps; opts.audio_bitrate_kbps = aBitrateKbps;
	opts.quality_level = quality;
	opts.selected_xa_channel = selXaCh; opts.selected_str_id = selStrId;
	opts.fallback_sample_rate = fbRate; opts.fallback_channels = fbCh;
	opts.fallback_interleave = fbIlv; opts.fallback_width = fbW;
	opts.fallback_height = fbH; opts.fallback_sbs_align = fbSbsAlign;

	jni_cb_ctx_t cbctx;
	memset(&cbctx, 0, sizeof(cbctx));
	if (callback) {
		(*env)->GetJavaVM(env, &cbctx.vm);
		cbctx.callback = (*env)->NewGlobalRef(env, callback);
		jclass cbcls = (*env)->GetObjectClass(env, callback);
		cbctx.on_progress_mid = (*env)->GetMethodID(env, cbcls, "onProgress", "(JJJJDDDDILjava/lang/String;)V");
		cbctx.on_log_mid = (*env)->GetMethodID(env, cbcls, "onLog", "(ILjava/lang/String;)V");
		(*env)->DeleteLocalRef(env, cbcls);
	}

	psxavenc_progress_t stats;
	psxavenc_error_t err;
	psxavenc_status_t st = psxavenc_convert_fd(inFd, outFd, &opts,
	                                           callback ? jni_progress_cb : NULL,
	                                           callback ? jni_log_cb : NULL,
	                                           callback ? &cbctx : NULL,
	                                           &stats, &err);
	if (cbctx.callback) (*env)->DeleteGlobalRef(env, cbctx.callback);

	char json[1536];
	snprintf(json, sizeof(json),
	         "{\"status\":\"%s\",\"stage\":\"%s\",\"message\":\"%s\","
	         "\"bytesWritten\":%lld,\"framesWritten\":%lld,\"elapsedSec\":%.3f}",
	         psxavenc_status_name(st), err.stage, err.message,
	         (long long)stats.bytes_written, (long long)stats.frames_written, stats.elapsed_sec);
	return (*env)->NewStringUTF(env, json);
}

static psx_preview_t *as_preview(jlong handle) {
	return handle != 0 ? (psx_preview_t *)(intptr_t)handle : NULL;
}

static jlong jni_create_preview(JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	psx_preview_t *p = psx_preview_create();
	return (jlong)(intptr_t)p;
}

static jstring jni_open_preview(JNIEnv *env, jclass clazz,
                                jlong handle, jint fd, jstring nameHint,
                                jint formatHint, jint manualRate, jint manualCh,
                                jint manualIlv, jint manualW, jint manualH,
                                jint manualSbsAlign) {
	(void)clazz;
	psx_preview_t *p = as_preview(handle);
	if (!p) {
		return (*env)->NewStringUTF(env, "{\"ok\":false,\"error\":\"Preview handle is null\"}");
	}
	char hint[160];
	get_str_into(env, nameHint, hint, sizeof(hint));
	psx_preview_open_opts_t opts;
	memset(&opts, 0, sizeof(opts));
	opts.format_hint = formatHint;
	opts.manual_sample_rate = manualRate;
	opts.manual_channels = manualCh;
	opts.manual_interleave = manualIlv;
	opts.manual_width = manualW;
	opts.manual_height = manualH;
	opts.manual_sbs_align = manualSbsAlign;

	(void)psx_preview_open_fd(p, fd, hint[0] ? hint : "media", &opts);
	char json[3072];
	psx_preview_get_info_json(p, json, sizeof(json));
	return (*env)->NewStringUTF(env, json);
}

static jstring jni_get_preview_info(JNIEnv *env, jclass clazz, jlong handle) {
	(void)clazz;
	psx_preview_t *p = as_preview(handle);
	if (!p) {
		return (*env)->NewStringUTF(env, "{\"ok\":false,\"error\":\"Preview handle is null\"}");
	}
	char json[3072];
	psx_preview_get_info_json(p, json, sizeof(json));
	return (*env)->NewStringUTF(env, json);
}

static jint jni_start_preview(JNIEnv *env, jclass clazz, jlong handle) {
	(void)env; (void)clazz;
	return (jint)psx_preview_start(as_preview(handle));
}

static jint jni_pause_preview(JNIEnv *env, jclass clazz, jlong handle) {
	(void)env; (void)clazz;
	return (jint)psx_preview_pause(as_preview(handle));
}

static jint jni_resume_preview(JNIEnv *env, jclass clazz, jlong handle) {
	(void)env; (void)clazz;
	return (jint)psx_preview_resume(as_preview(handle));
}

static jint jni_stop_preview(JNIEnv *env, jclass clazz, jlong handle) {
	(void)env; (void)clazz;
	return (jint)psx_preview_stop(as_preview(handle));
}

static jint jni_seek_preview(JNIEnv *env, jclass clazz, jlong handle, jlong targetMs) {
	(void)env; (void)clazz;
	return (jint)psx_preview_seek(as_preview(handle), (int64_t)targetMs);
}

static void jni_set_preview_volume(JNIEnv *env, jclass clazz, jlong handle, jfloat volume, jboolean muted) {
	(void)env; (void)clazz;
	psx_preview_set_volume(as_preview(handle), (float)volume, muted ? true : false);
}

static jlong jni_get_preview_position(JNIEnv *env, jclass clazz, jlong handle) {
	(void)env; (void)clazz;
	return (jlong)psx_preview_get_position_ms(as_preview(handle));
}

static jstring jni_get_preview_statistics(JNIEnv *env, jclass clazz, jlong handle) {
	(void)clazz;
	psx_preview_t *p = as_preview(handle);
	if (!p) {
		return (*env)->NewStringUTF(env, "{\"state\":\"IDLE\"}");
	}
	char json[2048];
	psx_preview_get_stats_json(p, json, sizeof(json));
	return (*env)->NewStringUTF(env, json);
}

static void jni_cancel_preview(JNIEnv *env, jclass clazz, jlong handle) {
	(void)env; (void)clazz;
	psx_preview_cancel(as_preview(handle));
}

static void jni_release_preview(JNIEnv *env, jclass clazz, jlong handle) {
	(void)env; (void)clazz;
	psx_preview_t *p = as_preview(handle);
	if (p) psx_preview_destroy(p);
}

static void jni_set_preview_surface(JNIEnv *env, jclass clazz, jlong handle, jobject surface) {
	(void)clazz;
	psx_preview_t *p = as_preview(handle);
	if (!p) return;
	if (!surface) {
		psx_preview_set_window(p, NULL);
		return;
	}
	ANativeWindow *win = ANativeWindow_fromSurface(env, surface);
	psx_preview_set_window(p, win);
	if (win) ANativeWindow_release(win);
}

static void jni_set_preview_options(JNIEnv *env, jclass clazz, jlong handle,
                                    jint scaleMode, jboolean audioOnly, jboolean perfMode) {
	(void)env; (void)clazz;
	psx_preview_set_options(as_preview(handle), (int)scaleMode,
	                        audioOnly ? true : false, perfMode ? true : false);
}

static jint jni_read_preview_audio(JNIEnv *env, jclass clazz, jlong handle,
                                   jobject directBuf, jint maxBytes) {
	(void)clazz;
	psx_preview_t *p = as_preview(handle);
	if (!p || !directBuf || maxBytes <= 0) return -1;
	void *addr = (*env)->GetDirectBufferAddress(env, directBuf);
	jlong cap = (*env)->GetDirectBufferCapacity(env, directBuf);
	if (!addr || cap < (jlong)maxBytes) return -1;
	return (jint)psx_preview_read_audio_pcm(p, (uint8_t *)addr, (int)maxBytes);
}

static void jni_set_preview_audio_delay_ms(JNIEnv *env, jclass clazz, jlong handle, jlong delayMs) {
	(void)env; (void)clazz;
	psx_preview_set_audio_delay_ms(as_preview(handle), (int64_t)delayMs);
}

static const JNINativeMethod NATIVE_METHODS[] = {
	{ "nativeGetBuildInfoJson", "()Ljava/lang/String;", (void *)jni_get_build_info_json },
	{ "nativeGetConverterCapsJson", "()Ljava/lang/String;", (void *)jni_get_converter_caps_json },
	{ "nativeCancel", "()V", (void *)jni_cancel },
	{ "nativeProbeFd", "(ILjava/lang/String;)Ljava/lang/String;", (void *)jni_probe_fd },
	{ "nativeComputePlanJson", "(IIIIIIIIIIIIIIIIIIIILjava/lang/String;)Ljava/lang/String;", (void *)jni_compute_plan_json },
	{ "nativeEncodeFd", "(IILjava/lang/String;IIIIIIIIIIIIIIIIIIIILjava/lang/String;Ljava/lang/String;Ljava/lang/String;Lcom/csj486/psxencoderandroidv1/nativebridge/NativeProgressCallback;)Ljava/lang/String;", (void *)jni_encode_fd },
	{ "nativeVerifyFd", "(IIIIIZ)Ljava/lang/String;", (void *)jni_verify_fd },
	{ "nativeProbePsxFd", "(IIIII)Ljava/lang/String;", (void *)jni_probe_psx_fd },
	{ "nativeConvertFd", "(IIILjava/lang/String;Ljava/lang/String;Ljava/lang/String;IIIIIIIIIIIIIIIIIILcom/csj486/psxencoderandroidv1/nativebridge/NativeProgressCallback;)Ljava/lang/String;", (void *)jni_convert_fd },
	{ "nativeCreatePreview", "()J", (void *)jni_create_preview },
	{ "nativeOpenPreview", "(JILjava/lang/String;IIIIIII)Ljava/lang/String;", (void *)jni_open_preview },
	{ "nativeGetPreviewInfo", "(J)Ljava/lang/String;", (void *)jni_get_preview_info },
	{ "nativeStartPreview", "(J)I", (void *)jni_start_preview },
	{ "nativePausePreview", "(J)I", (void *)jni_pause_preview },
	{ "nativeResumePreview", "(J)I", (void *)jni_resume_preview },
	{ "nativeStopPreview", "(J)I", (void *)jni_stop_preview },
	{ "nativeSeekPreview", "(JJ)I", (void *)jni_seek_preview },
	{ "nativeSetPreviewVolume", "(JFZ)V", (void *)jni_set_preview_volume },
	{ "nativeGetPreviewPosition", "(J)J", (void *)jni_get_preview_position },
	{ "nativeGetPreviewStatistics", "(J)Ljava/lang/String;", (void *)jni_get_preview_statistics },
	{ "nativeCancelPreview", "(J)V", (void *)jni_cancel_preview },
	{ "nativeReleasePreview", "(J)V", (void *)jni_release_preview },
	{ "nativeSetPreviewSurface", "(JLandroid/view/Surface;)V", (void *)jni_set_preview_surface },
	{ "nativeSetPreviewOptions", "(JIZZ)V", (void *)jni_set_preview_options },
	{ "nativeReadPreviewAudio", "(JLjava/nio/ByteBuffer;I)I", (void *)jni_read_preview_audio },
	{ "nativeSetPreviewAudioDelayMs", "(JJ)V", (void *)jni_set_preview_audio_delay_ms }
};

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *reserved) {
	(void)reserved;
	JNIEnv *env = NULL;
	if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) {
		return JNI_ERR;
	}
	jclass cls = (*env)->FindClass(env, "com/csj486/psxencoderandroidv1/nativebridge/NativePsxAvEnc");
	if (!cls) return JNI_ERR;
	if ((*env)->RegisterNatives(env, cls, NATIVE_METHODS, sizeof(NATIVE_METHODS) / sizeof(NATIVE_METHODS[0])) != 0) {
		(*env)->DeleteLocalRef(env, cls);
		return JNI_ERR;
	}
	(*env)->DeleteLocalRef(env, cls);
	return JNI_VERSION_1_6;
}
