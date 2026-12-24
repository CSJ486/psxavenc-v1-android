#include "psxavenc_preview_internal.h"
#include "psxavenc_api.h"
#include "psxavenc_log.h"

#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool copy_or_convert_yuv420_frame(psx_preview_t *p, AVFrame *src, pv_vframe_t *dst) {
	if (!p || !src || !dst || src->width <= 0 || src->height <= 0) return false;
	int w = src->width & ~1;
	int h = src->height & ~1;
	if (w < 2 || h < 2) return false;
	if (!pv_ensure_vframe_buf(dst, w, h)) return false;

	if (src->format == AV_PIX_FMT_YUV420P || src->format == AV_PIX_FMT_YUVJ420P) {
		for (int r = 0; r < h; r++) {
			memcpy(dst->y + (size_t)r * (size_t)dst->y_stride,
			       src->data[0] + (size_t)r * (size_t)src->linesize[0], (size_t)w);
		}
		int cw = w / 2, ch = h / 2;
		for (int r = 0; r < ch; r++) {
			memcpy(dst->u + (size_t)r * (size_t)dst->u_stride,
			       src->data[1] + (size_t)r * (size_t)src->linesize[1], (size_t)cw);
			memcpy(dst->v + (size_t)r * (size_t)dst->v_stride,
			       src->data[2] + (size_t)r * (size_t)src->linesize[2], (size_t)cw);
		}
		dst->width = w;
		dst->height = h;
		dst->full_range = (src->format == AV_PIX_FMT_YUVJ420P || src->color_range == AVCOL_RANGE_JPEG);
		return true;
	}

	/* Convert any non-YUV420P pixel format (NV12, YUV422P, YUV444P, RGB24, etc.) via libswscale. */
	if (!p->ff_sws || p->ff_sws_w != src->width || p->ff_sws_h != src->height || p->ff_sws_fmt != src->format) {
		if (p->ff_sws) {
			sws_freeContext(p->ff_sws);
			p->ff_sws = NULL;
		}
		p->ff_sws = sws_getContext(src->width, src->height, (enum AVPixelFormat)src->format,
		                           w, h, AV_PIX_FMT_YUV420P,
		                           SWS_BILINEAR, NULL, NULL, NULL);
		if (!p->ff_sws) {
			snprintf(p->error_msg, sizeof(p->error_msg), "Failed to initialize color converter (swscale)");
			return false;
		}
		p->ff_sws_w = src->width;
		p->ff_sws_h = src->height;
		p->ff_sws_fmt = src->format;
	}

	uint8_t *dst_planes[4] = { dst->y, dst->u, dst->v, NULL };
	int dst_strides[4] = { dst->y_stride, dst->u_stride, dst->v_stride, 0 };
	int out_h = sws_scale(p->ff_sws,
	                      (const uint8_t *const *)src->data, src->linesize,
	                      0, src->height, dst_planes, dst_strides);
	if (out_h <= 0) {
		snprintf(p->error_msg, sizeof(p->error_msg), "Color conversion (sws_scale) failed");
		return false;
	}
	dst->width = w;
	dst->height = h;
	dst->full_range = (src->color_range == AVCOL_RANGE_JPEG);
	return true;
}

