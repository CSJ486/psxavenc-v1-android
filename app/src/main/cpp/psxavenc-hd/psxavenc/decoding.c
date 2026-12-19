/*
 * ANDROID-PORT: Altered for Android port of ggieggie/psxavenc-hd.
 * This is NOT the original upstream source; changes are marked with
 * "// ANDROID-PORT:" comments (fixes U9, U11, U12, U13, U14, U15, U16, U21, N2, N4, N6, N8, N9, N11, N13, N14, N20, N24).
 */
/*
psxavenc: MDEC video + SPU/XA-ADPCM audio encoder frontend

Copyright (c) 2019, 2020 Adrian "asie" Siekierka
Copyright (c) 2019 Ben "GreaseMonkey" Russell
Copyright (c) 2023 spicyjpeg

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
*/

#include "common.h"
#include <errno.h>

// ANDROID-PORT: Interrupt callback for path-based CLI opens [N6]
static int cli_interrupt_cb(void *opaque) {
	(void)opaque;
	return psxavenc_is_cancelled() ? 1 : 0;
}

int decode_frame(AVCodecContext *codec, AVFrame *frame, int *frame_size, AVPacket *packet) {
	int ret;

	if (packet != NULL) {
		ret = avcodec_send_packet(codec, packet);
		if (ret != 0) {
			return 0;
		}
	}

	ret = avcodec_receive_frame(codec, frame);
	if (ret >= 0) {
		*frame_size = ret;
		return 1;
	} else {
		return ret == AVERROR(EAGAIN) ? 1 : 0;
	}
}

