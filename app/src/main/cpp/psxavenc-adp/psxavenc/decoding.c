/*
 * ANDROID-PORT: Altered from John-Spier/psxavenc-adp (d014a2f322238f31ae46304f37f6dc69241372a6).
 * Fixes close_av_data() leaks and avformat_close_input() ownership, removes
 * deprecated avcodec_close(), guards AV_NOPTS_VALUE, NULL derefs, odd RIFF
 * chunk padding, unchecked allocations, and adds open_av_data_ext() / cancel hooks.
 */
/*
psxavenc: MDEC video + SPU/XA-ADPCM audio encoder frontend

Copyright (c) 2019, 2020 Adrian "asie" Siekierka
Copyright (c) 2019 Ben "GreaseMonkey" Russell
Copyright (c) 2023, 2025 spicyjpeg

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

#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavcodec/avcodec.h>
#include <libavcodec/avdct.h>
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#include "args.h"
#include "decoding.h"

#define MAX_DUPE_FRAMES 120
#define AUDIO_PAD_SAMPLES 4032

enum {
	LOOP_TYPE_FORWARD,
	LOOP_TYPE_PING_PONG,
	LOOP_TYPE_BACKWARD
};

static void set_error(const decoder_open_opts_t *opts, const char *fmt, ...) {
	va_list ap;
	char msg[512];
	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);

	if (opts && opts->error_buf && opts->error_buf_size > 0) {
		snprintf(opts->error_buf, opts->error_buf_size, "%s", msg);
	}
	if (opts && opts->on_log) {
		opts->on_log(1, msg, opts->user_data);
	} else {
		fprintf(stderr, "%s\n", msg);
	}
}

static void emit_warn(const decoder_open_opts_t *opts, const args_t *args, const char *fmt, ...) {
	if (args->flags & FLAG_QUIET)
		return;
	va_list ap;
	char msg[512];
	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);

	if (opts && opts->on_log) {
		opts->on_log(0, msg, opts->user_data);
	} else {
		fprintf(stderr, "%s\n", msg);
	}
}

static int parse_wav_loop_point(AVIOContext *pb, const args_t *args, const decoder_open_opts_t *opts) {
	if (!pb || !pb->seekable) {
		emit_warn(opts, args, "Warning: input file is not seekable, cannot parse loop points");
		return -1;
	}

	int64_t saved_file_pos = avio_tell(pb);
	int start_offset = -1;

	if (avio_seek(pb, 0, SEEK_SET) != 0)
		return -1;

	uint32_t riff = avio_rl32(pb);
	avio_rl32(pb); // File size
	uint32_t wave = avio_rl32(pb);
	if (riff != MKTAG('R', 'I', 'F', 'F') || wave != MKTAG('W', 'A', 'V', 'E')) {
		avio_seek(pb, saved_file_pos, SEEK_SET);
		return -1;
	}

	while (!avio_feof(pb)) {
		uint32_t chunk_type = avio_rl32(pb);
		uint32_t chunk_size = avio_rl32(pb);
		if (avio_feof(pb))
			break;

		if (chunk_type != MKTAG('s', 'm', 'p', 'l') || chunk_size < (sizeof(uint32_t) * 9)) {
			int64_t skip = (int64_t)chunk_size + (chunk_size & 1u);
			if (avio_skip(pb, skip) < 0)
				break;
			continue;
		}

		avio_rl32(pb); // Manufacturer ID
		avio_rl32(pb); // Product ID
		avio_rl32(pb); // Sample period (ns)
		avio_rl32(pb); // MIDI unity note number
		avio_rl32(pb); // MIDI pitch fraction
		avio_rl32(pb); // SMPTE format
		avio_rl32(pb); // SMPTE offset
		uint32_t loop_count = avio_rl32(pb);
		avio_rl32(pb); // Additional data size

		if (loop_count == 0)
			break;
		if (loop_count > 1)
			emit_warn(opts, args, "Warning: input file has %d loop points, using first one", (int)loop_count);

		if (chunk_size < sizeof(uint32_t) * 15)
			break;

		avio_rl32(pb); // Loop ID
		uint32_t loop_type = avio_rl32(pb);
		start_offset = (int)avio_rl32(pb);
		avio_rl32(pb); // End offset
		avio_rl32(pb); // Sample fraction
		uint32_t play_count = avio_rl32(pb);

		if (loop_type != LOOP_TYPE_FORWARD) {
			emit_warn(opts, args, "Warning: treating %s loop as forward loop",
				(loop_type == LOOP_TYPE_PING_PONG) ? "ping-pong" : "backward");
		}
		if (play_count != 0) {
			emit_warn(opts, args, "Warning: treating loop repeating %d times as endless loop", (int)play_count);
		}
		break;
	}

	avio_seek(pb, saved_file_pos, SEEK_SET);
	return start_offset;
}

static bool decode_frame(AVCodecContext *codec, AVFrame *frame, int *frame_size, AVPacket *packet) {
	if (packet != NULL) {
		int sret = avcodec_send_packet(codec, packet);
		if (sret < 0 && sret != AVERROR(EAGAIN))
			return false;
	}

	int ret = avcodec_receive_frame(codec, frame);
	if (ret >= 0) {
		*frame_size = ret;
		return true;
	}
	if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
		*frame_size = -1;
		return true;
	}
	return false;
}

bool open_av_data_ext(decoder_t *decoder, const args_t *args, int flags, const decoder_open_opts_t *opts) {
	memset(decoder, 0, sizeof(*decoder));
	decoder->video_width = args->video_width;
	decoder->video_height = args->video_height;
	decoder->video_fps_num = args->str_fps_num;
	decoder->video_fps_den = args->str_fps_den;

	decoder_state_t *av = &(decoder->state);
	av->audio_stream_index = -1;
	av->video_stream_index = -1;
	av->sample_count_mul = (args->audio_channels > 0) ? args->audio_channels : 1;

	if (args->flags & FLAG_QUIET)
		av_log_set_level(AV_LOG_QUIET);

	av->format = avformat_alloc_context();
	if (!av->format) {
		set_error(opts, "Out of memory allocating AVFormatContext");
		return false;
	}

	if (opts && opts->custom_pb) {
		av->format->pb = opts->custom_pb;
		av->format->flags |= AVFMT_FLAG_CUSTOM_IO;
		av->custom_io = true;
	}

	const char *open_path = (av->custom_io) ? NULL : args->input_file;
	if (avformat_open_input(&(av->format), open_path, NULL, NULL) < 0) {
		set_error(opts, "Failed to open input media");
		// On failure, avformat_open_input frees av->format and sets it to NULL.
		return false;
	}
	if (avformat_find_stream_info(av->format, NULL) < 0) {
		set_error(opts, "Failed to probe input stream info");
		close_av_data(decoder);
		return false;
	}

	if (av->format->duration != AV_NOPTS_VALUE && av->format->duration > 0) {
		av->duration_sec = (double)av->format->duration / (double)AV_TIME_BASE;
	}

	if (flags & DECODER_USE_AUDIO) {
		if (opts && opts->preferred_audio_stream >= 0 &&
			(unsigned int)opts->preferred_audio_stream < av->format->nb_streams &&
			av->format->streams[opts->preferred_audio_stream]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
			av->audio_stream_index = opts->preferred_audio_stream;
		} else {
			for (unsigned int i = 0; i < av->format->nb_streams; i++) {
				if (av->format->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
					if (av->audio_stream_index < 0) {
						av->audio_stream_index = (int)i;
					} else if (!opts) {
						set_error(opts, "Input file must have a single audio track");
						close_av_data(decoder);
						return false;
					}
				}
			}
		}

		if ((flags & DECODER_AUDIO_REQUIRED) && av->audio_stream_index == -1) {
			set_error(opts, "Input file has no audio track");
			close_av_data(decoder);
			return false;
		}
	}

	if (flags & DECODER_USE_VIDEO) {
		if (opts && opts->preferred_video_stream >= 0 &&
			(unsigned int)opts->preferred_video_stream < av->format->nb_streams &&
			av->format->streams[opts->preferred_video_stream]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
			av->video_stream_index = opts->preferred_video_stream;
		} else {
			for (unsigned int i = 0; i < av->format->nb_streams; i++) {
				if (av->format->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
					if (av->video_stream_index < 0) {
						av->video_stream_index = (int)i;
					} else if (!opts) {
						set_error(opts, "Input file must have a single video track");
						close_av_data(decoder);
						return false;
					}
				}
			}
		}

		if ((flags & DECODER_VIDEO_REQUIRED) && av->video_stream_index == -1) {
			set_error(opts, "Input file has no video track");
			close_av_data(decoder);
			return false;
		}
	}

	av->audio_stream = (av->audio_stream_index != -1 ? av->format->streams[av->audio_stream_index] : NULL);
	av->video_stream = (av->video_stream_index != -1 ? av->format->streams[av->video_stream_index] : NULL);

	if (av->audio_stream != NULL) {
		const AVCodec *codec = avcodec_find_decoder(av->audio_stream->codecpar->codec_id);
		if (!codec) {
			set_error(opts, "Unsupported audio decoder for codec id %d", (int)av->audio_stream->codecpar->codec_id);
			close_av_data(decoder);
			return false;
		}
		av->audio_codec_context = avcodec_alloc_context3(codec);
		if (av->audio_codec_context == NULL) {
			set_error(opts, "Out of memory allocating audio decoder context");
			close_av_data(decoder);
			return false;
		}
		if (avcodec_parameters_to_context(av->audio_codec_context, av->audio_stream->codecpar) < 0) {
			set_error(opts, "Failed to copy audio codec parameters");
			close_av_data(decoder);
			return false;
		}
		if (avcodec_open2(av->audio_codec_context, codec, NULL) < 0) {
			set_error(opts, "Failed to open audio decoder");
			close_av_data(decoder);
			return false;
		}

		AVChannelLayout layout;
		av_channel_layout_default(&layout, args->audio_channels);

		if (args->audio_channels > av->audio_codec_context->ch_layout.nb_channels) {
			emit_warn(opts, args, "Warning: input file has fewer than %d channels", args->audio_channels);
		}

		av->sample_count_mul = args->audio_channels;

		int swr_ret = swr_alloc_set_opts2(
			&av->resampler,
			&layout,
			AV_SAMPLE_FMT_S16,
			args->audio_frequency,
			&av->audio_codec_context->ch_layout,
			av->audio_codec_context->sample_fmt,
			av->audio_codec_context->sample_rate,
			0,
			NULL
		);
		av_channel_layout_uninit(&layout);
		if (swr_ret < 0) {
			set_error(opts, "Failed to configure audio resampler");
			close_av_data(decoder);
			return false;
		}
		if (args->swresample_options && args->swresample_options[0] != '\0') {
			if (av_opt_set_from_string(av->resampler, args->swresample_options, NULL, "=", ":,") < 0) {
				set_error(opts, "Invalid swresample options: %s", args->swresample_options);
				close_av_data(decoder);
				return false;
			}
		}
		if (swr_init(av->resampler) < 0) {
			set_error(opts, "Failed to initialize audio resampler");
			close_av_data(decoder);
			return false;
		}
	}

	if (av->video_stream != NULL) {
		const AVCodec *codec = avcodec_find_decoder(av->video_stream->codecpar->codec_id);
		if (!codec) {
			set_error(opts, "Unsupported video decoder for codec id %d", (int)av->video_stream->codecpar->codec_id);
			close_av_data(decoder);
			return false;
		}
		av->video_codec_context = avcodec_alloc_context3(codec);
		if (av->video_codec_context == NULL) {
			set_error(opts, "Out of memory allocating video decoder context");
			close_av_data(decoder);
			return false;
		}
		if (avcodec_parameters_to_context(av->video_codec_context, av->video_stream->codecpar) < 0) {
			set_error(opts, "Failed to copy video codec parameters");
			close_av_data(decoder);
			return false;
		}
		if (avcodec_open2(av->video_codec_context, codec, NULL) < 0) {
			set_error(opts, "Failed to open video decoder");
			close_av_data(decoder);
			return false;
		}

		if (av->video_codec_context->width <= 0 || av->video_codec_context->height <= 0) {
			set_error(opts, "Input video has invalid dimensions");
			close_av_data(decoder);
			return false;
		}

		if (decoder->video_width > av->video_codec_context->width || decoder->video_height > av->video_codec_context->height) {
			emit_warn(opts, args, "Warning: input file has resolution lower than %dx%d", decoder->video_width, decoder->video_height);
		}

		if (!(args->flags & FLAG_BS_IGNORE_ASPECT)) {
			double src_ratio = (double)av->video_codec_context->width / (double)av->video_codec_context->height;
			double dst_ratio = (double)decoder->video_width / (double)decoder->video_height;

			if (src_ratio < dst_ratio)
				decoder->video_width = ((int)round((double)decoder->video_height * src_ratio) + 15) & ~15;
			else
				decoder->video_height = ((int)round((double)decoder->video_width / src_ratio) + 15) & ~15;

			if (decoder->video_width < 16) decoder->video_width = 16;
			if (decoder->video_height < 16) decoder->video_height = 16;
			if (decoder->video_width > 640) decoder->video_width = 640;
			if (decoder->video_height > 512) decoder->video_height = 512;
		}

		av->scaler = sws_getContext(
			av->video_codec_context->width,
			av->video_codec_context->height,
			av->video_codec_context->pix_fmt,
			decoder->video_width,
			decoder->video_height,
			AV_PIX_FMT_NV21,
			SWS_BICUBIC,
			NULL,
			NULL,
			NULL
		);
		if (av->scaler == NULL) {
			set_error(opts, "Failed to create video scaler context");
			close_av_data(decoder);
			return false;
		}
		if (sws_setColorspaceDetails(
			av->scaler,
			sws_getCoefficients(av->video_codec_context->colorspace),
			av->video_codec_context->color_range == AVCOL_RANGE_JPEG,
			sws_getCoefficients(SWS_CS_ITU601),
			true,
			0,
			1 << 16,
			1 << 16
		) < 0) {
			emit_warn(opts, args, "Warning: sws_setColorspaceDetails returned non-zero");
		}
		if (args->swscale_options && args->swscale_options[0] != '\0') {
			if (av_opt_set_from_string(av->scaler, args->swscale_options, NULL, "=", ":,") < 0) {
				set_error(opts, "Invalid swscale options: %s", args->swscale_options);
				close_av_data(decoder);
				return false;
			}
		}

		av->video_frame_dst_size = (3 * decoder->video_width * decoder->video_height) / 2;
	}

	av->frame = av_frame_alloc();
	if (av->frame == NULL) {
		set_error(opts, "Out of memory allocating AVFrame");
		close_av_data(decoder);
		return false;
	}

	return true;
}

bool open_av_data(decoder_t *decoder, const args_t *args, int flags) {
	return open_av_data_ext(decoder, args, flags, NULL);
}

int get_av_loop_point(decoder_t *decoder, const args_t *args) {
	decoder_state_t *av = &(decoder->state);

	if (av->format && av->format->iformat && av->format->iformat->name &&
		strcmp(av->format->iformat->name, "wav") == 0 && av->audio_stream != NULL) {
		int start_offset = parse_wav_loop_point(av->format->pb, args, NULL);

		if (start_offset >= 0 && av->audio_codec_context && av->audio_codec_context->sample_rate > 0) {
			double pts = (double)start_offset / (double)av->audio_codec_context->sample_rate;
			int loop_point = (int)round(pts * 1000.0);

			if (!(args->flags & FLAG_QUIET))
				fprintf(stderr, "Detected loop point (from smpl data): %d ms\n", loop_point);
			return loop_point;
		}
	}

	if (av->format) {
		AVDictionaryEntry *loop_start_tag = av_dict_get(av->format->metadata, "loop_start", 0, 0);
		if (loop_start_tag != NULL && loop_start_tag->value != NULL) {
			int loop_point = (int)((strtoll(loop_start_tag->value, NULL, 10) * 1000) / AV_TIME_BASE);
			if (!(args->flags & FLAG_QUIET))
				fprintf(stderr, "Detected loop point (from metadata): %d ms\n", loop_point);
			return loop_point;
		}

		if (av->format->nb_chapters > 0) {
			if (av->format->nb_chapters > 1 && !(args->flags & FLAG_QUIET))
				fprintf(stderr, "Warning: input file has %d chapters, using first one as loop point\n", av->format->nb_chapters);

			AVChapter *chapter = av->format->chapters[0];
			if (chapter->time_base.den > 0) {
				double pts = (double)chapter->start * (double)chapter->time_base.num / (double)chapter->time_base.den;
				int loop_point = (int)round(pts * 1000.0);
				if (!(args->flags & FLAG_QUIET))
					fprintf(stderr, "Detected loop point (from first chapter): %d ms\n", loop_point);
				return loop_point;
			}
		}
	}

	return -1;
}

static bool ensure_audio_capacity(decoder_t *decoder, int64_t needed_total) {
	decoder_state_t *av = &(decoder->state);
	if (needed_total <= av->audio_samples_capacity && decoder->audio_samples != NULL)
		return true;
	int64_t new_cap = (av->audio_samples_capacity > 0) ? av->audio_samples_capacity * 2 : 32768;
	if (new_cap < needed_total)
		new_cap = needed_total;
	int16_t *resized = realloc(decoder->audio_samples, (size_t)new_cap * sizeof(int16_t));
	if (!resized) {
		decoder->error_occurred = true;
		return false;
	}
	decoder->audio_samples = resized;
	av->audio_samples_capacity = new_cap;
	return true;
}

static bool ensure_video_capacity(decoder_t *decoder, int64_t needed_frames) {
	decoder_state_t *av = &(decoder->state);
	if (needed_frames <= av->video_frames_capacity && decoder->video_frames != NULL)
		return true;
	int64_t new_cap = (av->video_frames_capacity > 0) ? av->video_frames_capacity * 2 : 16;
	if (new_cap < needed_frames)
		new_cap = needed_frames;
	uint8_t *resized = realloc(decoder->video_frames, (size_t)new_cap * (size_t)av->video_frame_dst_size);
	if (!resized) {
		decoder->error_occurred = true;
		return false;
	}
	decoder->video_frames = resized;
	av->video_frames_capacity = new_cap;
	return true;
}

static void poll_av_packet_audio(decoder_t *decoder, AVPacket *packet) {
	decoder_state_t *av = &(decoder->state);
	int frame_size = -1;

	if (!decode_frame(av->audio_codec_context, av->frame, &frame_size, packet) || frame_size < 0)
		return;

	if (av->audio_stream && av->frame->pts != AV_NOPTS_VALUE && av->audio_stream->time_base.den > 0) {
		double t = (double)av->frame->pts * (double)av->audio_stream->time_base.num / (double)av->audio_stream->time_base.den;
		if (t > av->last_pts_sec)
			av->last_pts_sec = t;
	}

	int frame_sample_count = swr_get_out_samples(av->resampler, av->frame->nb_samples);
	if (frame_sample_count <= 0)
		return;

	size_t buffer_size = sizeof(int16_t) * (size_t)av->sample_count_mul * (size_t)frame_sample_count;
	uint8_t *buffer = calloc(1, buffer_size);
	if (!buffer) {
		decoder->error_occurred = true;
		return;
	}

	int converted = swr_convert(
		av->resampler,
		&buffer,
		frame_sample_count,
		(const uint8_t**)av->frame->data,
		av->frame->nb_samples
	);
	if (converted > 0) {
		int64_t add_samples = (int64_t)converted * av->sample_count_mul;
		int64_t pad_samples = (int64_t)AUDIO_PAD_SAMPLES * av->sample_count_mul;
		if (ensure_audio_capacity(decoder, (int64_t)decoder->audio_sample_count + add_samples + pad_samples)) {
			memcpy(
				&(decoder->audio_samples[decoder->audio_sample_count]),
				buffer,
				sizeof(int16_t) * (size_t)add_samples
			);
			decoder->audio_sample_count += (int)add_samples;
		}
	}
	free(buffer);
}

static void poll_av_packet_video(decoder_t *decoder, AVPacket *packet) {
	decoder_state_t *av = &(decoder->state);
	int frame_size = -1;

	if (!decode_frame(av->video_codec_context, av->frame, &frame_size, packet) || frame_size < 0)
		return;
	if (!av->frame->width || !av->frame->height || !av->frame->data[0])
		return;

	double pts_step = (double)decoder->video_fps_den / (double)decoder->video_fps_num;
	double pts;
	if (av->frame->pts != AV_NOPTS_VALUE && av->video_stream->time_base.den > 0) {
		pts = (double)av->frame->pts * (double)av->video_stream->time_base.num / (double)av->video_stream->time_base.den;
	} else {
		pts = (decoder->video_frame_count < 1) ? 0.0 : av->video_next_pts + pts_step;
	}

	if (pts > av->last_pts_sec)
		av->last_pts_sec = pts;

	if (decoder->video_frame_count >= 1 && pts < av->video_next_pts)
		return;
	if (decoder->video_frame_count < 1)
		av->video_next_pts = pts;
	else
		av->video_next_pts += pts_step;

	int dupe_frames = 0;
	if (decoder->video_frame_count >= 1) {
		dupe_frames = (int)ceil((pts - av->video_next_pts) / pts_step);
		if (dupe_frames < 0) dupe_frames = 0;
		if (dupe_frames > MAX_DUPE_FRAMES) dupe_frames = MAX_DUPE_FRAMES;
	}

	if (!ensure_video_capacity(decoder, (int64_t)decoder->video_frame_count + dupe_frames + 1))
		return;

	for (; dupe_frames > 0; dupe_frames--) {
		memcpy(
			decoder->video_frames + (size_t)av->video_frame_dst_size * (size_t)decoder->video_frame_count,
			decoder->video_frames + (size_t)av->video_frame_dst_size * (size_t)(decoder->video_frame_count - 1),
			(size_t)av->video_frame_dst_size
		);
		decoder->video_frame_count += 1;
		av->video_next_pts += pts_step;
	}

	int plane_size = decoder->video_width * decoder->video_height;
	int dst_strides[2] = { decoder->video_width, decoder->video_width };
	uint8_t *dst_frame = decoder->video_frames + (size_t)av->video_frame_dst_size * (size_t)decoder->video_frame_count;
	uint8_t *dst_pointers[2] = { dst_frame, dst_frame + plane_size };

	sws_scale(
		av->scaler,
		(const uint8_t *const *) av->frame->data,
		av->frame->linesize,
		0,
		av->frame->height,
		dst_pointers,
		dst_strides
	);

	decoder->video_frame_count += 1;
}

bool poll_av_data_ext(decoder_t *decoder, bool (*is_cancelled)(void *), void *user_data) {
	decoder_state_t *av = &(decoder->state);

	if (decoder->end_of_input || decoder->error_occurred)
		return false;

	if (is_cancelled && is_cancelled(user_data)) {
		decoder->cancelled = true;
		decoder->end_of_input = true;
		return false;
	}

	AVPacket *packet = av_packet_alloc();
	if (!packet) {
		decoder->error_occurred = true;
		decoder->end_of_input = true;
		return false;
	}

	if (av_read_frame(av->format, packet) >= 0) {
		if (packet->stream_index == av->audio_stream_index)
			poll_av_packet_audio(decoder, packet);
		else if (packet->stream_index == av->video_stream_index)
			poll_av_packet_video(decoder, packet);

		av_packet_free(&packet);
		return !decoder->error_occurred;
	} else {
		av_packet_free(&packet);
		// Pad audio tail safely with zero samples (guard against NULL audio_samples).
		if (av->audio_stream) {
			int64_t pad_samples = (int64_t)AUDIO_PAD_SAMPLES * av->sample_count_mul;
			if (ensure_audio_capacity(decoder, (int64_t)decoder->audio_sample_count + pad_samples)) {
				memset(
					decoder->audio_samples + decoder->audio_sample_count,
					0,
					(size_t)pad_samples * sizeof(int16_t)
				);
			}
		}
		decoder->end_of_input = true;
		return false;
	}
}

bool poll_av_data(decoder_t *decoder) {
	return poll_av_data_ext(decoder, NULL, NULL);
}

bool ensure_av_data_ext(
	decoder_t *decoder,
	int needed_audio_samples,
	int needed_video_frames,
	bool (*is_cancelled)(void *),
	void *user_data
) {
	while (
		(needed_audio_samples && decoder->audio_sample_count <= needed_audio_samples) ||
		(needed_video_frames && decoder->video_frame_count <= needed_video_frames)
	) {
		if (!poll_av_data_ext(decoder, is_cancelled, user_data)) {
			if (decoder->cancelled || decoder->error_occurred)
				return false;
			return
				(decoder->audio_sample_count || !needed_audio_samples) &&
				(decoder->video_frame_count || !needed_video_frames);
		}
	}
	return true;
}

bool ensure_av_data(decoder_t *decoder, int needed_audio_samples, int needed_video_frames) {
	return ensure_av_data_ext(decoder, needed_audio_samples, needed_video_frames, NULL, NULL);
}

void retire_av_data(decoder_t *decoder, int retired_audio_samples, int retired_video_frames) {
	if (retired_audio_samples > decoder->audio_sample_count)
		retired_audio_samples = decoder->audio_sample_count;
	if (retired_video_frames > decoder->video_frame_count)
		retired_video_frames = decoder->video_frame_count;

	int sample_size = (int)sizeof(int16_t);
	int frame_size = decoder->state.video_frame_dst_size;

	if (retired_audio_samples > 0 && decoder->audio_sample_count > retired_audio_samples) {
		memmove(
			decoder->audio_samples,
			decoder->audio_samples + retired_audio_samples,
			(size_t)(decoder->audio_sample_count - retired_audio_samples) * (size_t)sample_size
		);
	}
	if (retired_video_frames > 0 && decoder->video_frame_count > retired_video_frames && frame_size > 0) {
		memmove(
			decoder->video_frames,
			decoder->video_frames + (size_t)retired_video_frames * (size_t)frame_size,
			(size_t)(decoder->video_frame_count - retired_video_frames) * (size_t)frame_size
		);
	}

	decoder->audio_sample_count -= retired_audio_samples;
	decoder->video_frame_count -= retired_video_frames;
}

void close_av_data(decoder_t *decoder) {
	if (!decoder)
		return;
	decoder_state_t *av = &(decoder->state);

	if (av->frame)
		av_frame_free(&(av->frame));
	if (av->resampler)
		swr_free(&(av->resampler));
	if (av->scaler) {
		sws_freeContext(av->scaler);
		av->scaler = NULL;
	}
	if (av->audio_codec_context)
		avcodec_free_context(&(av->audio_codec_context));
	if (av->video_codec_context)
		avcodec_free_context(&(av->video_codec_context));
	if (av->format) {
		if (av->custom_io) {
			// Caller owns AVIOContext lifecycle when AVFMT_FLAG_CUSTOM_IO is set.
			av->format->pb = NULL;
			avformat_close_input(&(av->format));
		} else {
			avformat_close_input(&(av->format));
		}
	}

	if (decoder->audio_samples != NULL) {
		free(decoder->audio_samples);
		decoder->audio_samples = NULL;
	}
	if (decoder->video_frames != NULL) {
		free(decoder->video_frames);
		decoder->video_frames = NULL;
	}
	av->audio_samples_capacity = 0;
	av->video_frames_capacity = 0;
}