bool pv_ff_open(psx_preview_t *p, int fd, const char *name_hint) {
	psxavenc_error_t err;
	psxavenc_error_clear(&err);
	AVFormatContext *fmt = NULL;
	psxavenc_avio_fd_ctx_t *avio = NULL;

	if (psxavenc_avio_open_fd(fd, name_hint, &fmt, &avio, &err) != PSXAVENC_OK) {
		snprintf(p->error_msg, sizeof(p->error_msg), "%.255s",
		         err.message[0] ? err.message : "Unsupported or damaged media file");
		snprintf(p->failure_stage, sizeof(p->failure_stage), "FFMPEG_OPEN");
		return false;
	}

	p->ff_fmt = fmt;
	p->ff_avio = avio;
	p->ff_v_idx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
	p->ff_a_idx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);

	if (p->ff_v_idx >= 0) {
		AVStream *vs = fmt->streams[p->ff_v_idx];
		const AVCodec *vc = avcodec_find_decoder(vs->codecpar->codec_id);
		if (vc) {
			AVCodecContext *vctx = avcodec_alloc_context3(vc);
			if (vctx && avcodec_parameters_to_context(vctx, vs->codecpar) >= 0) {
				vctx->thread_count = 2;
				if (avcodec_open2(vctx, vc, NULL) >= 0) {
					p->ff_v_ctx = vctx;
					p->ff_v_frame = av_frame_alloc();
					p->has_video = (p->ff_v_frame != NULL);
					p->width = vctx->width;
					p->height = vctx->height;
					snprintf(p->video_codec, sizeof(p->video_codec), "%s", vc->name ? vc->name : "unknown");
					AVRational fr = av_guess_frame_rate(fmt, vs, NULL);
					if (fr.num > 0 && fr.den > 0) {
						p->fps_num = fr.num;
						p->fps_den = fr.den;
					} else {
						p->fps_num = 15;
						p->fps_den = 1;
					}
				} else {
					snprintf(p->error_msg, sizeof(p->error_msg), "Failed to open video decoder: %s", vc->name ? vc->name : "unknown");
					snprintf(p->failure_stage, sizeof(p->failure_stage), "VIDEO_DECODER_INIT");
					avcodec_free_context(&vctx);
				}
			} else if (vctx) {
				avcodec_free_context(&vctx);
			}
		} else {
			snprintf(p->error_msg, sizeof(p->error_msg), "Unsupported video codec id=%d", (int)vs->codecpar->codec_id);
			snprintf(p->failure_stage, sizeof(p->failure_stage), "VIDEO_DECODER_FIND");
		}
	}

	if (p->ff_a_idx >= 0) {
		AVStream *as = fmt->streams[p->ff_a_idx];
		const AVCodec *ac = avcodec_find_decoder(as->codecpar->codec_id);
		if (ac) {
			AVCodecContext *actx = avcodec_alloc_context3(ac);
			if (actx && avcodec_parameters_to_context(actx, as->codecpar) >= 0 &&
			    avcodec_open2(actx, ac, NULL) >= 0) {
				int out_ch = (actx->ch_layout.nb_channels >= 2) ? 2 : 1;
				int out_sr = actx->sample_rate > 0 ? actx->sample_rate : 44100;
				AVChannelLayout out_layout;
				av_channel_layout_default(&out_layout, out_ch);
				struct SwrContext *swr = NULL;
				int sr = swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_S16, out_sr,
				                             &actx->ch_layout, actx->sample_fmt, out_sr, 0, NULL);
				av_channel_layout_uninit(&out_layout);
				if (sr >= 0 && swr_init(swr) >= 0) {
					p->ff_a_ctx = actx;
					p->ff_swr = swr;
					p->ff_a_frame = av_frame_alloc();
					p->has_audio = (p->ff_a_frame != NULL);
					p->sample_rate = out_sr;
					p->channels = out_ch;
					p->bits_per_sample = 16;
					snprintf(p->audio_codec, sizeof(p->audio_codec), "%s", ac->name ? ac->name : "unknown");
				} else {
					if (swr) swr_free(&swr);
					avcodec_free_context(&actx);
				}
			} else if (actx) {
				avcodec_free_context(&actx);
			}
		}
	}

	if (!p->has_video && !p->has_audio) {
		if (!p->error_msg[0]) {
			snprintf(p->error_msg, sizeof(p->error_msg), "No playable audio or video streams found");
		}
		if (!p->failure_stage[0]) {
			snprintf(p->failure_stage, sizeof(p->failure_stage), "STREAM_DETECTION");
		}
		pv_ff_close(p);
		return false;
	}

	p->use_ffmpeg_demux = true;
	p->psx_format = -1;
	p->is_seekable = avio->seekable && fmt->duration > 0;
	if (fmt->duration > 0 && fmt->duration != AV_NOPTS_VALUE) {
		p->duration_ms = (fmt->duration * 1000LL) / AV_TIME_BASE;
	}
	snprintf(p->format_name, sizeof(p->format_name), "%s",
	         (fmt->iformat && fmt->iformat->name) ? fmt->iformat->name : "ffmpeg");
	return true;
}

void pv_ff_close(psx_preview_t *p) {
	if (p->ff_v_frame) av_frame_free(&p->ff_v_frame);
	if (p->ff_a_frame) av_frame_free(&p->ff_a_frame);
	if (p->ff_sws) {
		sws_freeContext(p->ff_sws);
		p->ff_sws = NULL;
	}
	p->ff_sws_w = p->ff_sws_h = p->ff_sws_fmt = 0;
	if (p->ff_swr) swr_free(&p->ff_swr);
	if (p->ff_v_ctx) avcodec_free_context(&p->ff_v_ctx);
	if (p->ff_a_ctx) avcodec_free_context(&p->ff_a_ctx);
	free(p->ff_pcm_scratch);
	p->ff_pcm_scratch = NULL;
	p->ff_pcm_scratch_cap = 0;
	psxavenc_avio_close_fd(&p->ff_fmt, &p->ff_avio);
	p->ff_v_idx = -1;
	p->ff_a_idx = -1;
}