bool open_av_data(const char *filename, settings_t *settings, bool use_audio, bool use_video, bool audio_required, bool video_required)
{
	av_decoder_state_t* av = &(settings->decoder_state_av);
	av->video_next_pts = 0.0;
	av->frame = NULL;
	av->video_frame_dst_size = 0;
	av->audio_stream_index = -1;
	av->video_stream_index = -1;
	av->format = NULL;
	av->audio_stream = NULL;
	av->video_stream = NULL;
	av->audio_codec_context = NULL;
	av->video_codec_context = NULL;
	av->resampler = NULL;
	av->scaler = NULL;
	// ANDROID-PORT: Initialize fd AVIO and drain state [N4][N13]
	av->avio_fd_ctx = NULL;
	av->audio_drained = false;
	av->video_drained = false;
	av->eof_read_reached = false;

	settings->audio_samples = NULL;
	settings->audio_sample_count = 0;
	settings->video_frames = NULL;
	settings->video_frame_count = 0;
	settings->end_of_input = false;
	settings->container_duration_us = -1;
	settings->container_frame_count = -1;

	if (settings->quiet && settings->cli_mode) {
		av_log_set_level(AV_LOG_QUIET);
	}

	// ANDROID-PORT: Open from duplicated fd via custom AVIOContext when input_fd >= 0 [N4]
	if (settings->input_fd >= 0) {
		psxavenc_status_t st = psxavenc_avio_open_fd(
			settings->input_fd,
			settings->name_hint != NULL ? settings->name_hint : filename,
			&(av->format),
			&(av->avio_fd_ctx),
			settings->err
		);
		if (st != PSXAVENC_OK) {
			settings->abort_status = st;
			goto fail;
		}
	} else {
		av->format = avformat_alloc_context();
		if (av->format == NULL) {
			settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
			psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "open_input", -1, -1, ENOMEM, 0,
			                   "avformat_alloc_context() failed");
			goto fail;
		}
		av->format->interrupt_callback.callback = cli_interrupt_cb;
		av->format->interrupt_callback.opaque = NULL;

		int ret = avformat_open_input(&(av->format), filename, NULL, NULL);
		if (ret < 0) {
			settings->abort_status = PSXAVENC_INPUT_OPEN_FAILED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_OPEN_FAILED, "open_input", -1, -1, 0, ret,
			                   "Could not open input file");
			goto fail;
		}
		ret = avformat_find_stream_info(av->format, NULL);
		if (ret < 0) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "stream_info", -1, -1, 0, ret,
			                   "Could not find stream info");
			goto fail;
		}
	}

	if (av->format->duration != AV_NOPTS_VALUE && av->format->duration > 0) {
		settings->container_duration_us = (int64_t)((double)av->format->duration * (1000000.0 / (double)AV_TIME_BASE));
	}

	if (use_audio) {
		// ANDROID-PORT: Support optional stream selection [N20] while enforcing U16 single-track default
		if (settings->audio_stream_selection >= 0) {
			int idx = settings->audio_stream_selection;
			if (idx >= (int)av->format->nb_streams ||
			    av->format->streams[idx]->codecpar->codec_type != AVMEDIA_TYPE_AUDIO) {
				settings->abort_status = PSXAVENC_INVALID_ARGUMENT;
				psxavenc_error_set(settings->err, PSXAVENC_INVALID_ARGUMENT, "select_audio", -1, -1, 0, 0,
				                   "Selected audio stream index %d is invalid", idx);
				goto fail;
			}
			av->audio_stream_index = idx;
		} else {
			for (unsigned int i = 0; i < av->format->nb_streams; i++) {
				if (av->format->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
					if (av->audio_stream_index >= 0) {
						psxavenc_log_emit(PSXAVENC_LOG_ERROR, "Input file must have a single audio track");
						settings->abort_status = PSXAVENC_MULTIPLE_STREAMS;
						psxavenc_error_set(settings->err, PSXAVENC_MULTIPLE_STREAMS, "select_audio", -1, -1, 0, 0,
						                   "Input file must have a single audio track");
						goto fail;
					}
					av->audio_stream_index = (int)i;
				}
			}
		}
		if (audio_required && av->audio_stream_index == -1) {
			psxavenc_log_emit(PSXAVENC_LOG_ERROR, "Input file has no audio data");
			settings->abort_status = PSXAVENC_NO_STREAM;
			psxavenc_error_set(settings->err, PSXAVENC_NO_STREAM, "select_audio", -1, -1, 0, 0,
			                   "Input file has no audio data");
			goto fail;
		}
	}

	if (use_video) {
		// ANDROID-PORT: Support optional stream selection [N20] while enforcing U16 single-track default
		if (settings->video_stream_selection >= 0) {
			int idx = settings->video_stream_selection;
			if (idx >= (int)av->format->nb_streams ||
			    av->format->streams[idx]->codecpar->codec_type != AVMEDIA_TYPE_VIDEO) {
				settings->abort_status = PSXAVENC_INVALID_ARGUMENT;
				psxavenc_error_set(settings->err, PSXAVENC_INVALID_ARGUMENT, "select_video", -1, -1, 0, 0,
				                   "Selected video stream index %d is invalid", idx);
				goto fail;
			}
			av->video_stream_index = idx;
		} else {
			for (unsigned int i = 0; i < av->format->nb_streams; i++) {
				if (av->format->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
					if (av->video_stream_index >= 0) {
						psxavenc_log_emit(PSXAVENC_LOG_ERROR, "Input file must have a single video track");
						settings->abort_status = PSXAVENC_MULTIPLE_STREAMS;
						psxavenc_error_set(settings->err, PSXAVENC_MULTIPLE_STREAMS, "select_video", -1, -1, 0, 0,
						                   "Input file must have a single video track");
						goto fail;
					}
					av->video_stream_index = (int)i;
				}
			}
		}
		if (video_required && av->video_stream_index == -1) {
			psxavenc_log_emit(PSXAVENC_LOG_ERROR, "Input file has no video data");
			settings->abort_status = PSXAVENC_NO_STREAM;
			psxavenc_error_set(settings->err, PSXAVENC_NO_STREAM, "select_video", -1, -1, 0, 0,
			                   "Input file has no video data");
			goto fail;
		}
	}

	av->audio_stream = (av->audio_stream_index != -1 ? av->format->streams[av->audio_stream_index] : NULL);
	av->video_stream = (av->video_stream_index != -1 ? av->format->streams[av->video_stream_index] : NULL);

	if (av->audio_stream != NULL) {
		const AVCodec *codec = avcodec_find_decoder(av->audio_stream->codecpar->codec_id);
		// ANDROID-PORT: Surface unsupported input codec clearly instead of passing NULL [B4][P5]
		if (codec == NULL) {
			const char *cname = avcodec_get_name(av->audio_stream->codecpar->codec_id);
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "open_audio_decoder", -1, -1, 0, 0,
			                   "Unsupported input audio codec: %s", cname ? cname : "unknown");
			goto fail;
		}
		av->audio_codec_context = avcodec_alloc_context3(codec);
		if (av->audio_codec_context == NULL) {
			settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
			psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "open_audio_decoder", -1, -1, ENOMEM, 0,
			                   "Failed to allocate audio codec context");
			goto fail;
		}
		int ret = avcodec_parameters_to_context(av->audio_codec_context, av->audio_stream->codecpar);
		if (ret < 0) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "open_audio_decoder", -1, -1, 0, ret,
			                   "Failed to copy audio codec parameters");
			goto fail;
		}
		ret = avcodec_open2(av->audio_codec_context, codec, NULL);
		if (ret < 0) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "open_audio_decoder", -1, -1, 0, ret,
			                   "Could not open audio decoder");
			goto fail;
		}

		AVChannelLayout layout;
		memset(&layout, 0, sizeof(layout));
		layout.nb_channels = settings->channels;
		if (settings->channels <= 2) {
			layout.order = AV_CHANNEL_ORDER_NATIVE;
			layout.u.mask = (settings->channels == 2) ? AV_CH_LAYOUT_STEREO : AV_CH_LAYOUT_MONO;
		} else {
			layout.order = AV_CHANNEL_ORDER_UNSPEC;
		}
		if (!settings->quiet && settings->channels > av->audio_codec_context->ch_layout.nb_channels) {
			psxavenc_log_emit(PSXAVENC_LOG_WARN, "Warning: input file has less than %d channels", settings->channels);
		}

		av->sample_count_mul = settings->channels;
		ret = swr_alloc_set_opts2(
			&av->resampler,
			&layout,
			AV_SAMPLE_FMT_S16,
			settings->frequency,
			&av->audio_codec_context->ch_layout,
			av->audio_codec_context->sample_fmt,
			av->audio_codec_context->sample_rate,
			0,
			NULL
		);
		if (ret < 0 || av->resampler == NULL) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "open_resampler", -1, -1, 0, ret,
			                   "Failed to configure audio resampler");
			goto fail;
		}
		if (settings->swresample_options != NULL && settings->swresample_options[0] != '\0') {
			ret = av_opt_set_from_string(av->resampler, settings->swresample_options, NULL, "=", ":,");
			if (ret < 0) {
				settings->abort_status = PSXAVENC_INVALID_ARGUMENT;
				psxavenc_error_set(settings->err, PSXAVENC_INVALID_ARGUMENT, "open_resampler", -1, -1, 0, ret,
				                   "Invalid libswresample options");
				goto fail;
			}
		}

		ret = swr_init(av->resampler);
		if (ret < 0) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "open_resampler", -1, -1, 0, ret,
			                   "swr_init() failed");
			goto fail;
		}
	}

	if (av->video_stream != NULL) {
		const AVCodec *codec = avcodec_find_decoder(av->video_stream->codecpar->codec_id);
		// ANDROID-PORT: Surface unsupported video codec clearly (e.g. AV1) [B4][P5]
		if (codec == NULL) {
			const char *cname = avcodec_get_name(av->video_stream->codecpar->codec_id);
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "open_video_decoder", -1, -1, 0, 0,
			                   "Unsupported input video codec: %s", cname ? cname : "unknown");
			goto fail;
		}
		av->video_codec_context = avcodec_alloc_context3(codec);
		if (av->video_codec_context == NULL) {
			settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
			psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "open_video_decoder", -1, -1, ENOMEM, 0,
			                   "Failed to allocate video codec context");
			goto fail;
		}
		int ret = avcodec_parameters_to_context(av->video_codec_context, av->video_stream->codecpar);
		if (ret < 0) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "open_video_decoder", -1, -1, 0, ret,
			                   "Failed to copy video codec parameters");
			goto fail;
		}
		ret = avcodec_open2(av->video_codec_context, codec, NULL);
		if (ret < 0) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "open_video_decoder", -1, -1, 0, ret,
			                   "Could not open video decoder");
			goto fail;
		}

		if (av->video_stream->nb_frames > 0) {
			settings->container_frame_count = av->video_stream->nb_frames;
		}

		if (!settings->quiet && (
			settings->video_width > av->video_codec_context->width ||
			settings->video_height > av->video_codec_context->height
		)) {
			psxavenc_log_emit(PSXAVENC_LOG_WARN, "Warning: input file has resolution lower than %dx%d",
				settings->video_width, settings->video_height
			);
		}
		// ANDROID-PORT: Compute final dimensions via shared planning function [N9][U15]
		{
			int final_w = settings->video_width;
			int final_h = settings->video_height;
			psxavenc_compute_video_dimensions(
				av->video_codec_context->width,
				av->video_codec_context->height,
				settings->video_width,
				settings->video_height,
				settings->ignore_aspect_ratio,
				&final_w,
				&final_h
			);
			settings->video_width = final_w;
			settings->video_height = final_h;
		}

		av->scaler = sws_getContext(
			av->video_codec_context->width,
			av->video_codec_context->height,
			av->video_codec_context->pix_fmt,
			settings->video_width,
			settings->video_height,
			AV_PIX_FMT_NV21,
			SWS_BICUBIC,
			NULL,
			NULL,
			NULL
		);
		if (av->scaler == NULL) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "open_scaler", -1, -1, 0, 0,
			                   "sws_getContext() failed");
			goto fail;
		}
		if (settings->swscale_options != NULL && settings->swscale_options[0] != '\0') {
			ret = av_opt_set_from_string(av->scaler, settings->swscale_options, NULL, "=", ":,");
			if (ret < 0) {
				settings->abort_status = PSXAVENC_INVALID_ARGUMENT;
				psxavenc_error_set(settings->err, PSXAVENC_INVALID_ARGUMENT, "open_scaler", -1, -1, 0, ret,
				                   "Invalid libswscale options");
				goto fail;
			}
		}

		av->video_frame_dst_size = 3 * settings->video_width * settings->video_height / 2;
	}

	av->frame = av_frame_alloc();
	if (av->frame == NULL) {
		settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
		psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "open_av", -1, -1, ENOMEM, 0,
		                   "av_frame_alloc() failed");
		goto fail;
	}

	return true;

