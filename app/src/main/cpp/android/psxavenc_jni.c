/*
 * Copyright (c) 2026 PSX Video Encoder Android Port contributors
 * No license has been chosen yet for the Android wrapper code (see LICENSE-APP.txt).
 */

#include "psxavenc_api.h"

#include <jni.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define JNI_CLASS_BRIDGE "com/example/psxvideoencoder/nativebridge/NativePsxAvEnc"
#define JNI_CLASS_CALLBACKS "com/example/psxvideoencoder/nativebridge/EncodeCallbacks"
#define JNI_CLASS_OPTIONS "com/example/psxvideoencoder/nativebridge/EncodeOptions"
#define JNI_CLASS_ERROR "com/example/psxvideoencoder/nativebridge/NativeErrorInfo"
#define JNI_CLASS_STREAM "com/example/psxvideoencoder/nativebridge/StreamInfo"
#define JNI_CLASS_PROBE "com/example/psxvideoencoder/nativebridge/ProbeInfo"
#define JNI_CLASS_PROBE_OUTCOME "com/example/psxvideoencoder/nativebridge/ProbeOutcome"
#define JNI_CLASS_PLAN "com/example/psxvideoencoder/nativebridge/ValidationPlan"
#define JNI_CLASS_VALIDATE_OUTCOME "com/example/psxvideoencoder/nativebridge/ValidateOutcome"
#define JNI_CLASS_RESULT "com/example/psxvideoencoder/nativebridge/EncodeResult"
#define JNI_CLASS_RUN_OUTCOME "com/example/psxvideoencoder/nativebridge/RunOutcome"
#define JNI_CLASS_VERIFY_PARAMS "com/example/psxvideoencoder/nativebridge/VerifyParams"
#define JNI_CLASS_VERIFY_ISSUE "com/example/psxvideoencoder/nativebridge/VerifyIssue"
#define JNI_CLASS_VERIFY_REPORT "com/example/psxvideoencoder/nativebridge/VerifyReport"
#define JNI_CLASS_VERIFY_OUTCOME "com/example/psxvideoencoder/nativebridge/VerifyOutcome"

typedef struct {
	jclass cls_error;
	jmethodID ctor_error;

	jclass cls_stream;
	jmethodID ctor_stream;

	jclass cls_probe;
	jmethodID ctor_probe;

	jclass cls_probe_outcome;
	jmethodID ctor_probe_outcome;

	jclass cls_plan;
	jmethodID ctor_plan;

	jclass cls_validate_outcome;
	jmethodID ctor_validate_outcome;

	jclass cls_result;
	jmethodID ctor_result;

	jclass cls_run_outcome;
	jmethodID ctor_run_outcome;

	jclass cls_verify_issue;
	jmethodID ctor_verify_issue;

	jclass cls_verify_report;
	jmethodID ctor_verify_report;

	jclass cls_verify_outcome;
	jmethodID ctor_verify_outcome;

	jclass cls_string;

	jmethodID cb_on_progress;
	jmethodID cb_on_log;

	jfieldID opt_format;
	jfieldID opt_file_number;
	jfieldID opt_channel_number;
	jfieldID opt_frequency;
	jfieldID opt_bits_per_sample;
	jfieldID opt_channels;
	jfieldID opt_loop;
	jfieldID opt_interleave;
	jfieldID opt_alignment;
	jfieldID opt_video_width;
	jfieldID opt_video_height;
	jfieldID opt_ignore_aspect_ratio;
	jfieldID opt_video_fps_num;
	jfieldID opt_video_fps_den;
	jfieldID opt_cd_speed;
	jfieldID opt_quiet;
	jfieldID opt_time_proportional_audio;
	jfieldID opt_audio_stream_index;
	jfieldID opt_video_stream_index;
	jfieldID opt_decoded_queue_cap_bytes;
	jfieldID opt_swresample_options;
	jfieldID opt_swscale_options;

	jfieldID vp_expected_width;
	jfieldID vp_expected_height;
	jfieldID vp_expected_fps_num;
	jfieldID vp_expected_fps_den;
	jfieldID vp_expected_frequency;
	jfieldID vp_expected_channels;
	jfieldID vp_expected_bits_per_sample;
	jfieldID vp_expected_file_number;
	jfieldID vp_expected_channel_number;
	jfieldID vp_expected_cd_speed;
	jfieldID vp_expected_alignment;
	jfieldID vp_expected_interleave;
	jfieldID vp_expected_loop;
	jfieldID vp_expected_frames_encoded;
	jfieldID vp_time_proportional_audio;
} jni_cache_t;

static jni_cache_t g_jni;

/*
 * Convert arbitrary C bytes/UTF-8 text into valid Modified UTF-8 suitable for NewStringUTF [N12].
 * Replaces invalid UTF-8 sequences, NUL bytes (within length if needed), and >U+FFFF supplementary
 * codepoints (which NewStringUTF encodes as CESU-8 surrogate pairs) safely.
 */