static void push_ff_audio_frames(psx_preview_t *p, AVPacket *pkt) {
	if (!p->ff_a_ctx || !p->ff_swr || !p->ff_a_frame) return;
	int sr = avcodec_send_packet(p->ff_a_ctx, pkt);
	if (sr < 0 && sr != AVERROR(EAGAIN) && sr != AVERROR_EOF) {
		return;
	}
	while (avcodec_receive_frame(p->ff_a_ctx, p->ff_a_frame) >= 0) {
		int out_n = swr_get_out_samples(p->ff_swr, p->ff_a_frame->nb_samples);
		if (out_n > 0) {
			size_t bytes_cap = (size_t)out_n * (size_t)p->channels * sizeof(int16_t);
			if (bytes_cap > p->ff_pcm_scratch_cap) {
				uint8_t *nb = realloc(p->ff_pcm_scratch, bytes_cap);
				if (nb) {
					p->ff_pcm_scratch = nb;
					p->ff_pcm_scratch_cap = bytes_cap;
				}
			}
			if (p->ff_pcm_scratch && p->ff_pcm_scratch_cap >= bytes_cap) {
				uint8_t *out_ptrs[1] = { p->ff_pcm_scratch };
				int conv = swr_convert(p->ff_swr, out_ptrs, out_n,
				                       (const uint8_t **)p->ff_a_frame->extended_data,
				                       p->ff_a_frame->nb_samples);
				if (conv > 0) {
					size_t b = (size_t)conv * (size_t)p->channels * sizeof(int16_t);
					pthread_mutex_lock(&p->mu);
					pv_pcm_push_locked(p, p->ff_pcm_scratch, b);
					pthread_mutex_unlock(&p->mu);
				}
			}
		}
		av_frame_unref(p->ff_a_frame);
	}
}

bool pv_ff_decode_video_pkt(psx_preview_t *p, AVPacket *pkt, pv_vframe_t *out_vf) {
	if (!p->ff_v_ctx || !p->ff_v_frame || !out_vf) return false;
	int sr = avcodec_send_packet(p->ff_v_ctx, pkt);
	if (sr < 0 && sr != AVERROR(EAGAIN) && sr != AVERROR_EOF) {
		return false;
	}
	int rr = avcodec_receive_frame(p->ff_v_ctx, p->ff_v_frame);
	if (rr == AVERROR(EAGAIN) || rr == AVERROR_EOF || rr < 0) {
		return false;
	}
	bool ok = copy_or_convert_yuv420_frame(p, p->ff_v_frame, out_vf);
	if (ok && p->ff_v_idx >= 0 && p->ff_fmt) {
		AVRational tb = p->ff_fmt->streams[p->ff_v_idx]->time_base;
		int64_t ts = (p->ff_v_frame->best_effort_timestamp != AV_NOPTS_VALUE)
			? p->ff_v_frame->best_effort_timestamp : 0;
		out_vf->pts_ms = (int64_t)(av_q2d(tb) * (double)ts * 1000.0);
	}
	av_frame_unref(p->ff_v_frame);
	return ok;
}

bool pv_ff_receive_next_video_frame(psx_preview_t *p, pv_vframe_t *out_vf) {
	if (!p->ff_v_ctx || !p->ff_v_frame || !out_vf) return false;
	int rr = avcodec_receive_frame(p->ff_v_ctx, p->ff_v_frame);
	if (rr < 0) return false;
	bool ok = copy_or_convert_yuv420_frame(p, p->ff_v_frame, out_vf);
	if (ok && p->ff_v_idx >= 0 && p->ff_fmt) {
		AVRational tb = p->ff_fmt->streams[p->ff_v_idx]->time_base;
		int64_t ts = (p->ff_v_frame->best_effort_timestamp != AV_NOPTS_VALUE)
			? p->ff_v_frame->best_effort_timestamp : 0;
		out_vf->pts_ms = (int64_t)(av_q2d(tb) * (double)ts * 1000.0);
	}
	av_frame_unref(p->ff_v_frame);
	return ok;
}