fail:
	// ANDROID-PORT: Cleanup all allocated FFmpeg contexts on early failure [U9][N11]
	close_av_data(settings);
	return false;
}

// ANDROID-PORT: Checked audio resampling + queue append helper used by normal & drain paths [U14][N2][N13]
static bool append_audio_samples(settings_t *settings, const uint8_t *const *in_data, int in_samples)
{
	av_decoder_state_t *av = &(settings->decoder_state_av);
	int out_cap = swr_get_out_samples(av->resampler, in_samples);
	if (out_cap < 0) {
		settings->abort_status = PSXAVENC_INTERNAL;
		psxavenc_error_set(settings->err, PSXAVENC_INTERNAL, "resample", -1, -1, 0, out_cap,
		                   "swr_get_out_samples() failed");
		return false;
	}
	if (out_cap == 0) {
		return true;
	}

	size_t mul = (size_t)av->sample_count_mul;
	size_t buffer_size = sizeof(int16_t) * mul * (size_t)out_cap;
	uint8_t *tmp = calloc(1, buffer_size);
	if (tmp == NULL) {
		settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
		psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "resample", -1, -1, ENOMEM, 0,
		                   "Failed to allocate audio resample buffer");
		return false;
	}

	uint8_t *out_ptrs[1] = { tmp };
	int frame_sample_count = swr_convert(av->resampler, out_ptrs, out_cap, in_data, in_samples);
	if (frame_sample_count < 0) {
		free(tmp);
		settings->abort_status = PSXAVENC_INTERNAL;
		psxavenc_error_set(settings->err, PSXAVENC_INTERNAL, "resample", -1, -1, 0, frame_sample_count,
		                   "swr_convert() failed");
		return false;
	}

	if (frame_sample_count > 0) {
		size_t cur_samples = (size_t)settings->audio_sample_count;
		size_t add_samples = (size_t)frame_sample_count * mul;
		size_t tail_samples = (size_t)4032 * mul;
		size_t total_samples = cur_samples + add_samples + tail_samples;
		int16_t *new_buf = realloc(settings->audio_samples, total_samples * sizeof(int16_t));
		if (new_buf == NULL) {
			free(tmp);
			settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
			psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "resample", -1, -1, ENOMEM, 0,
			                   "Failed to grow audio sample queue");
			return false;
		}
		settings->audio_samples = new_buf;
		memcpy(&(settings->audio_samples[cur_samples]), tmp, add_samples * sizeof(int16_t));
		settings->audio_sample_count += (int)add_samples;
		memset(&(settings->audio_samples[settings->audio_sample_count]), 0, tail_samples * sizeof(int16_t));
	}

	free(tmp);
	return true;
}