static jstring new_safe_jstring(JNIEnv *env, const char *utf8)
{
	if (utf8 == NULL) {
		return (*env)->NewStringUTF(env, "");
	}
	size_t in_len = strlen(utf8);
	size_t max_out = in_len * 3u + 1u;
	char *buf = malloc(max_out);
	if (buf == NULL) {
		return (*env)->NewStringUTF(env, "");
	}

	const uint8_t *s = (const uint8_t *)utf8;
	size_t i = 0;
	size_t o = 0;

	while (i < in_len && o + 6 < max_out) {
		uint32_t cp = 0xFFFDu;
		uint8_t b0 = s[i];
		if (b0 > 0 && b0 < 0x80u) {
			buf[o++] = (char)b0;
			i++;
			continue;
		} else if ((b0 & 0xE0u) == 0xC0u && i + 1 < in_len && (s[i + 1] & 0xC0u) == 0x80u) {
			cp = ((uint32_t)(b0 & 0x1Fu) << 6) | (uint32_t)(s[i + 1] & 0x3Fu);
			if (cp < 0x80u) cp = 0xFFFDu;
			i += 2;
		} else if ((b0 & 0xF0u) == 0xE0u && i + 2 < in_len &&
		           (s[i + 1] & 0xC0u) == 0x80u && (s[i + 2] & 0xC0u) == 0x80u) {
			cp = ((uint32_t)(b0 & 0x0Fu) << 12) | ((uint32_t)(s[i + 1] & 0x3Fu) << 6) | (uint32_t)(s[i + 2] & 0x3Fu);
			if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) cp = 0xFFFDu;
			i += 3;
		} else if ((b0 & 0xF8u) == 0xF0u && i + 3 < in_len &&
		           (s[i + 1] & 0xC0u) == 0x80u && (s[i + 2] & 0xC0u) == 0x80u && (s[i + 3] & 0xC0u) == 0x80u) {
			cp = ((uint32_t)(b0 & 0x07u) << 18) | ((uint32_t)(s[i + 1] & 0x3Fu) << 12) |
			     ((uint32_t)(s[i + 2] & 0x3Fu) << 6) | (uint32_t)(s[i + 3] & 0x3Fu);
			if (cp < 0x10000u || cp > 0x10FFFFu) cp = 0xFFFDu;
			i += 4;
		} else {
			cp = 0xFFFDu;
			i++;
		}

		if (cp < 0x800u) {
			buf[o++] = (char)(0xC0u | (cp >> 6));
			buf[o++] = (char)(0x80u | (cp & 0x3Fu));
		} else if (cp <= 0xFFFFu) {
			buf[o++] = (char)(0xE0u | (cp >> 12));
			buf[o++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
			buf[o++] = (char)(0x80u | (cp & 0x3Fu));
		} else {
			uint32_t u = cp - 0x10000u;
			uint32_t hi = 0xD800u + (u >> 10);
			uint32_t lo = 0xDC00u + (u & 0x3FFu);
			buf[o++] = (char)(0xE0u | (hi >> 12));
			buf[o++] = (char)(0x80u | ((hi >> 6) & 0x3Fu));
			buf[o++] = (char)(0x80u | (hi & 0x3Fu));
			buf[o++] = (char)(0xE0u | (lo >> 12));
			buf[o++] = (char)(0x80u | ((lo >> 6) & 0x3Fu));
			buf[o++] = (char)(0x80u | (lo & 0x3Fu));
		}
	}
	buf[o] = '\0';
	jstring res = (*env)->NewStringUTF(env, buf);
	free(buf);
	return res;
}

static void read_jstring_into(JNIEnv *env, jstring js, char *dst, size_t dst_cap)
{
	if (dst_cap == 0) return;
	dst[0] = '\0';
	if (js == NULL) return;
	const char *utf = (*env)->GetStringUTFChars(env, js, NULL);
	if (utf == NULL) return;
	snprintf(dst, dst_cap, "%s", utf);
	(*env)->ReleaseStringUTFChars(env, js, utf);
}

static jobject make_error_object(JNIEnv *env, const psxavenc_error_t *err, psxavenc_status_t fallback_status)
{
	psxavenc_status_t st = err ? err->status : fallback_status;
	if (st == PSXAVENC_OK) {
		return NULL;
	}
	jstring j_status = new_safe_jstring(env, psxavenc_status_name(st));
	jstring j_stage = new_safe_jstring(env, err ? err->stage : "");
	jstring j_ff = new_safe_jstring(env, err ? err->ffmpeg_text : "");
	jstring j_msg = new_safe_jstring(env, (err && err->message[0]) ? err->message : psxavenc_status_name(st));

	jobject obj = (*env)->NewObject(
		env, g_jni.cls_error, g_jni.ctor_error,
		(jint)st, j_status, j_stage,
		(jint)(err ? err->frame_index : -1),
		(jint)(err ? err->sector_index : -1),
		(jint)(err ? err->sys_errno : 0),
		(jint)(err ? err->ffmpeg_err : 0),
		j_ff, j_msg
	);

	(*env)->DeleteLocalRef(env, j_status);
	(*env)->DeleteLocalRef(env, j_stage);
	(*env)->DeleteLocalRef(env, j_ff);
	(*env)->DeleteLocalRef(env, j_msg);
	return obj;
}