void pv_ff_demux_loop(psx_preview_t *p) {
	AVPacket *pkt = av_packet_alloc();
	if (!pkt) return;

	while (true) {
		pthread_mutex_lock(&p->mu);
		if (p->stop_req || p->cancel_req) {
			pthread_mutex_unlock(&p->mu);
			break;
		}
		if (p->seek_req && p->is_seekable) {
			int64_t target_ms = p->seek_target_ms;
			int64_t target_us = target_ms * 1000LL;
			p->seek_req = false;
			p->demux_eof = false;
			p->video_dec_eof = false;
			p->clock_base_ms = target_ms;
			p->clock_base_sec = pv_monotonic_sec();
			p->current_pos_ms = target_ms;
			p->first_vframe_rendered = false;
			p->seek_sync_audio_pts = true;
			p->audio_frames_played = (p->sample_rate > 0)
				? (target_ms * (int64_t)p->sample_rate) / 1000LL : 0;
			pthread_mutex_unlock(&p->mu);

			int sret = av_seek_frame(p->ff_fmt, -1, target_us, AVSEEK_FLAG_BACKWARD);
			if (sret < 0 && p->ff_v_idx >= 0) {
				AVStream *vs = p->ff_fmt->streams[p->ff_v_idx];
				int64_t ts = av_rescale_q(target_us, (AVRational){1, AV_TIME_BASE}, vs->time_base);
				sret = av_seek_frame(p->ff_fmt, p->ff_v_idx, ts, AVSEEK_FLAG_BACKWARD);
			}
			if (sret < 0 && p->ff_a_idx >= 0) {
				AVStream *as = p->ff_fmt->streams[p->ff_a_idx];
				int64_t ts = av_rescale_q(target_us, (AVRational){1, AV_TIME_BASE}, as->time_base);
				(void)av_seek_frame(p->ff_fmt, p->ff_a_idx, ts, AVSEEK_FLAG_BACKWARD);
			}
			if (p->ff_v_ctx) avcodec_flush_buffers(p->ff_v_ctx);
			if (p->ff_a_ctx) avcodec_flush_buffers(p->ff_a_ctx);
			continue;
		}
		if (p->state == PV_STATE_PAUSED && !p->seek_preview_frame) {
			pthread_cond_wait(&p->cv_state, &p->mu);
			pthread_mutex_unlock(&p->mu);
			continue;
		}
		bool paused_preview = (p->state == PV_STATE_PAUSED && p->seek_preview_frame);
		pthread_mutex_unlock(&p->mu);

		int r = av_read_frame(p->ff_fmt, pkt);
		if (r < 0) {
			/* Flush audio decoder at EOF */
			if (!paused_preview && p->has_audio && p->ff_a_ctx && p->ff_swr) {
				push_ff_audio_frames(p, NULL);
			}
			pthread_mutex_lock(&p->mu);
			p->demux_eof = true;
			p->seek_preview_frame = false;
			pthread_cond_broadcast(&p->cv_vpkt_not_empty);
			pthread_cond_broadcast(&p->cv_pcm_not_empty);
			pthread_cond_broadcast(&p->cv_state);
			pthread_mutex_unlock(&p->mu);
			break;
		}

		if (pkt->stream_index == p->ff_v_idx && p->has_video && !p->audio_only) {
			AVPacket *dup = av_packet_alloc();
			if (dup && av_packet_ref(dup, pkt) >= 0) {
				AVRational tb = p->ff_fmt->streams[p->ff_v_idx]->time_base;
				int64_t raw_ts = (pkt->pts != AV_NOPTS_VALUE) ? pkt->pts :
				                 (pkt->dts != AV_NOPTS_VALUE ? pkt->dts : 0);
				int64_t pts_ms = (int64_t)(av_q2d(tb) * (double)raw_ts * 1000.0);
				pthread_mutex_lock(&p->mu);
				if (p->seek_sync_audio_pts && !p->seek_req) {
					p->seek_sync_audio_pts = false;
					p->clock_base_ms = pts_ms;
					p->clock_base_sec = pv_monotonic_sec();
					p->current_pos_ms = pts_ms;
					p->audio_frames_played = (p->sample_rate > 0)
						? (pts_ms * (int64_t)p->sample_rate) / 1000LL : 0;
				}
				pv_vpkt_push_locked(p, NULL, 0, pts_ms, p->width, p->height, dup);
				pthread_mutex_unlock(&p->mu);
			} else if (dup) {
				av_packet_free(&dup);
			}
		} else if (!paused_preview && pkt->stream_index == p->ff_a_idx && p->has_audio && p->ff_a_ctx && p->ff_swr) {
			pthread_mutex_lock(&p->mu);
			if (p->seek_sync_audio_pts && !p->seek_req && (!p->has_video || p->audio_only)) {
				AVRational tb = p->ff_fmt->streams[p->ff_a_idx]->time_base;
				int64_t raw_ts = (pkt->pts != AV_NOPTS_VALUE) ? pkt->pts :
				                 (pkt->dts != AV_NOPTS_VALUE ? pkt->dts : 0);
				int64_t pts_ms = (int64_t)(av_q2d(tb) * (double)raw_ts * 1000.0);
				p->seek_sync_audio_pts = false;
				p->clock_base_ms = pts_ms;
				p->clock_base_sec = pv_monotonic_sec();
				p->current_pos_ms = pts_ms;
				p->audio_frames_played = (p->sample_rate > 0)
					? (pts_ms * (int64_t)p->sample_rate) / 1000LL : 0;
			}
			pthread_mutex_unlock(&p->mu);
			push_ff_audio_frames(p, pkt);
		}
		av_packet_unref(pkt);
	}
	av_packet_free(&pkt);
}