static bool poll_av_packet_audio(settings_t *settings, AVPacket *packet)
{
	av_decoder_state_t* av = &(settings->decoder_state_av);
	if (av->audio_codec_context == NULL) {
		return true;
	}

	int ret = avcodec_send_packet(av->audio_codec_context, packet);
	if (ret < 0 && ret != AVERROR(EAGAIN) && ret != AVERROR_EOF) {
		return true;
	}

	for (;;) {
		ret = avcodec_receive_frame(av->audio_codec_context, av->frame);
		if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
			break;
		}
		if (ret < 0) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "decode_audio", -1, -1, 0, ret,
			                   "Audio decoder error");
			return false;
		}
		if (av->frame->pts != AV_NOPTS_VALUE && av->audio_stream != NULL) {
			double pts = ((double)av->frame->pts * (double)av->audio_stream->time_base.num) / (double)av->audio_stream->time_base.den;
			int64_t media_us = (int64_t)(pts * 1000000.0);
			if (media_us > settings->last_media_time_us) {
				settings->last_media_time_us = media_us;
			}
		}
		bool ok = append_audio_samples(settings, (const uint8_t *const *)av->frame->data, av->frame->nb_samples);
		av_frame_unref(av->frame);
		if (!ok) {
			return false;
		}
	}
	return true;
}

