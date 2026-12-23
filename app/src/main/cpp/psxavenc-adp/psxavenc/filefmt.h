/*
 * ANDROID-PORT: Altered from John-Spier/psxavenc-adp (d014a2f322238f31ae46304f37f6dc69241372a6).
 * Adds checked file encoder entry points with progress, cancellation, and error
 * status reporting (and rejects unimplemented FORMAT_STRSPU cleanly).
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

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "args.h"
#include "decoding.h"

typedef struct {
	bool (*is_cancelled)(void *user_data);
	void (*on_progress)(int64_t current_units, int64_t sectors_or_blocks, double media_sec, double avg_qscale, void *user_data);
	void *user_data;
	const char *output_name;
	char *error_buf;
	size_t error_buf_size;
	int64_t frames_or_blocks_written;
	int64_t sectors_written;
	double avg_qscale;
	bool cancelled;
} encode_hooks_t;

void encode_file_xa(const args_t *args, decoder_t *decoder, FILE *output);
void encode_file_spu(const args_t *args, decoder_t *decoder, FILE *output);
void encode_file_spui(const args_t *args, decoder_t *decoder, FILE *output);
void encode_file_str(const args_t *args, decoder_t *decoder, FILE *output);
void encode_file_strspu(const args_t *args, decoder_t *decoder, FILE *output);
void encode_file_sbs(const args_t *args, decoder_t *decoder, FILE *output);
void encode_file_adp(const args_t *args, decoder_t *decoder, FILE *output);

bool encode_file_xa_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks);
bool encode_file_spu_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks);
bool encode_file_spui_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks);
bool encode_file_str_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks);
bool encode_file_strv_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks);
bool encode_file_sbs_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks);
bool encode_file_adp_ext(const args_t *args, decoder_t *decoder, FILE *output, encode_hooks_t *hooks);
