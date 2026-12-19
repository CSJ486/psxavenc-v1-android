/*
 * ANDROID-PORT: Altered for Android port of ggieggie/psxavenc-hd.
 * This is NOT the original upstream source; changes are marked with
 * "// ANDROID-PORT:" comments (shared validator N9, cleanup on early failure U9,
 * checked fflush/fclose U6, optional -P time-proportional audio N19).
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

const char *format_names[NUM_FORMATS] = {
		"xa", "xacd",
		"spu", "spui",
		"vag", "vagi",
		"str2", "str2cd",
		"sbs2"};

void print_help(void)
{
	fprintf(stderr,
					"Usage:\n"
					"    psxavenc -t <xa|xacd>     [-f 18900|37800] [-b 4|8] [-c 1|2] [-F 0-255] [-C 0-31] <in> <out.xa>\n"
					"    psxavenc -t <str2|str2cd> [-f 18900|37800] [-b 4|8] [-c 1|2] [-F 0-255] [-C 0-31] [-s WxH] [-I] [-r num/den] [-x 1|2] [-P] <in> <out.str>\n"
					"    psxavenc -t sbs2          [-s WxH] [-I] [-r num/den] [-a size] <in> <out.str>\n"
					"    psxavenc -t <spu|vag>     [-f freq] [-L] <in> <out.vag>\n"
					"    psxavenc -t <spui|vagi>   [-f freq] [-c 1-24] [-L] [-i size] [-a size] <in> <out.vag>\n"
					"\nTool options:\n"
					"    -h               Show this help message and exit\n"
					"    -q               Suppress all non-error messages\n"
					"\nOutput options:\n"
					"    -t format        Use specified output type:\n"
					"                       xa     [A.] .xa, 2336-byte sectors\n"
					"                       xacd   [A.] .xa, 2352-byte sectors\n"
					"                       spu    [A.] raw SPU-ADPCM mono data\n"
					"                       spui   [A.] raw SPU-ADPCM interleaved data\n"
					"                       vag    [A.] .vag SPU-ADPCM mono\n"
					"                       vagi   [A.] .vag SPU-ADPCM interleaved\n"
					"                       str2   [AV] v2 .str video, 2336-byte sectors\n"
					"                       str2cd [AV] v2 .str video, 2352-byte sectors\n"
					"                       sbs2   [.V] v2 .sbs video, 2048-byte sectors\n"
					"    -F num           Set the XA file number for xa/str2 (0-255)\n"
					"    -C num           Set the XA channel number for xa/str2 (0-31)\n"
					"\nAudio options:\n"
					"    -f freq          Use specified sample rate (must be 18900 or 37800 for xa/str2)\n"
					"    -b bitdepth      Use specified bit depth for xa/str2 (4 or 8)\n"
					"    -c channels      Use specified channel count (1-2 for xa/str2, any for spui/vagi)\n"
					"    -L               Add a loop marker at the end of SPU-ADPCM data\n"
					"    -R key=value,... Pass custom options to libswresample (see ffmpeg docs)\n"
					"\nSPU interleaving options (spui/vagi format):\n"
					"    -i size          Use specified interleave\n"
					"    -a size          Pad header and each interleaved chunk to specified size\n"
					"\nVideo options (str2/str2cd/sbs2 format):\n"
					"    -s WxH           Rescale input file to fit within specified size (default 1280x768)\n"
					"    -I               Force stretching to given size without preserving aspect ratio\n"
					"    -S key=value,... Pass custom options to libswscale (see ffmpeg docs)\n"
					"    -r num/den       Set frame rate to specified integer or fraction (default 15)\n"
					"    -x speed         Set the CD-ROM speed the file is meant to played at (1-2)\n"
					"    -a size          Set the size of each frame for sbs2\n"
					"    -P               (Android-port N19) Use time-proportional audio scheduling\n");
}

int parse_args(settings_t *settings, int argc, char **argv)
{
	int c, i;
	char *next;
	// ANDROID-PORT: Populate shared psxavenc_options_t and validate via psxavenc_validate [N9][U18]
	psxavenc_options_t opt;
	psxavenc_options_init_defaults(&opt);
	opt.format = -1;
	opt.channels = settings->channels;
	opt.cd_speed = settings->cd_speed;
	opt.frequency = settings->frequency;
	opt.bits_per_sample = settings->bits_per_sample;
	opt.file_number = settings->file_number;
	opt.channel_number = settings->channel_number;
	opt.interleave = settings->interleave;
	opt.alignment = settings->alignment;
	opt.loop = settings->loop;
	opt.video_width = settings->video_width;
	opt.video_height = settings->video_height;
	opt.video_fps_num = settings->video_fps_num;
	opt.video_fps_den = settings->video_fps_den;
	opt.ignore_aspect_ratio = settings->ignore_aspect_ratio;
	opt.quiet = settings->quiet;

	while ((c = getopt(argc, argv, "?hqPt:F:C:f:b:c:LR:i:a:s:IS:r:x:")) != -1)
	{
		switch (c)
		{
		case '?':
		case 'h':
		{
			print_help();
			return -1;
		}
		case 'q':
		{
			settings->quiet = true;
			settings->show_progress = false;
			opt.quiet = true;
		}
		break;
		case 'P':
		{
			settings->time_proportional_audio = true;
			opt.time_proportional_audio = true;
		}
		break;
		case 't':
		{
			settings->format = -1;
			for (i = 0; i < NUM_FORMATS; i++)
			{
				if (!strcmp(optarg, format_names[i]))
				{
					settings->format = i;
					break;
				}
			}
			if (settings->format < 0)
			{
				fprintf(stderr, "Invalid format: %s\n", optarg);
				return -1;
			}
			opt.format = settings->format;
		}
		break;
		case 'F':
		{
			settings->file_number = (int)strtol(optarg, NULL, 0);
			opt.file_number = settings->file_number;
		}
		break;
		case 'C':
		{
			settings->channel_number = (int)strtol(optarg, NULL, 0);
			opt.channel_number = settings->channel_number;
		}
		break;
		case 'f':
		{
			settings->frequency = (int)strtol(optarg, NULL, 0);
			opt.frequency = settings->frequency;
		}
		break;
		case 'b':
		{
			settings->bits_per_sample = (int)strtol(optarg, NULL, 0);
			opt.bits_per_sample = settings->bits_per_sample;
		}
		break;
		case 'c':
		{
			settings->channels = (int)strtol(optarg, NULL, 0);
			opt.channels = settings->channels;
		}
		break;
		case 'L':
		{
			settings->loop = true;
			opt.loop = true;
		}
		break;
		case 'R':
		{
			settings->swresample_options = optarg;
			snprintf(opt.swresample_options, sizeof(opt.swresample_options), "%s", optarg);
		}
		break;
		case 'i':
		{
			settings->interleave = (int)((strtol(optarg, NULL, 0) + 15) & ~15);
			opt.interleave = settings->interleave;
		}
		break;
		case 'a':
		{
			settings->alignment = (int)strtol(optarg, NULL, 0);
			opt.alignment = settings->alignment;
		}
		break;
		case 's':
		{
			settings->video_width = (int)((strtol(optarg, &next, 0) + 15) & ~15);
			if (*next != 'x')
			{
				fprintf(stderr, "Invalid video size (must be specified as <width>x<height>)\n");
				return -1;
			}
			settings->video_height = (int)((strtol(next + 1, NULL, 0) + 15) & ~15);
			opt.video_width = settings->video_width;
			opt.video_height = settings->video_height;
		}
		break;
		case 'I':
		{
			settings->ignore_aspect_ratio = true;
			opt.ignore_aspect_ratio = true;
		}
		break;
		case 'S':
		{
			settings->swscale_options = optarg;
			snprintf(opt.swscale_options, sizeof(opt.swscale_options), "%s", optarg);
		}
		break;
		case 'r':
		{
			settings->video_fps_num = (int)strtol(optarg, &next, 0);
			if (*next == '/')
			{
				settings->video_fps_den = (int)strtol(next + 1, NULL, 0);
			}
			else
			{
				settings->video_fps_den = 1;
			}
			opt.video_fps_num = settings->video_fps_num;
			opt.video_fps_den = settings->video_fps_den;
		}
		break;
		case 'x':
		{
			settings->cd_speed = (int)strtol(optarg, NULL, 0);
			opt.cd_speed = settings->cd_speed;
		}
		break;
		}
	}

	psxavenc_plan_t plan;
	psxavenc_error_t err;
	if (psxavenc_validate(&opt, NULL, &plan, &err) != PSXAVENC_OK)
	{
		fprintf(stderr, "%s\n", err.message);
		return -1;
	}

	settings->interleave = plan.rounded_interleave;
	settings->video_width = plan.final_width;
	settings->video_height = plan.final_height;
	return optind;
}

int main(int argc, char **argv)
{
	settings_t settings;
	int arg_offset;
	FILE *output = NULL;
	int exit_code = 0;

	memset(&settings, 0, sizeof(settings_t));

	settings.quiet = false;
	settings.show_progress = isatty(fileno(stderr));
	settings.cli_mode = true;
	settings.input_fd = -1;
	settings.audio_stream_selection = -1;
	settings.video_stream_selection = -1;
	settings.decoded_queue_cap_bytes = PSXAVENC_DEFAULT_QUEUE_CAP_BYTES;

	settings.format = -1;
	settings.file_number = 0;
	settings.channel_number = 0;
	settings.cd_speed = 2;
	settings.channels = 1;
	settings.frequency = PSX_AUDIO_XA_FREQ_DOUBLE;
	settings.bits_per_sample = 4;
	settings.interleave = 0;
	settings.alignment = 2048;
	settings.loop = false;

	settings.video_width = 1280;
	settings.video_height = 768;
	settings.video_fps_num = 15;
	settings.video_fps_den = 1;
	settings.ignore_aspect_ratio = false;

	settings.swresample_options = NULL;
	settings.swscale_options = NULL;

	settings.audio_samples = NULL;
	settings.audio_sample_count = 0;
	settings.video_frames = NULL;
	settings.video_frame_count = 0;

	for (int i = 0; i < 6; i++)
	{
		settings.state_vid.dct_block_lists[i] = NULL;
	}

	if (argc < 2)
	{
		print_help();
		return 1;
	}

	arg_offset = parse_args(&settings, argc, argv);
	if (arg_offset < 0)
	{
		return 1;
	}
	else if (argc < arg_offset + 2)
	{
		print_help();
		return 1;
	}

	psxavenc_error_t cli_err;
	memset(&cli_err, 0, sizeof(cli_err));
	settings.err = &cli_err;

	bool has_audio = (settings.format != FORMAT_SBS2);
	bool has_video = (settings.format == FORMAT_STR2) ||
									 (settings.format == FORMAT_STR2CD) || (settings.format == FORMAT_SBS2);

	bool did_open_data = open_av_data(argv[arg_offset + 0], &settings,
																		has_audio, has_video, !has_video, has_video);
	if (!did_open_data)
	{
		fprintf(stderr, "Could not open input file: %s\n",
		        cli_err.message[0] ? cli_err.message : "unknown error");
		return 1;
	}

	output = fopen(argv[arg_offset + 1], "w+b");
	if (output == NULL)
	{
		fprintf(stderr, "Could not open output file: %s\n", strerror(errno));
		close_av_data(&settings);
		return 1;
	}

	settings.start_time = time(NULL);
	settings.last_progress_update = 0;

	switch (settings.format)
	{
	case FORMAT_XA:
	case FORMAT_XACD:
		if (!settings.quiet)
		{
			fprintf(stderr, "Audio format: XA-ADPCM, %d Hz %d-bit %s, F=%d C=%d\n",
							settings.frequency, settings.bits_per_sample,
							(settings.channels == 2) ? "stereo" : "mono",
							settings.file_number, settings.channel_number);
		}
		encode_file_xa(&settings, output);
		break;
	case FORMAT_SPU:
	case FORMAT_VAG:
		if (!settings.quiet)
		{
			fprintf(stderr, "Audio format: SPU-ADPCM, %d Hz mono\n",
							settings.frequency);
		}
		encode_file_spu(&settings, output);
		break;
	case FORMAT_SPUI:
	case FORMAT_VAGI:
		if (!settings.quiet)
		{
			fprintf(stderr, "Audio format: SPU-ADPCM, %d Hz %d channels, interleave=%d\n",
							settings.frequency, settings.channels, settings.interleave);
		}
		encode_file_spu_interleaved(&settings, output);
		break;
	case FORMAT_STR2:
	case FORMAT_STR2CD:
		if (!settings.quiet)
		{
			if (settings.decoder_state_av.audio_stream)
			{
				fprintf(stderr, "Audio format: XA-ADPCM, %d Hz %d-bit %s, F=%d C=%d\n",
								settings.frequency, settings.bits_per_sample,
								(settings.channels == 2) ? "stereo" : "mono",
								settings.file_number, settings.channel_number);
			}
			fprintf(stderr, "Video format: BS v2, %dx%d, %.2f fps\n",
							settings.video_width, settings.video_height,
							(double)settings.video_fps_num / (double)settings.video_fps_den);
		}
		encode_file_str(&settings, output);
		break;
	case FORMAT_SBS2:
		if (!settings.quiet)
		{
			fprintf(stderr, "Video format: BS v2, %dx%d, %.2f fps\n",
							settings.video_width, settings.video_height,
							(double)settings.video_fps_num / (double)settings.video_fps_den);
		}
		encode_file_sbs(&settings, output);
		break;
	}

	// ANDROID-PORT: Check encoder abort status, fflush, and fclose [U6][U9][N3]
	if (settings.abort_status != PSXAVENC_OK)
	{
		fprintf(stderr, "Encode failed (%s): %s\n",
		        psxavenc_status_name(settings.abort_status), cli_err.message);
		exit_code = 1;
	}
	else if (fflush(output) != 0)
	{
		fprintf(stderr, "Flush failed: %s\n", strerror(errno));
		exit_code = 1;
	}

	if (fclose(output) != 0 && exit_code == 0)
	{
		fprintf(stderr, "Close failed: %s\n", strerror(errno));
		exit_code = 1;
	}

	if (settings.show_progress && exit_code == 0)
	{
		fprintf(stderr, "\nDone.\n");
	}
	close_av_data(&settings);
	return exit_code;
}