// ANDROID-PORT: Extracted video frame queue append with U21 tolerance, N24 frame accounting & queue cap
static bool consume_decoded_video_frame(settings_t *settings)
{
	av_decoder_state_t *av = &(settings->decoder_state_av);
	double pts_step = ((double)1.0 * (double)settings->video_fps_den) / (double)settings->video_fps_num;
	int plane_size = settings->video_width * settings->video_height;
	int dst_strides[2] = { settings->video_width, settings->video_width };
	const double eps = 1e-6;

	settings->frames_decoded += 1;

	if (!av->frame->width || !av->frame->height || !av->frame->data[0]) {
		settings->frames_dropped += 1;
		return true;
	}

	int64_t raw_pts = av->frame->pts;
	if (raw_pts == AV_NOPTS_VALUE) {
		raw_pts = av->frame->best_effort_timestamp;
	}
	double pts;
	if (raw_pts != AV_NOPTS_VALUE && av->video_stream != NULL && av->video_stream->time_base.den > 0) {
		pts = (((double)raw_pts) * (double)av->video_stream->time_base.num) / (double)av->video_stream->time_base.den;
	} else {
		pts = (settings->video_frame_count < 1) ? 0.0 : (av->video_next_pts + pts_step);
	}

	int64_t media_us = (int64_t)(pts * 1000000.0);
	if (media_us > settings->last_media_time_us) {
		settings->last_media_time_us = media_us;
	}

	// ANDROID-PORT: Apply U21 rounding tolerance to drop test [U21][N24]
	if (settings->video_frame_count >= 1 && (pts + eps * pts_step) < av->video_next_pts) {
		settings->frames_dropped += 1;
		return true;
	}
	if (settings->video_frame_count < 1) {
		av->video_next_pts = pts;
	} else {
		av->video_next_pts += pts_step;
	}

	// ANDROID-PORT: Apply U21 rounding tolerance to duplicate test [U21][N24]
	int dupe_frames = (int)ceil((pts - av->video_next_pts) / pts_step - eps);
	if (dupe_frames < 0) {
		dupe_frames = 0;
	}
	if (settings->video_frame_count < 1) {
		dupe_frames = 0;
	}

	// ANDROID-PORT: Safe size_t arithmetic and decoded-frame queue cap [U14][U20][N24d]
	size_t frame_bytes = (size_t)av->video_frame_dst_size;
	size_t new_count = (size_t)settings->video_frame_count + (size_t)dupe_frames + 1u;
	if (frame_bytes > 0 && new_count > (SIZE_MAX / frame_bytes)) {
		settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
		psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "video_queue",
		                   settings->frames_encoded, -1, ENOMEM, 0,
		                   "Video frame queue size overflow");
		return false;
	}
	size_t needed_bytes = new_count * frame_bytes;
	size_t cap_bytes = settings->decoded_queue_cap_bytes > 0
		? settings->decoded_queue_cap_bytes
		: (size_t)PSXAVENC_DEFAULT_QUEUE_CAP_BYTES;
	if (needed_bytes > cap_bytes) {
		settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
		psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "video_queue",
		                   settings->frames_encoded, -1, ENOMEM, 0,
		                   "queued decoded frames exceed the limit: the fixed audio interleave consumes audio faster than this file supplies it (U20); use a shorter clip, a smaller size, or time-proportional audio (N19)");
		return false;
	}

	uint8_t *new_frames = realloc(settings->video_frames, needed_bytes);
	if (new_frames == NULL) {
		settings->abort_status = PSXAVENC_OUT_OF_MEMORY;
		psxavenc_error_set(settings->err, PSXAVENC_OUT_OF_MEMORY, "video_queue",
		                   settings->frames_encoded, -1, ENOMEM, 0,
		                   "Out of memory growing decoded video frame queue (%zu bytes)", needed_bytes);
		return false;
	}
	settings->video_frames = new_frames;

	for (; dupe_frames > 0; dupe_frames--) {
		memcpy(
			settings->video_frames + frame_bytes * (size_t)settings->video_frame_count,
			settings->video_frames + frame_bytes * (size_t)(settings->video_frame_count - 1),
			frame_bytes
		);
		settings->video_frame_count += 1;
		settings->frames_duplicated += 1;
		av->video_next_pts += pts_step;
	}

	uint8_t *dst_frame = settings->video_frames + frame_bytes * (size_t)settings->video_frame_count;
	uint8_t *dst_pointers[2] = {
		dst_frame, dst_frame + plane_size
	};
	sws_scale(av->scaler, (const uint8_t *const *)av->frame->data, av->frame->linesize, 0, av->frame->height, dst_pointers, dst_strides);

	settings->video_frame_count += 1;
	return true;
}