static void extract_options(JNIEnv *env, jobject jopt, psxavenc_options_t *opt)
{
	psxavenc_options_init_defaults(opt);
	if (jopt == NULL) return;

	opt->format = (*env)->GetIntField(env, jopt, g_jni.opt_format);
	opt->file_number = (*env)->GetIntField(env, jopt, g_jni.opt_file_number);
	opt->channel_number = (*env)->GetIntField(env, jopt, g_jni.opt_channel_number);
	opt->frequency = (*env)->GetIntField(env, jopt, g_jni.opt_frequency);
	opt->bits_per_sample = (*env)->GetIntField(env, jopt, g_jni.opt_bits_per_sample);
	opt->channels = (*env)->GetIntField(env, jopt, g_jni.opt_channels);
	opt->loop = (*env)->GetBooleanField(env, jopt, g_jni.opt_loop) == JNI_TRUE;
	opt->interleave = (*env)->GetIntField(env, jopt, g_jni.opt_interleave);
	opt->alignment = (*env)->GetIntField(env, jopt, g_jni.opt_alignment);
	opt->video_width = (*env)->GetIntField(env, jopt, g_jni.opt_video_width);
	opt->video_height = (*env)->GetIntField(env, jopt, g_jni.opt_video_height);
	opt->ignore_aspect_ratio = (*env)->GetBooleanField(env, jopt, g_jni.opt_ignore_aspect_ratio) == JNI_TRUE;
	opt->video_fps_num = (*env)->GetIntField(env, jopt, g_jni.opt_video_fps_num);
	opt->video_fps_den = (*env)->GetIntField(env, jopt, g_jni.opt_video_fps_den);
	opt->cd_speed = (*env)->GetIntField(env, jopt, g_jni.opt_cd_speed);
	opt->quiet = (*env)->GetBooleanField(env, jopt, g_jni.opt_quiet) == JNI_TRUE;
	opt->time_proportional_audio = (*env)->GetBooleanField(env, jopt, g_jni.opt_time_proportional_audio) == JNI_TRUE;
	opt->audio_stream_index = (*env)->GetIntField(env, jopt, g_jni.opt_audio_stream_index);
	opt->video_stream_index = (*env)->GetIntField(env, jopt, g_jni.opt_video_stream_index);
	jlong cap = (*env)->GetLongField(env, jopt, g_jni.opt_decoded_queue_cap_bytes);
	opt->decoded_queue_cap_bytes = cap > 0 ? (size_t)cap : PSXAVENC_DEFAULT_QUEUE_CAP_BYTES;

	jstring jswr = (jstring)(*env)->GetObjectField(env, jopt, g_jni.opt_swresample_options);
	read_jstring_into(env, jswr, opt->swresample_options, sizeof(opt->swresample_options));
	if (jswr) (*env)->DeleteLocalRef(env, jswr);

	jstring jsws = (jstring)(*env)->GetObjectField(env, jopt, g_jni.opt_swscale_options);
	read_jstring_into(env, jsws, opt->swscale_options, sizeof(opt->swscale_options));
	if (jsws) (*env)->DeleteLocalRef(env, jsws);
}

static jobject make_probe_info(JNIEnv *env, const psxavenc_probe_t *p)
{
	jobjectArray j_streams = (*env)->NewObjectArray(env, p->num_streams, g_jni.cls_stream, NULL);
	for (int i = 0; i < p->num_streams; i++) {
		const psxavenc_stream_info_t *s = &p->streams[i];
		jstring j_codec = new_safe_jstring(env, s->codec_name);
		jobject item = (*env)->NewObject(
			env, g_jni.cls_stream, g_jni.ctor_stream,
			(jint)s->index, (jint)s->type, j_codec,
			(jboolean)(s->decoder_available ? JNI_TRUE : JNI_FALSE),
			(jint)s->width, (jint)s->height,
			(jint)s->fps_num, (jint)s->fps_den,
			(jint)s->sample_rate, (jint)s->channels,
			(jlong)s->duration_us, (jlong)s->nb_frames
		);
		(*env)->SetObjectArrayElement(env, j_streams, i, item);
		(*env)->DeleteLocalRef(env, j_codec);
		(*env)->DeleteLocalRef(env, item);
	}

	jbooleanArray j_supported = (*env)->NewBooleanArray(env, 9);
	jboolean supp[9];
	for (int i = 0; i < 9; i++) {
		supp[i] = p->format_supported[i] ? JNI_TRUE : JNI_FALSE;
	}
	(*env)->SetBooleanArrayRegion(env, j_supported, 0, 9, supp);

	jobjectArray j_reasons = (*env)->NewObjectArray(env, 9, g_jni.cls_string, NULL);
	for (int i = 0; i < 9; i++) {
		jstring jr = new_safe_jstring(env, p->format_reason[i]);
		(*env)->SetObjectArrayElement(env, j_reasons, i, jr);
		(*env)->DeleteLocalRef(env, jr);
	}

	jstring j_container = new_safe_jstring(env, p->container_name);
	jobject out = (*env)->NewObject(
		env, g_jni.cls_probe, g_jni.ctor_probe,
		j_container, (jlong)p->duration_us,
		(jint)p->audio_stream_count, (jint)p->video_stream_count,
		j_streams, j_supported, j_reasons
	);

	(*env)->DeleteLocalRef(env, j_container);
	(*env)->DeleteLocalRef(env, j_streams);
	(*env)->DeleteLocalRef(env, j_supported);
	(*env)->DeleteLocalRef(env, j_reasons);
	return out;
}

typedef struct {
	JNIEnv *env;
	jobject callbacks;
} jni_hook_ctx_t;

static void jni_on_progress(const psxavenc_progress_t *p, void *user_data)
{
	jni_hook_ctx_t *ctx = (jni_hook_ctx_t *)user_data;
	if (!ctx || !ctx->env || !ctx->callbacks) return;
	JNIEnv *env = ctx->env;
	if ((*env)->ExceptionCheck(env)) return;

	(*env)->CallVoidMethod(
		env, ctx->callbacks, g_jni.cb_on_progress,
		(jint)p->stage, (jlong)p->media_time_us, (jlong)p->duration_us,
		(jint)p->frames_decoded, (jint)p->frames_dropped, (jint)p->frames_duplicated,
		(jint)p->frames_encoded, (jlong)p->sectors_written, (jlong)p->bytes_written,
		(jdouble)p->avg_quant_scale, (jlong)p->elapsed_us
	);
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
		psxavenc_cancel();
	}
}

