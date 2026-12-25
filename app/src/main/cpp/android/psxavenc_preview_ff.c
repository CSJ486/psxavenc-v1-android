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
				vctx->thread_type = FF_THREAD_SLICE;
				if (avcodec_open2(vctx, vc, NULL) >= 0) {
					p->ff_v_ctx = vctx;
					p->ff_v_frame = av_frame_alloc();
					p->has_video = (p->ff_v_frame != NULL);
					p->width = vctx->width;
					p->height = vctx->height;
					snprintf(p->video_codec, sizeof(p->video_codec), "%s", vc->name ? vc->name : "unknown");
					AVRational fr = { 0, 1 };
					if (vs->avg_frame_rate.num > 0 && vs->avg_frame_rate.den > 0) {
						double af = av_q2d(vs->avg_frame_rate);
						if (af >= 1.0 && af <= 120.0) {
							fr = vs->avg_frame_rate;
						}
					}
					if (fr.num <= 0 || fr.den <= 0) {
						AVRational gf = av_guess_frame_rate(fmt, vs, NULL);
						if (gf.num > 0 && gf.den > 0) {
							double gfd = av_q2d(gf);
							if (gfd >= 1.0 && gfd <= 120.0) {
								fr = gf;
							}
						}
					}
					if (fr.num <= 0 || fr.den <= 0) {
						if (vs->r_frame_rate.num > 0 && vs->r_frame_rate.den > 0) {
							double rfd = av_q2d(vs->r_frame_rate);
							if (rfd >= 1.0 && rfd <= 120.0) {
								fr = vs->r_frame_rate;
							}
						}
					}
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
				int in_sr = actx->sample_rate > 0 ? actx->sample_rate : 44100;
				int out_sr = in_sr;
				if (out_sr < 8000) out_sr = 8000;
				if (out_sr > 48000) out_sr = 48000;
				int in_ch = actx->ch_layout.nb_channels > 0 ? actx->ch_layout.nb_channels : 2;
				int out_ch = (in_ch >= 2) ? 2 : 1;
				AVChannelLayout in_layout;
				AVChannelLayout out_layout;
				bool own_in_layout = false;
				memset(&in_layout, 0, sizeof(in_layout));
				if (actx->ch_layout.nb_channels > 0 && actx->ch_layout.order != AV_CHANNEL_ORDER_UNSPEC) {
					av_channel_layout_copy(&in_layout, &actx->ch_layout);
					own_in_layout = true;
				} else {
					av_channel_layout_default(&in_layout, in_ch);
					own_in_layout = true;
				}
				av_channel_layout_default(&out_layout, out_ch);
				struct SwrContext *swr = NULL;
				int sr = swr_alloc_set_opts2(&swr, &out_layout, AV_SAMPLE_FMT_S16, out_sr,
				                             &in_layout, actx->sample_fmt, in_sr, 0, NULL);
				if (own_in_layout) av_channel_layout_uninit(&in_layout);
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

static int64_t ff_ts_to_ms(int64_t ts, AVRational tb) {
	return av_rescale_q(ts, tb, (AVRational){ 1, 1000 });
}

static void pv_pcm_push_silence_locked(psx_preview_t *p, int64_t silence_ms) {
	if (silence_ms <= 0 || p->sample_rate <= 0 || p->channels <= 0) return;
	size_t frame_bytes = (size_t)p->channels * sizeof(int16_t);
	int64_t frames = (silence_ms * (int64_t)p->sample_rate) / 1000LL;
	size_t rem_bytes = (size_t)frames * frame_bytes;
	uint8_t zeros[4096];
	memset(zeros, 0, sizeof(zeros));
	while (rem_bytes > 0 && !p->stop_req && !p->cancel_req && !p->seek_req) {
		size_t chunk = rem_bytes > sizeof(zeros) ? sizeof(zeros) : rem_bytes;
		chunk = (chunk / frame_bytes) * frame_bytes;
		if (chunk == 0) break;
		pv_pcm_push_locked(p, zeros, chunk);
		rem_bytes -= chunk;
	}
}

static void push_ff_audio_frames(psx_preview_t *p, AVPacket *pkt) {
	if (!p->ff_a_ctx || !p->ff_swr || !p->ff_a_frame) return;
	int sr = avcodec_send_packet(p->ff_a_ctx, pkt);
	if (sr < 0 && sr != AVERROR(EAGAIN) && sr != AVERROR_EOF) {
		return;
	}
	AVRational tb = (p->ff_fmt && p->ff_a_idx >= 0)
		? p->ff_fmt->streams[p->ff_a_idx]->time_base : (AVRational){ 1, 1000 };
	while (avcodec_receive_frame(p->ff_a_ctx, p->ff_a_frame) >= 0) {
		int out_n = swr_get_out_samples(p->ff_swr, p->ff_a_frame->nb_samples);
		if (out_n > 0) {
			size_t frame_bytes = (size_t)p->channels * sizeof(int16_t);
			size_t bytes_cap = (size_t)out_n * frame_bytes;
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
					int64_t raw_ts = (p->ff_a_frame->best_effort_timestamp != AV_NOPTS_VALUE)
						? p->ff_a_frame->best_effort_timestamp
						: (pkt && pkt->pts != AV_NOPTS_VALUE ? pkt->pts : AV_NOPTS_VALUE);
					bool has_a_pts = (raw_ts != AV_NOPTS_VALUE);
					int64_t a_pts_ms = has_a_pts ? ff_ts_to_ms(raw_ts, tb) : 0;
					const uint8_t *push_ptr = p->ff_pcm_scratch;
					size_t push_bytes = (size_t)conv * frame_bytes;

					pthread_mutex_lock(&p->mu);
					if (p->audio_sync_pending && p->has_video && !p->audio_only && pkt != NULL) {
						if (p->video_anchor_ms == INT64_MIN) {
							if (p->seek_sync_audio_pts) {
								/* Wait briefly after seek for the first video keyframe before queuing audio. */
								p->audio_sync_skipped_pkts++;
								if (p->audio_sync_skipped_pkts < 12 &&
								    (!has_a_pts || a_pts_ms < p->seek_target_ms + 250)) {
									pthread_mutex_unlock(&p->mu);
									av_frame_unref(p->ff_a_frame);
									continue;
								}
								p->audio_sync_pending = false;
								p->seek_sync_audio_pts = false;
								if (has_a_pts) {
									pv_reset_audio_clock_locked(p, a_pts_ms);
									p->clock_base_ms = a_pts_ms;
									p->clock_base_sec = pv_monotonic_sec();
									p->current_pos_ms = a_pts_ms;
								}
							} else if (has_a_pts && a_pts_ms < 0) {
								int64_t dur_ms = ((int64_t)conv * 1000LL) / (int64_t)(p->sample_rate > 0 ? p->sample_rate : 44100);
								if (a_pts_ms + dur_ms <= 0) {
									pthread_mutex_unlock(&p->mu);
									av_frame_unref(p->ff_a_frame);
									continue;
								}
								int64_t skip_samples = ((-a_pts_ms) * (int64_t)p->sample_rate) / 1000LL;
								if (skip_samples > 0 && skip_samples < conv) {
									push_ptr += (size_t)skip_samples * frame_bytes;
									push_bytes -= (size_t)skip_samples * frame_bytes;
								}
								p->audio_sync_pending = false;
							} else {
								p->audio_sync_pending = false;
							}
						} else if (has_a_pts) {
							int64_t anchor = p->video_anchor_ms;
							int64_t sr_hz = (p->sample_rate > 0) ? (int64_t)p->sample_rate : 44100;
							int64_t dur_ms = ((int64_t)conv * 1000LL) / sr_hz;
							if (a_pts_ms + dur_ms <= anchor) {
								pthread_mutex_unlock(&p->mu);
								av_frame_unref(p->ff_a_frame);
								continue;
							}
							if (a_pts_ms < anchor) {
								int64_t skip_samples = ((anchor - a_pts_ms) * sr_hz) / 1000LL;
								if (skip_samples > 0 && skip_samples < conv) {
									push_ptr += (size_t)skip_samples * frame_bytes;
									push_bytes -= (size_t)skip_samples * frame_bytes;
								}
								pv_reset_audio_clock_locked(p, anchor);
							} else if (a_pts_ms > anchor + 25 && a_pts_ms <= anchor + 500) {
								pv_reset_audio_clock_locked(p, anchor);
								pv_pcm_push_silence_locked(p, a_pts_ms - anchor);
							} else if (a_pts_ms > anchor + 500) {
								pv_reset_audio_clock_locked(p, a_pts_ms);
							} else {
								pv_reset_audio_clock_locked(p, anchor);
							}
							p->audio_sync_pending = false;
						} else {
							p->audio_sync_pending = false;
						}
					}
					if (push_bytes > 0) {
						pv_pcm_push_locked(p, push_ptr, push_bytes);
					}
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
		bool has_pts = (p->ff_v_frame->best_effort_timestamp != AV_NOPTS_VALUE);
		int64_t raw_ms = has_pts ? ff_ts_to_ms(p->ff_v_frame->best_effort_timestamp, tb) : 0;
		pthread_mutex_lock(&p->mu);
		out_vf->pts_ms = pv_calc_next_vpts_locked(p, raw_ms, has_pts);
		pthread_mutex_unlock(&p->mu);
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
		bool has_pts = (p->ff_v_frame->best_effort_timestamp != AV_NOPTS_VALUE);
		int64_t raw_ms = has_pts ? ff_ts_to_ms(p->ff_v_frame->best_effort_timestamp, tb) : 0;
		pthread_mutex_lock(&p->mu);
		out_vf->pts_ms = pv_calc_next_vpts_locked(p, raw_ms, has_pts);
		pthread_mutex_unlock(&p->mu);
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
			p->first_frame_wait_start_sec = 0.0;
			p->seek_sync_audio_pts = true;
			p->audio_sync_pending = p->has_audio;
			p->audio_sync_skipped_pkts = 0;
			p->video_anchor_ms = INT64_MIN;
			p->last_video_pts_ms = INT64_MIN;
			pv_reset_audio_clock_locked(p, target_ms);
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
			if (p->ff_swr) (void)swr_init(p->ff_swr);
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
				                 (pkt->dts != AV_NOPTS_VALUE ? pkt->dts : AV_NOPTS_VALUE);
				int64_t pts_ms = (raw_ts != AV_NOPTS_VALUE) ? ff_ts_to_ms(raw_ts, tb) : 0;
				pthread_mutex_lock(&p->mu);
				if (p->video_anchor_ms == INT64_MIN && !p->seek_req && raw_ts != AV_NOPTS_VALUE) {
					p->video_anchor_ms = pts_ms;
				}
				if (p->seek_sync_audio_pts && !p->seek_req) {
					p->seek_sync_audio_pts = false;
					p->clock_base_ms = pts_ms;
					p->clock_base_sec = pv_monotonic_sec();
					p->current_pos_ms = pts_ms;
					pv_reset_audio_clock_locked(p, pts_ms);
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
				int64_t pts_ms = ff_ts_to_ms(raw_ts, tb);
				p->seek_sync_audio_pts = false;
				p->audio_sync_pending = false;
				p->clock_base_ms = pts_ms;
				p->clock_base_sec = pv_monotonic_sec();
				p->current_pos_ms = pts_ms;
				pv_reset_audio_clock_locked(p, pts_ms);
			}
			pthread_mutex_unlock(&p->mu);
			push_ff_audio_frames(p, pkt);
		}
		av_packet_unref(pkt);
	}
	av_packet_free(&pkt);
}