static bool poll_av_packet_video(settings_t *settings, AVPacket *packet)
{
	av_decoder_state_t* av = &(settings->decoder_state_av);
	if (av->video_codec_context == NULL) {
		return true;
	}

	int ret = avcodec_send_packet(av->video_codec_context, packet);
	if (ret < 0 && ret != AVERROR(EAGAIN) && ret != AVERROR_EOF) {
		return true;
	}

	for (;;) {
		ret = avcodec_receive_frame(av->video_codec_context, av->frame);
		if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
			break;
		}
		if (ret < 0) {
			settings->abort_status = PSXAVENC_INPUT_UNSUPPORTED;
			psxavenc_error_set(settings->err, PSXAVENC_INPUT_UNSUPPORTED, "decode_video",
			                   settings->frames_encoded, -1, 0, ret,
			                   "Video decoder error");
			return false;
		}
		bool ok = consume_decoded_video_frame(settings);
		av_frame_unref(av->frame);
		if (!ok) {
			return false;
		}
	}
	return true;
}

// ANDROID-PORT: Drain video/audio decoders and resampler at EOF [U12][N13]
static bool drain_decoders_on_eof(settings_t *settings)
{
	av_decoder_state_t *av = &(settings->decoder_state_av);

	if (av->audio_codec_context != NULL && !av->audio_drained) {
		avcodec_send_packet(av->audio_codec_context, NULL);
		for (;;) {
			int ret = avcodec_receive_frame(av->audio_codec_context, av->frame);
			if (ret == AVERROR_EOF || ret == AVERROR(EAGAIN)) {
				break;
			}
			if (ret < 0) {
				break;
			}
			bool ok = append_audio_samples(settings, (const uint8_t *const *)av->frame->data, av->frame->nb_samples);
			av_frame_unref(av->frame);
			if (!ok) {
				return false;
			}
		}
		if (av->resampler != NULL) {
			if (!append_audio_samples(settings, NULL, 0)) {
				return false;
			}
		}
		av->audio_drained = true;
	}

	if (av->video_codec_context != NULL && !av->video_drained) {
		avcodec_send_packet(av->video_codec_context, NULL);
		for (;;) {
			int ret = avcodec_receive_frame(av->video_codec_context, av->frame);
			if (ret == AVERROR_EOF || ret == AVERROR(EAGAIN)) {
				break;
			}
			if (ret < 0) {
				break;
			}
			bool ok = consume_decoded_video_frame(settings);
			av_frame_unref(av->frame);
			if (!ok) {
				return false;
			}
		}
		av->video_drained = true;
	}

	return true;
}