static void jni_on_log(int level, const char *utf8_message, void *user_data)
{
	jni_hook_ctx_t *ctx = (jni_hook_ctx_t *)user_data;
	if (!ctx || !ctx->env || !ctx->callbacks) return;
	JNIEnv *env = ctx->env;
	if ((*env)->ExceptionCheck(env)) return;

	jstring jmsg = new_safe_jstring(env, utf8_message);
	(*env)->CallVoidMethod(env, ctx->callbacks, g_jni.cb_on_log, (jint)level, jmsg);
	(*env)->DeleteLocalRef(env, jmsg);
	if ((*env)->ExceptionCheck(env)) {
		(*env)->ExceptionClear(env);
	}
}

JNIEXPORT jstring JNICALL
Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeBuildInfo(JNIEnv *env, jobject thiz)
{
	(void)thiz;
	return new_safe_jstring(env, psxavenc_build_info());
}

JNIEXPORT void JNICALL
Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeCancel(JNIEnv *env, jobject thiz)
{
	(void)env;
	(void)thiz;
	psxavenc_cancel();
}

JNIEXPORT jobject JNICALL
Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeProbe(JNIEnv *env, jobject thiz, jint in_fd, jstring j_name_hint)
{
	(void)thiz;
	char name_hint[512];
	read_jstring_into(env, j_name_hint, name_hint, sizeof(name_hint));

	psxavenc_probe_t probe;
	psxavenc_error_t err;
	memset(&err, 0, sizeof(err));
	psxavenc_status_t st = psxavenc_probe((int)in_fd, name_hint[0] ? name_hint : NULL, &probe, &err);

	jstring j_status = new_safe_jstring(env, psxavenc_status_name(st));
	jobject j_probe = (st == PSXAVENC_OK) ? make_probe_info(env, &probe) : NULL;
	jobject j_err = (st != PSXAVENC_OK) ? make_error_object(env, &err, st) : NULL;

	jobject outcome = (*env)->NewObject(
		env, g_jni.cls_probe_outcome, g_jni.ctor_probe_outcome,
		(jint)st, j_status, j_probe, j_err
	);
	(*env)->DeleteLocalRef(env, j_status);
	if (j_probe) (*env)->DeleteLocalRef(env, j_probe);
	if (j_err) (*env)->DeleteLocalRef(env, j_err);
	return outcome;
}

JNIEXPORT jobject JNICALL
Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeValidate(
	JNIEnv *env,
	jobject thiz,
	jobject j_opt,
	jobject j_probe_or_null)
{
	(void)thiz;
	psxavenc_options_t opt;
	extract_options(env, j_opt, &opt);

	psxavenc_probe_t probe;
	psxavenc_probe_t *probe_ptr = NULL;
	if (j_probe_or_null != NULL) {
		memset(&probe, 0, sizeof(probe));
		jclass pc = (*env)->GetObjectClass(env, j_probe_or_null);
		jfieldID fid_streams = (*env)->GetFieldID(env, pc, "streams", "[Lcom/example/psxvideoencoder/nativebridge/StreamInfo;");
		jfieldID fid_supp = (*env)->GetFieldID(env, pc, "formatSupported", "[Z");
		jfieldID fid_reasons = (*env)->GetFieldID(env, pc, "formatReasons", "[Ljava/lang/String;");
		jfieldID fid_ac = (*env)->GetFieldID(env, pc, "audioStreamCount", "I");
		jfieldID fid_vc = (*env)->GetFieldID(env, pc, "videoStreamCount", "I");
		probe.audio_stream_count = (*env)->GetIntField(env, j_probe_or_null, fid_ac);
		probe.video_stream_count = (*env)->GetIntField(env, j_probe_or_null, fid_vc);

		jobjectArray arr = (jobjectArray)(*env)->GetObjectField(env, j_probe_or_null, fid_streams);
		if (arr != NULL) {
			jsize n = (*env)->GetArrayLength(env, arr);
			if (n > PSXAVENC_MAX_STREAMS) n = PSXAVENC_MAX_STREAMS;
			probe.num_streams = (int)n;
			jfieldID fs_idx = (*env)->GetFieldID(env, g_jni.cls_stream, "index", "I");
			jfieldID fs_type = (*env)->GetFieldID(env, g_jni.cls_stream, "type", "I");
			jfieldID fs_w = (*env)->GetFieldID(env, g_jni.cls_stream, "width", "I");
			jfieldID fs_h = (*env)->GetFieldID(env, g_jni.cls_stream, "height", "I");
			for (jsize i = 0; i < n; i++) {
				jobject so = (*env)->GetObjectArrayElement(env, arr, i);
				if (so != NULL) {
					probe.streams[i].index = (*env)->GetIntField(env, so, fs_idx);
					probe.streams[i].type = (*env)->GetIntField(env, so, fs_type);
					probe.streams[i].width = (*env)->GetIntField(env, so, fs_w);
					probe.streams[i].height = (*env)->GetIntField(env, so, fs_h);
					(*env)->DeleteLocalRef(env, so);
				}
			}
			(*env)->DeleteLocalRef(env, arr);
		}
		jbooleanArray sarr = (jbooleanArray)(*env)->GetObjectField(env, j_probe_or_null, fid_supp);
		if (sarr != NULL) {
			jsize sn = (*env)->GetArrayLength(env, sarr);
			if (sn > 9) sn = 9;
			jboolean sb[9];
			(*env)->GetBooleanArrayRegion(env, sarr, 0, sn, sb);
			for (jsize i = 0; i < sn; i++) {
				probe.format_supported[i] = (sb[i] == JNI_TRUE);
			}
			(*env)->DeleteLocalRef(env, sarr);
		}
		jobjectArray rarr = (jobjectArray)(*env)->GetObjectField(env, j_probe_or_null, fid_reasons);
		if (rarr != NULL) {
			jsize rn = (*env)->GetArrayLength(env, rarr);
			if (rn > 9) rn = 9;
			for (jsize i = 0; i < rn; i++) {
				jstring rs = (jstring)(*env)->GetObjectArrayElement(env, rarr, i);
				read_jstring_into(env, rs, probe.format_reason[i], sizeof(probe.format_reason[i]));
				if (rs) (*env)->DeleteLocalRef(env, rs);
			}
			(*env)->DeleteLocalRef(env, rarr);
		}
		(*env)->DeleteLocalRef(env, pc);
		probe_ptr = &probe;
	}

	psxavenc_plan_t plan;
	psxavenc_error_t err;
	memset(&err, 0, sizeof(err));
	psxavenc_status_t st = psxavenc_validate(&opt, probe_ptr, &plan, &err);

	jstring j_status = new_safe_jstring(env, psxavenc_status_name(st));
	jobject j_plan = NULL;
	jobject j_err = NULL;

	if (st == PSXAVENC_OK) {
		jstring j_il = new_safe_jstring(env, plan.interleave_label);
		jstring j_cmd = new_safe_jstring(env, plan.equivalent_cmdline);
		j_plan = (*env)->NewObject(
			env, g_jni.cls_plan, g_jni.ctor_plan,
			(jint)plan.final_width, (jint)plan.final_height, (jint)plan.rounded_interleave,
			(jint)plan.effective_frequency, (jint)plan.effective_channels,
			(jint)plan.fps_num, (jint)plan.fps_den,
			(jint)plan.audio_interleave_num, (jint)plan.video_interleave_num, (jint)plan.interleave_den,
			j_il, j_cmd
		);
		(*env)->DeleteLocalRef(env, j_il);
		(*env)->DeleteLocalRef(env, j_cmd);
	} else {
		j_err = make_error_object(env, &err, st);
	}

	jobject out = (*env)->NewObject(
		env, g_jni.cls_validate_outcome, g_jni.ctor_validate_outcome,
		(jint)st, j_status, j_plan, j_err
	);
	(*env)->DeleteLocalRef(env, j_status);
	if (j_plan) (*env)->DeleteLocalRef(env, j_plan);
	if (j_err) (*env)->DeleteLocalRef(env, j_err);
	return out;
}

JNIEXPORT jobject JNICALL
Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeRun(
	JNIEnv *env,
	jobject thiz,
	jobject j_opt,
	jint in_fd,
	jstring j_name_hint,
	jint out_fd,
	jobject j_callbacks)
{
	(void)thiz;
	psxavenc_options_t opt;
	extract_options(env, j_opt, &opt);

	char name_hint[512];
	read_jstring_into(env, j_name_hint, name_hint, sizeof(name_hint));

	jni_hook_ctx_t hook_ctx = { .env = env, .callbacks = j_callbacks };
	psxavenc_hooks_t hooks = {
		.on_progress = j_callbacks ? jni_on_progress : NULL,
		.on_log = j_callbacks ? jni_on_log : NULL,
		.user_data = &hook_ctx
	};

	psxavenc_result_t result;
	psxavenc_error_t err;
	memset(&result, 0, sizeof(result));
	memset(&err, 0, sizeof(err));

	psxavenc_status_t st = psxavenc_run(
		&opt, (int)in_fd, name_hint[0] ? name_hint : NULL, (int)out_fd,
		&hooks, &result, &err
	);

	jstring j_status = new_safe_jstring(env, psxavenc_status_name(st));
	jobject j_res = NULL;
	jobject j_err = NULL;

	if (st == PSXAVENC_OK) {
		j_res = (*env)->NewObject(
			env, g_jni.cls_result, g_jni.ctor_result,
			(jint)result.final_width, (jint)result.final_height,
			(jint)result.frames_decoded, (jint)result.frames_dropped,
			(jint)result.frames_duplicated, (jint)result.frames_encoded,
			(jlong)result.container_frame_count, (jlong)result.sectors_written,
			(jlong)result.audio_sectors_written, (jlong)result.video_sectors_written,
			(jlong)result.bytes_written, (jdouble)result.avg_quant_scale,
			(jlong)result.elapsed_us
		);
	} else {
		j_err = make_error_object(env, &err, st);
	}

	jobject out = (*env)->NewObject(
		env, g_jni.cls_run_outcome, g_jni.ctor_run_outcome,
		(jint)st, j_status, j_res, j_err
	);
	(*env)->DeleteLocalRef(env, j_status);
	if (j_res) (*env)->DeleteLocalRef(env, j_res);
	if (j_err) (*env)->DeleteLocalRef(env, j_err);
	return out;
}