bool poll_av_data(settings_t *settings)
{
	av_decoder_state_t* av = &(settings->decoder_state_av);
	AVPacket packet;

	if (settings->end_of_input || settings->abort_status != PSXAVENC_OK) {
		return false;
	}
	if (psxavenc_is_cancelled()) {
		settings->abort_status = PSXAVENC_CANCELLED;
		psxavenc_error_set(settings->err, PSXAVENC_CANCELLED, "demux", settings->frames_encoded, -1, 0, 0,
		                   "Cancelled by user");
		return false;
	}

	int ret = av_read_frame(av->format, &packet);
	if (ret >= 0) {
		bool ok = true;
		if (packet.stream_index == av->audio_stream_index) {
			ok = poll_av_packet_audio(settings, &packet);
		} else if (packet.stream_index == av->video_stream_index) {
			ok = poll_av_packet_video(settings, &packet);
		}
		av_packet_unref(&packet);
		return ok;
	} else {
		if (psxavenc_is_cancelled() || ret == AVERROR_EXIT) {
			settings->abort_status = PSXAVENC_CANCELLED;
			psxavenc_error_set(settings->err, PSXAVENC_CANCELLED, "demux", settings->frames_encoded, -1, 0, ret,
			                   "Cancelled by user");
			return false;
		}
		if (!drain_decoders_on_eof(settings)) {
			return false;
		}
		if (av->audio_stream && settings->audio_samples != NULL) {
			memset((settings->audio_samples) + (settings->audio_sample_count), 0, 4032 * av->sample_count_mul * sizeof(int16_t));
		}

		settings->end_of_input = true;
		return false;
	}
}

bool ensure_av_data(settings_t *settings, int needed_audio_samples, int needed_video_frames)
{
	while (settings->audio_sample_count < needed_audio_samples || settings->video_frame_count < needed_video_frames) {
		if (settings->abort_status != PSXAVENC_OK) {
			return false;
		}
		if (!poll_av_data(settings)) {
			if (settings->abort_status != PSXAVENC_OK) {
				return false;
			}
			return (settings->audio_sample_count || !needed_audio_samples)
				&& (settings->video_frame_count || !needed_video_frames);
		}
	}

	return true;
}

bool retire_av_data(settings_t *settings, int retired_audio_samples, int retired_video_frames)
{
	av_decoder_state_t* av = &(settings->decoder_state_av);

	// ANDROID-PORT: Replace assert with checked return [U11][N2]
	if (retired_audio_samples < 0 || retired_audio_samples > settings->audio_sample_count ||
	    retired_video_frames < 0 || retired_video_frames > settings->video_frame_count) {
		settings->abort_status = PSXAVENC_INTERNAL;
		psxavenc_error_set(settings->err, PSXAVENC_INTERNAL, "retire_av_data",
		                   settings->frames_encoded, -1, 0, 0,
		                   "Internal buffer retire underflow");
		return false;
	}

	int sample_size = sizeof(int16_t);
	if (settings->audio_sample_count > retired_audio_samples) {
		memmove(settings->audio_samples, settings->audio_samples + retired_audio_samples,
		        (size_t)(settings->audio_sample_count - retired_audio_samples) * (size_t)sample_size);
	}
	settings->audio_sample_count -= retired_audio_samples;

	int frame_size = av->video_frame_dst_size;
	if (settings->video_frame_count > retired_video_frames) {
		memmove(settings->video_frames, settings->video_frames + (size_t)retired_video_frames * (size_t)frame_size,
		        (size_t)(settings->video_frame_count - retired_video_frames) * (size_t)frame_size);
	}
	settings->video_frame_count -= retired_video_frames;
	return true;
}

void close_av_data(settings_t *settings)
{
	av_decoder_state_t* av = &(settings->decoder_state_av);

	av_frame_free(&(av->frame));
	swr_free(&(av->resampler));
	// ANDROID-PORT: Free swscale context and video codec context; remove avcodec_close and use avformat_close_input [U9][U13][N14]
	if (av->scaler != NULL) {
		sws_freeContext(av->scaler);
		av->scaler = NULL;
	}
	avcodec_free_context(&(av->audio_codec_context));
	avcodec_free_context(&(av->video_codec_context));
	psxavenc_avio_close_fd(&(av->format), &(av->avio_fd_ctx));
	free_mdec_buffers(settings);

	if (settings->audio_samples != NULL) {
		free(settings->audio_samples);
		settings->audio_samples = NULL;
	}
	if (settings->video_frames != NULL) {
		free(settings->video_frames);
		settings->video_frames = NULL;
	}
}