JNIEXPORT jobject JNICALL
Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeVerify(
	JNIEnv *env,
	jobject thiz,
	jint fd,
	jint format,
	jobject j_params)
{
	(void)thiz;
	psxavenc_verify_params_t params;
	psxavenc_verify_params_init_defaults(&params, NULL, NULL);
	if (j_params != NULL) {
		params.expected_width = (*env)->GetIntField(env, j_params, g_jni.vp_expected_width);
		params.expected_height = (*env)->GetIntField(env, j_params, g_jni.vp_expected_height);
		params.expected_fps_num = (*env)->GetIntField(env, j_params, g_jni.vp_expected_fps_num);
		params.expected_fps_den = (*env)->GetIntField(env, j_params, g_jni.vp_expected_fps_den);
		params.expected_frequency = (*env)->GetIntField(env, j_params, g_jni.vp_expected_frequency);
		params.expected_channels = (*env)->GetIntField(env, j_params, g_jni.vp_expected_channels);
		params.expected_bits_per_sample = (*env)->GetIntField(env, j_params, g_jni.vp_expected_bits_per_sample);
		params.expected_file_number = (*env)->GetIntField(env, j_params, g_jni.vp_expected_file_number);
		params.expected_channel_number = (*env)->GetIntField(env, j_params, g_jni.vp_expected_channel_number);
		params.expected_cd_speed = (*env)->GetIntField(env, j_params, g_jni.vp_expected_cd_speed);
		params.expected_alignment = (*env)->GetIntField(env, j_params, g_jni.vp_expected_alignment);
		params.expected_interleave = (*env)->GetIntField(env, j_params, g_jni.vp_expected_interleave);
		params.expected_loop = (*env)->GetBooleanField(env, j_params, g_jni.vp_expected_loop) == JNI_TRUE;
		params.expected_frames_encoded = (*env)->GetIntField(env, j_params, g_jni.vp_expected_frames_encoded);
		params.time_proportional_audio = (*env)->GetBooleanField(env, j_params, g_jni.vp_time_proportional_audio) == JNI_TRUE;
	}

	psxavenc_verify_report_t rep;
	psxavenc_error_t err;
	memset(&err, 0, sizeof(err));
	psxavenc_status_t st = psxavenc_verify((int)fd, (int)format, &params, &rep, &err);

	jstring j_status = new_safe_jstring(env, psxavenc_status_name(st));
	jobject j_rep = NULL;
	jobject j_err = NULL;

	if (st == PSXAVENC_OK) {
		jobjectArray j_issues = (*env)->NewObjectArray(env, rep.issue_count, g_jni.cls_verify_issue, NULL);
		for (int i = 0; i < rep.issue_count; i++) {
			const psxavenc_verify_issue_t *iss = &rep.issues[i];
			jstring j_msg = new_safe_jstring(env, iss->message);
			jobject jo = (*env)->NewObject(
				env, g_jni.cls_verify_issue, g_jni.ctor_verify_issue,
				(jint)iss->severity, (jlong)iss->sector_index, (jlong)iss->byte_offset, j_msg
			);
			(*env)->SetObjectArrayElement(env, j_issues, i, jo);
			(*env)->DeleteLocalRef(env, j_msg);
			(*env)->DeleteLocalRef(env, jo);
		}

		j_rep = (*env)->NewObject(
			env, g_jni.cls_verify_report, g_jni.ctor_verify_report,
			(jint)rep.verdict, (jlong)rep.file_size_bytes, (jlong)rep.total_sectors,
			(jlong)rep.audio_sectors, (jlong)rep.video_sectors, (jlong)rep.other_sectors,
			(jint)rep.frames_found, (jint)rep.error_count, (jint)rep.warning_count,
			(jdouble)rep.audio_coverage_sec, (jdouble)rep.video_duration_sec, (jdouble)rep.real_audio_end_sec,
			(jint)rep.eof_flagged_audio_sectors,
			(jboolean)(rep.structure_check_only ? JNI_TRUE : JNI_FALSE),
			j_issues
		);
		(*env)->DeleteLocalRef(env, j_issues);
	} else {
		j_err = make_error_object(env, &err, st);
	}

	jobject out = (*env)->NewObject(
		env, g_jni.cls_verify_outcome, g_jni.ctor_verify_outcome,
		(jint)st, j_status, j_rep, j_err
	);
	(*env)->DeleteLocalRef(env, j_status);
	if (j_rep) (*env)->DeleteLocalRef(env, j_rep);
	if (j_err) (*env)->DeleteLocalRef(env, j_err);
	return out;
}

static bool cache_class(JNIEnv *env, const char *name, jclass *out)
{
	jclass local = (*env)->FindClass(env, name);
	if (local == NULL) return false;
	*out = (jclass)(*env)->NewGlobalRef(env, local);
	(*env)->DeleteLocalRef(env, local);
	return (*out != NULL);
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *reserved)
{
	(void)reserved;
	JNIEnv *env = NULL;
	if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK || env == NULL) {
		return JNI_ERR;
	}
	memset(&g_jni, 0, sizeof(g_jni));

	if (!cache_class(env, "java/lang/String", &g_jni.cls_string) ||
	    !cache_class(env, JNI_CLASS_ERROR, &g_jni.cls_error) ||
	    !cache_class(env, JNI_CLASS_STREAM, &g_jni.cls_stream) ||
	    !cache_class(env, JNI_CLASS_PROBE, &g_jni.cls_probe) ||
	    !cache_class(env, JNI_CLASS_PROBE_OUTCOME, &g_jni.cls_probe_outcome) ||
	    !cache_class(env, JNI_CLASS_PLAN, &g_jni.cls_plan) ||
	    !cache_class(env, JNI_CLASS_VALIDATE_OUTCOME, &g_jni.cls_validate_outcome) ||
	    !cache_class(env, JNI_CLASS_RESULT, &g_jni.cls_result) ||
	    !cache_class(env, JNI_CLASS_RUN_OUTCOME, &g_jni.cls_run_outcome) ||
	    !cache_class(env, JNI_CLASS_VERIFY_ISSUE, &g_jni.cls_verify_issue) ||
	    !cache_class(env, JNI_CLASS_VERIFY_REPORT, &g_jni.cls_verify_report) ||
	    !cache_class(env, JNI_CLASS_VERIFY_OUTCOME, &g_jni.cls_verify_outcome)) {
		return JNI_ERR;
	}

	g_jni.ctor_error = (*env)->GetMethodID(
		env, g_jni.cls_error, "<init>",
		"(ILjava/lang/String;Ljava/lang/String;IIIILjava/lang/String;Ljava/lang/String;)V"
	);
	g_jni.ctor_stream = (*env)->GetMethodID(
		env, g_jni.cls_stream, "<init>",
		"(IILjava/lang/String;ZIIIIIIJJ)V"
	);
	g_jni.ctor_probe = (*env)->GetMethodID(
		env, g_jni.cls_probe, "<init>",
		"(Ljava/lang/String;JII[Lcom/example/psxvideoencoder/nativebridge/StreamInfo;[Z[Ljava/lang/String;)V"
	);
	g_jni.ctor_probe_outcome = (*env)->GetMethodID(
		env, g_jni.cls_probe_outcome, "<init>",
		"(ILjava/lang/String;Lcom/example/psxvideoencoder/nativebridge/ProbeInfo;Lcom/example/psxvideoencoder/nativebridge/NativeErrorInfo;)V"
	);
	g_jni.ctor_plan = (*env)->GetMethodID(
		env, g_jni.cls_plan, "<init>",
		"(IIIIIIIIIILjava/lang/String;Ljava/lang/String;)V"
	);
	g_jni.ctor_validate_outcome = (*env)->GetMethodID(
		env, g_jni.cls_validate_outcome, "<init>",
		"(ILjava/lang/String;Lcom/example/psxvideoencoder/nativebridge/ValidationPlan;Lcom/example/psxvideoencoder/nativebridge/NativeErrorInfo;)V"
	);
	g_jni.ctor_result = (*env)->GetMethodID(
		env, g_jni.cls_result, "<init>",
		"(IIIIIIJJJJJDJ)V"
	);
	g_jni.ctor_run_outcome = (*env)->GetMethodID(
		env, g_jni.cls_run_outcome, "<init>",
		"(ILjava/lang/String;Lcom/example/psxvideoencoder/nativebridge/EncodeResult;Lcom/example/psxvideoencoder/nativebridge/NativeErrorInfo;)V"
	);
	g_jni.ctor_verify_issue = (*env)->GetMethodID(
		env, g_jni.cls_verify_issue, "<init>",
		"(IJJLjava/lang/String;)V"
	);
	g_jni.ctor_verify_report = (*env)->GetMethodID(
		env, g_jni.cls_verify_report, "<init>",
		"(IJJJJJIIIDDDIZ[Lcom/example/psxvideoencoder/nativebridge/VerifyIssue;)V"
	);
	g_jni.ctor_verify_outcome = (*env)->GetMethodID(
		env, g_jni.cls_verify_outcome, "<init>",
		"(ILjava/lang/String;Lcom/example/psxvideoencoder/nativebridge/VerifyReport;Lcom/example/psxvideoencoder/nativebridge/NativeErrorInfo;)V"
	);

	jclass cls_cb = (*env)->FindClass(env, JNI_CLASS_CALLBACKS);
	jclass cls_opt = (*env)->FindClass(env, JNI_CLASS_OPTIONS);
	jclass cls_vp = (*env)->FindClass(env, JNI_CLASS_VERIFY_PARAMS);
	if (!cls_cb || !cls_opt || !cls_vp) return JNI_ERR;

	g_jni.cb_on_progress = (*env)->GetMethodID(env, cls_cb, "onProgress", "(IJJIIIIJJDJ)V");
	g_jni.cb_on_log = (*env)->GetMethodID(env, cls_cb, "onLog", "(ILjava/lang/String;)V");

	g_jni.opt_format = (*env)->GetFieldID(env, cls_opt, "format", "I");
	g_jni.opt_file_number = (*env)->GetFieldID(env, cls_opt, "fileNumber", "I");
	g_jni.opt_channel_number = (*env)->GetFieldID(env, cls_opt, "channelNumber", "I");
	g_jni.opt_frequency = (*env)->GetFieldID(env, cls_opt, "frequency", "I");
	g_jni.opt_bits_per_sample = (*env)->GetFieldID(env, cls_opt, "bitsPerSample", "I");
	g_jni.opt_channels = (*env)->GetFieldID(env, cls_opt, "channels", "I");
	g_jni.opt_loop = (*env)->GetFieldID(env, cls_opt, "loop", "Z");
	g_jni.opt_interleave = (*env)->GetFieldID(env, cls_opt, "interleave", "I");
	g_jni.opt_alignment = (*env)->GetFieldID(env, cls_opt, "alignment", "I");
	g_jni.opt_video_width = (*env)->GetFieldID(env, cls_opt, "videoWidth", "I");
	g_jni.opt_video_height = (*env)->GetFieldID(env, cls_opt, "videoHeight", "I");
	g_jni.opt_ignore_aspect_ratio = (*env)->GetFieldID(env, cls_opt, "ignoreAspectRatio", "Z");
	g_jni.opt_video_fps_num = (*env)->GetFieldID(env, cls_opt, "videoFpsNum", "I");
	g_jni.opt_video_fps_den = (*env)->GetFieldID(env, cls_opt, "videoFpsDen", "I");
	g_jni.opt_cd_speed = (*env)->GetFieldID(env, cls_opt, "cdSpeed", "I");
	g_jni.opt_quiet = (*env)->GetFieldID(env, cls_opt, "quiet", "Z");
	g_jni.opt_time_proportional_audio = (*env)->GetFieldID(env, cls_opt, "timeProportionalAudio", "Z");
	g_jni.opt_audio_stream_index = (*env)->GetFieldID(env, cls_opt, "audioStreamIndex", "I");
	g_jni.opt_video_stream_index = (*env)->GetFieldID(env, cls_opt, "videoStreamIndex", "I");
	g_jni.opt_decoded_queue_cap_bytes = (*env)->GetFieldID(env, cls_opt, "decodedQueueCapBytes", "J");
	g_jni.opt_swresample_options = (*env)->GetFieldID(env, cls_opt, "swresampleOptions", "Ljava/lang/String;");
	g_jni.opt_swscale_options = (*env)->GetFieldID(env, cls_opt, "swscaleOptions", "Ljava/lang/String;");

	g_jni.vp_expected_width = (*env)->GetFieldID(env, cls_vp, "expectedWidth", "I");
	g_jni.vp_expected_height = (*env)->GetFieldID(env, cls_vp, "expectedHeight", "I");
	g_jni.vp_expected_fps_num = (*env)->GetFieldID(env, cls_vp, "expectedFpsNum", "I");
	g_jni.vp_expected_fps_den = (*env)->GetFieldID(env, cls_vp, "expectedFpsDen", "I");
	g_jni.vp_expected_frequency = (*env)->GetFieldID(env, cls_vp, "expectedFrequency", "I");
	g_jni.vp_expected_channels = (*env)->GetFieldID(env, cls_vp, "expectedChannels", "I");
	g_jni.vp_expected_bits_per_sample = (*env)->GetFieldID(env, cls_vp, "expectedBitsPerSample", "I");
	g_jni.vp_expected_file_number = (*env)->GetFieldID(env, cls_vp, "expectedFileNumber", "I");
	g_jni.vp_expected_channel_number = (*env)->GetFieldID(env, cls_vp, "expectedChannelNumber", "I");
	g_jni.vp_expected_cd_speed = (*env)->GetFieldID(env, cls_vp, "expectedCdSpeed", "I");
	g_jni.vp_expected_alignment = (*env)->GetFieldID(env, cls_vp, "expectedAlignment", "I");
	g_jni.vp_expected_interleave = (*env)->GetFieldID(env, cls_vp, "expectedInterleave", "I");
	g_jni.vp_expected_loop = (*env)->GetFieldID(env, cls_vp, "expectedLoop", "Z");
	g_jni.vp_expected_frames_encoded = (*env)->GetFieldID(env, cls_vp, "expectedFramesEncoded", "I");
	g_jni.vp_time_proportional_audio = (*env)->GetFieldID(env, cls_vp, "timeProportionalAudio", "Z");

	(*env)->DeleteLocalRef(env, cls_cb);
	(*env)->DeleteLocalRef(env, cls_opt);
	(*env)->DeleteLocalRef(env, cls_vp);

	if ((*env)->ExceptionCheck(env)) {
		return JNI_ERR;
	}

	jclass cls_bridge = (*env)->FindClass(env, JNI_CLASS_BRIDGE);
	if (cls_bridge == NULL) return JNI_ERR;
	static const JNINativeMethod methods[] = {
		{ "nativeBuildInfo", "()Ljava/lang/String;", (void *)Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeBuildInfo },
		{ "nativeCancel", "()V", (void *)Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeCancel },
		{ "nativeProbe", "(ILjava/lang/String;)Lcom/example/psxvideoencoder/nativebridge/ProbeOutcome;", (void *)Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeProbe },
		{ "nativeValidate", "(Lcom/example/psxvideoencoder/nativebridge/EncodeOptions;Lcom/example/psxvideoencoder/nativebridge/ProbeInfo;)Lcom/example/psxvideoencoder/nativebridge/ValidateOutcome;", (void *)Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeValidate },
		{ "nativeRun", "(Lcom/example/psxvideoencoder/nativebridge/EncodeOptions;ILjava/lang/String;ILcom/example/psxvideoencoder/nativebridge/EncodeCallbacks;)Lcom/example/psxvideoencoder/nativebridge/RunOutcome;", (void *)Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeRun },
		{ "nativeVerify", "(IILcom/example/psxvideoencoder/nativebridge/VerifyParams;)Lcom/example/psxvideoencoder/nativebridge/VerifyOutcome;", (void *)Java_com_example_psxvideoencoder_nativebridge_NativePsxAvEnc_nativeVerify }
	};
	if ((*env)->RegisterNatives(env, cls_bridge, methods, (jint)(sizeof(methods) / sizeof(methods[0]))) != JNI_OK) {
		(*env)->DeleteLocalRef(env, cls_bridge);
		return JNI_ERR;
	}
	(*env)->DeleteLocalRef(env, cls_bridge);

	return JNI_VERSION_1_6;
}
