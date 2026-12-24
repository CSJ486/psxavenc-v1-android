#include "psxavenc_psxdec.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- SPU & XA ADPCM filters ---------------- */

static const int32_t ADPCM_POS[5] = { 0, 60, 115, 98, 122 };
static const int32_t ADPCM_NEG[5] = { 0,  0, -52, -55, -60 };

static inline int16_t clamp_s16(int32_t v) {
	if (v < -32768) return -32768;
	if (v > 32767) return 32767;
	return (int16_t)v;
}

static inline uint8_t clamp_u8(int v) {
	if (v < 0) return 0;
	if (v > 255) return 255;
	return (uint8_t)v;
}

int psxdec_spu_decode_block(psxdec_adpcm_state_t *state, const uint8_t block[16], int16_t out_pcm[28], uint8_t *out_flags) {
	uint8_t shift_filter = block[0];
	int shift = shift_filter & 0x0F;
	int filter = (shift_filter >> 4) & 0x07;
	if (shift > 12) shift = 9;
	if (filter > 4) filter = 0;

	if (out_flags) *out_flags = block[1];

	int32_t f0 = ADPCM_POS[filter];
	int32_t f1 = ADPCM_NEG[filter];
	int32_t s1 = state->prev1;
	int32_t s2 = state->prev2;

	for (int i = 0; i < 14; i++) {
		uint8_t b = block[2 + i];
		int32_t nibbles[2] = { (int32_t)(int8_t)((b & 0x0F) << 4) >> 4, (int32_t)(int8_t)(b & 0xF0) >> 4 };
		for (int n = 0; n < 2; n++) {
			int32_t sample = (int32_t)((uint32_t)nibbles[n] << (12 - shift)) + ((s1 * f0 + s2 * f1 + 32) >> 6);
			int16_t out = clamp_s16(sample);
			out_pcm[i * 2 + n] = out;
			s2 = s1;
			s1 = out;
		}
	}

	state->prev1 = s1;
	state->prev2 = s2;
	return 28;
}

static inline int32_t xa_filter_step(psxdec_adpcm_state_t *st, int32_t raw_shifted, int filter) {
	if (filter < 0 || filter > 3) filter = 0;
	int32_t sample = raw_shifted + ((st->prev1 * ADPCM_POS[filter] + st->prev2 * ADPCM_NEG[filter] + 32) >> 6);
	int16_t out = clamp_s16(sample);
	st->prev2 = st->prev1;
	st->prev1 = out;
	return out;
}

int psxdec_xa_decode_payload(psxdec_xa_state_t *state, const uint8_t *payload, size_t payload_len,
                             bool stereo, int bits_per_sample, int16_t *out_pcm, int max_frames) {
	if (!state || !payload || !out_pcm || max_frames <= 0) return 0;
	const int groups = (int)(payload_len / 128);
	int frames_written = 0;

	for (int g = 0; g < groups; g++) {
		const uint8_t *sg = payload + g * 128;
		if (bits_per_sample == 8) {
			/* 8-bit XA: 4 blocks per sound group (28 samples per block), header bytes 4..7 */
			for (int blk = 0; blk < 4; blk++) {
				if (!stereo) {
					uint8_t sp = sg[4 + blk];
					int shift = sp & 0x0F;
					int filter = (sp >> 4) & 0x03;
					if (shift > 8) shift = 8;
					for (int w = 0; w < 28 && frames_written < max_frames; w++) {
						int32_t v = (int32_t)(int8_t)sg[16 + w * 4 + blk];
						out_pcm[frames_written++] = (int16_t)xa_filter_step(&state->left, (int32_t)((uint32_t)v << (8 - shift)), filter);
					}
				} else {
					/* Stereo 8-bit: blk 0/2 = left, 1/3 = right */
					if ((blk & 1) == 0) {
						uint8_t spL = sg[4 + blk];
						uint8_t spR = sg[4 + blk + 1];
						int shL = spL & 0x0F; if (shL > 8) shL = 8;
						int flL = (spL >> 4) & 0x03;
						int shR = spR & 0x0F; if (shR > 8) shR = 8;
						int flR = (spR >> 4) & 0x03;
						for (int w = 0; w < 28 && frames_written < max_frames; w++) {
							int32_t vL = (int32_t)(int8_t)sg[16 + w * 4 + blk];
							int32_t vR = (int32_t)(int8_t)sg[16 + w * 4 + blk + 1];
							out_pcm[frames_written * 2 + 0] = (int16_t)xa_filter_step(&state->left, (int32_t)((uint32_t)vL << (8 - shL)), flL);
							out_pcm[frames_written * 2 + 1] = (int16_t)xa_filter_step(&state->right, (int32_t)((uint32_t)vR << (8 - shR)), flR);
							frames_written++;
						}
					}
				}
			}
		} else {
			/* 4-bit XA: 8 blocks per sound group (4 bytes x 2 nibbles), header bytes 4..11 */
			for (int blk = 0; blk < 4; blk++) {
				for (int nib = 0; nib < 2; nib++) {
					int sub = blk * 2 + nib;
					if (!stereo) {
						uint8_t sp = sg[4 + sub];
						int shift = sp & 0x0F; if (shift > 12) shift = 9;
						int filter = (sp >> 4) & 0x03;
						for (int w = 0; w < 28 && frames_written < max_frames; w++) {
							uint8_t byte = sg[16 + w * 4 + blk];
							int32_t val = (nib == 0) ? ((int32_t)(int8_t)((byte & 0x0F) << 4) >> 4)
							                         : ((int32_t)(int8_t)(byte & 0xF0) >> 4);
							out_pcm[frames_written++] = (int16_t)xa_filter_step(&state->left, (int32_t)((uint32_t)val << (12 - shift)), filter);
						}
					} else if (nib == 0) {
						uint8_t spL = sg[4 + blk * 2];
						uint8_t spR = sg[4 + blk * 2 + 1];
						int shL = spL & 0x0F; if (shL > 12) shL = 9;
						int flL = (spL >> 4) & 0x03;
						int shR = spR & 0x0F; if (shR > 12) shR = 9;
						int flR = (spR >> 4) & 0x03;
						for (int w = 0; w < 28 && frames_written < max_frames; w++) {
							uint8_t byte = sg[16 + w * 4 + blk];
							int32_t vL = (int32_t)(int8_t)((byte & 0x0F) << 4) >> 4;
							int32_t vR = (int32_t)(int8_t)(byte & 0xF0) >> 4;
							out_pcm[frames_written * 2 + 0] = (int16_t)xa_filter_step(&state->left, (int32_t)((uint32_t)vL << (12 - shL)), flL);
							out_pcm[frames_written * 2 + 1] = (int16_t)xa_filter_step(&state->right, (int32_t)((uint32_t)vR << (12 - shR)), flR);
							frames_written++;
						}
					}
				}
			}
		}
	}
	return frames_written;
}

uint32_t psxdec_decode_ieee_extended(const uint8_t in[10]) {
	int exp = (((int)in[0] << 8) | in[1]) - 0x3FFF;
	uint32_t mant = ((uint32_t)in[2] << 24) | ((uint32_t)in[3] << 16) |
	                ((uint32_t)in[4] << 8) | (uint32_t)in[5];
	if (mant == 0 || exp < 0 || exp > 31) return 0;
	return mant >> (31 - exp);
}

/* ---------------- MDEC BS v2 / v3 Decoder (Optimized) ---------------- */
/* Tables match psxavenc-adp/psxavenc/mdec.c exactly. */

static const uint8_t QUANT_DEC[64] = {
	 2, 16, 19, 22, 26, 27, 29, 34,
	16, 16, 22, 24, 27, 29, 34, 37,
	19, 22, 26, 27, 29, 34, 34, 38,
	22, 22, 26, 27, 29, 34, 37, 40,
	22, 26, 27, 29, 32, 35, 40, 48,
	26, 27, 29, 32, 35, 40, 48, 58,
	26, 27, 29, 34, 38, 46, 56, 69,
	27, 29, 35, 38, 46, 56, 69, 83
};

static const uint8_t ZAGZIG[64] = {
	 0,  1,  8, 16,  9,  2,  3, 10,
	17, 24, 32, 25, 18, 11,  4,  5,
	12, 19, 26, 33, 40, 48, 41, 34,
	27, 20, 13,  6,  7, 14, 21, 28,
	35, 42, 49, 56, 57, 50, 43, 36,
	29, 22, 15, 23, 30, 37, 44, 51,
	58, 59, 52, 45, 38, 31, 39, 46,
	53, 60, 61, 54, 47, 55, 62, 63
};

typedef struct {
	uint8_t bits;
	uint16_t code;
	uint8_t zeroes;
	int8_t value;
} ac_entry_t;

static const ac_entry_t AC_TABLE[] = {
	{ 2, 0x3,    0,  1}, { 3, 0x3,    1,  1}, { 4, 0x4,    0,  2}, { 4, 0x5,    2,  1},
	{ 5, 0x05,   0,  3}, { 5, 0x06,   4,  1}, { 5, 0x07,   3,  1},
	{ 6, 0x04,   7,  1}, { 6, 0x05,   6,  1}, { 6, 0x06,   1,  2}, { 6, 0x07,   5,  1},
	{ 7, 0x04,   2,  2}, { 7, 0x05,   9,  1}, { 7, 0x06,   0,  4}, { 7, 0x07,   8,  1},
	{ 8, 0x20,  13,  1}, { 8, 0x21,   0,  6}, { 8, 0x22,  12,  1}, { 8, 0x23,  11,  1},
	{ 8, 0x24,   3,  2}, { 8, 0x25,   1,  3}, { 8, 0x26,   0,  5}, { 8, 0x27,  10,  1},
	{10, 0x008, 16,  1}, {10, 0x009,  5,  2}, {10, 0x00A,  0,  7}, {10, 0x00B,  2,  3},
	{10, 0x00C,  1,  4}, {10, 0x00D, 15,  1}, {10, 0x00E, 14,  1}, {10, 0x00F,  4,  2},
	{12, 0x010,  0, 11}, {12, 0x011,  8,  2}, {12, 0x012,  4,  3}, {12, 0x013,  0, 10},
	{12, 0x014,  2,  4}, {12, 0x015,  7,  2}, {12, 0x016, 21,  1}, {12, 0x017, 20,  1},
	{12, 0x018,  0,  9}, {12, 0x019, 19,  1}, {12, 0x01A, 18,  1}, {12, 0x01B,  1,  5},
	{12, 0x01C,  3,  3}, {12, 0x01D,  0,  8}, {12, 0x01E,  6,  2}, {12, 0x01F, 17,  1},
	{13, 0x0010,10,  2}, {13, 0x0011, 9,  2}, {13, 0x0012, 5,  3}, {13, 0x0013, 3,  4},
	{13, 0x0014, 2,  5}, {13, 0x0015, 1,  7}, {13, 0x0016, 1,  6}, {13, 0x0017, 0, 15},
	{13, 0x0018, 0, 14}, {13, 0x0019, 0, 13}, {13, 0x001A, 0, 12}, {13, 0x001B,26,  1},
	{13, 0x001C,25,  1}, {13, 0x001D,24,  1}, {13, 0x001E,23,  1}, {13, 0x001F,22,  1},
	{14, 0x0010, 0, 31}, {14, 0x0011, 0, 30}, {14, 0x0012, 0, 29}, {14, 0x0013, 0, 28},
	{14, 0x0014, 0, 27}, {14, 0x0015, 0, 26}, {14, 0x0016, 0, 25}, {14, 0x0017, 0, 24},
	{14, 0x0018, 0, 23}, {14, 0x0019, 0, 22}, {14, 0x001A, 0, 21}, {14, 0x001B, 0, 20},
	{14, 0x001C, 0, 19}, {14, 0x001D, 0, 18}, {14, 0x001E, 0, 17}, {14, 0x001F, 0, 16},
	{15, 0x0010, 0, 40}, {15, 0x0011, 0, 39}, {15, 0x0012, 0, 38}, {15, 0x0013, 0, 37},
	{15, 0x0014, 0, 36}, {15, 0x0015, 0, 35}, {15, 0x0016, 0, 34}, {15, 0x0017, 0, 33},
	{15, 0x0018, 0, 32}, {15, 0x0019, 1, 14}, {15, 0x001A, 1, 13}, {15, 0x001B, 1, 12},
	{15, 0x001C, 1, 11}, {15, 0x001D, 1, 10}, {15, 0x001E, 1,  9}, {15, 0x001F, 1,  8},
	{16, 0x0010, 1, 18}, {16, 0x0011, 1, 17}, {16, 0x0012, 1, 16}, {16, 0x0013, 1, 15},
	{16, 0x0014, 6,  3}, {16, 0x0015,16,  2}, {16, 0x0016,15,  2}, {16, 0x0017,14,  2},
	{16, 0x0018,13,  2}, {16, 0x0019,12,  2}, {16, 0x001A,11,  2}, {16, 0x001B,31,  1},
	{16, 0x001C,30,  1}, {16, 0x001D,29,  1}, {16, 0x001E,28,  1}, {16, 0x001F,27,  1}
};

/* Fast lookup for 2..8 bit AC codes (covers ~90% of AC symbols in O(1)). */
static int16_t g_ac_lut8[256]; /* index = (bits << 8) | zeroes | (value<<...): packed idx+1 into AC_TABLE */
static bool g_ac_lut_init = false;

static void ensure_ac_lut(void) {
	if (g_ac_lut_init) return;
	memset(g_ac_lut8, 0, sizeof(g_ac_lut8));
	const size_t n = sizeof(AC_TABLE) / sizeof(AC_TABLE[0]);
	for (size_t i = 0; i < n; i++) {
		if (AC_TABLE[i].bits <= 8) {
			int shift = 8 - AC_TABLE[i].bits;
			int base = (int)AC_TABLE[i].code << shift;
			int count = 1 << shift;
			for (int j = 0; j < count; j++) {
				g_ac_lut8[base + j] = (int16_t)(i + 1);
			}
		}
	}
	g_ac_lut_init = true;
}

typedef struct {
	const uint8_t *data;
	size_t size;
	size_t byte_pos;
	uint32_t bitbuf;
	int bits_avail;
} bs_reader_t;

static inline void br_refill(bs_reader_t *br) {
	while (br->bits_avail <= 16 && br->byte_pos + 1 < br->size) {
		/* PSX MDEC bitstream reads 16-bit little-endian halfwords MSB-first. */
		uint32_t hw = (uint32_t)br->data[br->byte_pos] | ((uint32_t)br->data[br->byte_pos + 1] << 8);
		br->byte_pos += 2;
		br->bitbuf = (br->bitbuf << 16) | hw;
		br->bits_avail += 16;
	}
}

static inline uint32_t br_peek_norefill(const bs_reader_t *br, int n) {
	if (n <= 0) return 0;
	if (br->bits_avail < n) {
		return (br->bitbuf << (n - br->bits_avail)) & ((1u << n) - 1u);
	}
	return (br->bitbuf >> (br->bits_avail - n)) & ((1u << n) - 1u);
}

static inline uint32_t br_peek(bs_reader_t *br, int n) {
	br_refill(br);
	return br_peek_norefill(br, n);
}

static inline void br_skip_norefill(bs_reader_t *br, int n) {
	if (n > br->bits_avail) {
		br->bits_avail = 0;
		br->bitbuf = 0;
	} else {
		br->bits_avail -= n;
		br->bitbuf &= (br->bits_avail == 32) ? 0xFFFFFFFFu : ((1u << br->bits_avail) - 1u);
	}
}

static inline void br_skip(bs_reader_t *br, int n) {
	br_refill(br);
	br_skip_norefill(br, n);
}

static inline uint32_t br_read(bs_reader_t *br, int n) {
	uint32_t v = br_peek(br, n);
	br_skip_norefill(br, n);
	return v;
}

static inline int16_t sign_extend_10(uint32_t v) {
	v &= 0x3FF;
	return (v & 0x200) ? (int16_t)(v - 0x400) : (int16_t)v;
}

static int decode_dc_v3(bs_reader_t *br, bool is_luma) {
	br_refill(br);
	int dc_bits = 0;
	if (is_luma) {
		if (br_peek_norefill(br, 3) == 0x4) { br_skip_norefill(br, 3); return 0; }
		static const struct { uint8_t bits; uint8_t code; uint8_t sz; } ytab[] = {
			{2, 0x0, 0}, {2, 0x1, 1}, {3, 0x5, 2}, {3, 0x6, 3},
			{4, 0xE, 4}, {5, 0x1E, 5}, {6, 0x3E, 6}, {7, 0x7E, 7}
		};
		for (int i = 0; i < 8; i++) {
			if (br_peek_norefill(br, ytab[i].bits) == ytab[i].code) {
				br_skip_norefill(br, ytab[i].bits);
				dc_bits = ytab[i].sz;
				break;
			}
		}
	} else {
		if (br_peek_norefill(br, 2) == 0x0) { br_skip_norefill(br, 2); return 0; }
		static const struct { uint8_t bits; uint8_t code; uint8_t sz; } ctab[] = {
			{2, 0x1, 0}, {2, 0x2, 1}, {3, 0x6, 2}, {4, 0xE, 3},
			{5, 0x1E, 4}, {6, 0x3E, 5}, {7, 0x7E, 6}, {8, 0xFE, 7}
		};
		for (int i = 0; i < 8; i++) {
			if (br_peek_norefill(br, ctab[i].bits) == ctab[i].code) {
				br_skip_norefill(br, ctab[i].bits);
				dc_bits = ctab[i].sz;
				break;
			}
		}
	}
	uint32_t sign = br_read(br, 1);
	uint32_t mag = (dc_bits > 0) ? br_read(br, dc_bits) : 0;
	int pos_offset = 1 << dc_bits;
	int neg_offset = pos_offset * 2 - 1;
	return sign ? (int)mag + pos_offset : (int)mag - neg_offset;
}

static inline bool decode_ac_symbol(bs_reader_t *br, int *out_zeroes, int *out_val, bool *out_eob) {
	*out_eob = false;
	br_refill(br);
	uint32_t top2 = br_peek_norefill(br, 2);
	if (top2 == 0x2) {
		br_skip_norefill(br, 2);
		*out_eob = true;
		return true;
	}
	uint32_t top8 = br_peek_norefill(br, 8);
	int16_t lut = g_ac_lut8[top8];
	if (lut > 0) {
		const ac_entry_t *e = &AC_TABLE[lut - 1];
		br_skip_norefill(br, e->bits);
		uint32_t sign = br_read(br, 1);
		*out_zeroes = e->zeroes;
		*out_val = sign ? -e->value : e->value;
		return true;
	}
	if ((top8 >> 2) == 0x1) {
		br_skip_norefill(br, 6);
		uint32_t raw = br_read(br, 16);
		*out_zeroes = (int)(raw >> 10);
		*out_val = (int)sign_extend_10(raw & 0x3FF);
		return true;
	}
	/* Remaining 10..16-bit Huffman codes */
	br_refill(br);
	const size_t n = sizeof(AC_TABLE) / sizeof(AC_TABLE[0]);
	for (size_t i = 23; i < n; i++) {
		if (br_peek_norefill(br, AC_TABLE[i].bits) == AC_TABLE[i].code) {
			br_skip_norefill(br, AC_TABLE[i].bits);
			uint32_t sign = br_read(br, 1);
			*out_zeroes = AC_TABLE[i].zeroes;
			*out_val = sign ? -AC_TABLE[i].value : AC_TABLE[i].value;
			return true;
		}
	}
	return false;
}

static float g_idct_cos[8][8];
static bool g_idct_init = false;

static void ensure_idct_table(void) {
	if (g_idct_init) return;
	for (int u = 0; u < 8; u++) {
		float cu = (u == 0) ? (1.0f / sqrtf(2.0f)) : 1.0f;
		for (int x = 0; x < 8; x++) {
			g_idct_cos[u][x] = cu * cosf(((2.0f * (float)x + 1.0f) * (float)u * 3.14159265358979323846f) / 16.0f);
		}
	}
	g_idct_init = true;
}

/* Fast sparse-aware separable 8x8 IDCT.
 * Identical scaling to PSX MDEC orthonormal DCT divided by 8 (0.25/8 = 0.03125f). */
static void idct_8x8_sparse(const int32_t coeff[64], int16_t out[64], uint8_t row_mask) {
	/* Fast path: DC-only block (very common in PSX FMV flat/dark regions). */
	if (row_mask == 0x01 &&
	    (coeff[1] | coeff[2] | coeff[3] | coeff[4] | coeff[5] | coeff[6] | coeff[7]) == 0) {
		int16_t dc_val = (int16_t)lrintf((float)coeff[0] * 0.015625f);
		for (int i = 0; i < 64; i++) out[i] = dc_val;
		return;
	}

	float tmp[64];
	/* Pass 1: rows (skip completely zero rows!) */
	for (int y = 0; y < 8; y++) {
		if (!((row_mask >> y) & 1)) {
			memset(tmp + y * 8, 0, sizeof(float) * 8);
			continue;
		}
		const int32_t *cr = coeff + y * 8;
		int max_u = 7;
		while (max_u > 0 && cr[max_u] == 0) max_u--;
		if (max_u == 0) {
			float dc = (float)cr[0] * g_idct_cos[0][0];
			float *tr = tmp + y * 8;
			tr[0] = tr[1] = tr[2] = tr[3] = tr[4] = tr[5] = tr[6] = tr[7] = dc;
		} else {
			for (int x = 0; x < 8; x++) {
				float sum = 0.0f;
				for (int u = 0; u <= max_u; u++) {
					int32_t cv = cr[u];
					if (cv != 0) sum += (float)cv * g_idct_cos[u][x];
				}
				tmp[y * 8 + x] = sum;
			}
		}
	}

	/* Pass 2: columns (only sum over non-zero rows from row_mask!) */
	int nz_rows[8];
	int nz_cnt = 0;
	for (int v = 0; v < 8; v++) {
		if ((row_mask >> v) & 1) nz_rows[nz_cnt++] = v;
	}
	for (int y = 0; y < 8; y++) {
		int16_t *dst = out + y * 8;
		for (int x = 0; x < 8; x++) {
			float sum = 0.0f;
			for (int i = 0; i < nz_cnt; i++) {
				int v = nz_rows[i];
				sum += tmp[v * 8 + x] * g_idct_cos[v][y];
			}
			int val = (int)(sum * 0.03125f + (sum >= 0.0f ? 0.5f : -0.5f));
			dst[x] = (int16_t)val;
		}
	}
}

bool psxdec_mdec_decode_bs_to_yuv420p(const uint8_t *bs_data, size_t bs_size,
                                      int width, int height,
                                      uint8_t *y_plane, int y_stride,
                                      uint8_t *u_plane, int u_stride,
                                      uint8_t *v_plane, int v_stride,
                                      int *out_bs_version,
                                      char *err_buf, size_t err_size) {
	if (!bs_data || bs_size < 10 || !y_plane || !u_plane || !v_plane ||
	    width <= 0 || height <= 0 || width > 1024 || height > 1024 ||
	    (width % 16) != 0 || (height % 16) != 0) {
		if (err_buf && err_size > 0) {
			snprintf(err_buf, err_size, "Invalid BS frame or dimensions (%dx%d)", width, height);
		}
		return false;
	}
	if (bs_data[3] != 0x38) {
		if (err_buf && err_size > 0) {
			snprintf(err_buf, err_size, "Missing 0x3800 MDEC command header (got 0x%02X%02X)", bs_data[3], bs_data[2]);
		}
		return false;
	}

	int quant_scale = (int)bs_data[4] | ((int)bs_data[5] << 8);
	int bs_ver = bs_data[6];
	if (out_bs_version) *out_bs_version = bs_ver;

	if (bs_ver != 2 && bs_ver != 3) {
		if (err_buf && err_size > 0) {
			snprintf(err_buf, err_size, "Unsupported BS version v%d (only BS v2/v3 supported natively)", bs_ver);
		}
		return false;
	}
	if (quant_scale <= 0) quant_scale = 1;

	ensure_idct_table();
	ensure_ac_lut();

	int32_t quant_table[64];
	quant_table[0] = QUANT_DEC[0] * 8;
	for (int i = 1; i < 64; i++) {
		quant_table[i] = QUANT_DEC[i] * quant_scale;
	}

	bs_reader_t br;
	memset(&br, 0, sizeof(br));
	br.data = bs_data + 8;
	br.size = bs_size - 8;

	int mb_x = width / 16;
	int mb_y = height / 16;
	int16_t last_dc[3] = { 0, 0, 0 }; /* Cr, Cb, Y */

	/* Order in psxavenc-adp mdec.c: outer fx, inner fy, blocks: Cr, Cb, Y1, Y2, Y3, Y4 */
	for (int fx = 0; fx < mb_x; fx++) {
		for (int fy = 0; fy < mb_y; fy++) {
			for (int b = 0; b < 6; b++) {
				int32_t coeff[64];
				memset(coeff, 0, sizeof(coeff));

				int dc;
				if (bs_ver == 2) {
					uint32_t raw = br_read(&br, 10);
					dc = (int)sign_extend_10(raw);
				} else {
					int idx = (b > 2) ? 2 : b;
					int delta = decode_dc_v3(&br, b >= 2);
					int next_dc = (last_dc[idx] + delta * 4) & 0x3FF;
					last_dc[idx] = sign_extend_10((uint32_t)next_dc);
					dc = last_dc[idx];
				}
				coeff[0] = dc * quant_table[0];
				uint8_t row_mask = 0x01;

				int k = 1;
				while (k < 64) {
					int zeroes = 0, val = 0;
					bool eob = false;
					if (!decode_ac_symbol(&br, &zeroes, &val, &eob)) {
						break;
					}
					if (eob) break;
					k += zeroes;
					if (k >= 64) break;
					int ri = ZAGZIG[k];
					coeff[ri] = val * quant_table[ri];
					row_mask |= (uint8_t)(1u << (ri >> 3));
					k++;
				}

				int16_t pixels[64];
				idct_8x8_sparse(coeff, pixels, row_mask);

				if (b == 0) {
					/* Cr -> V plane */
					for (int y = 0; y < 8; y++) {
						uint8_t *dst = v_plane + (fy * 8 + y) * v_stride + (fx * 8);
						for (int x = 0; x < 8; x++) dst[x] = clamp_u8(pixels[y * 8 + x] + 128);
					}
				} else if (b == 1) {
					/* Cb -> U plane */
					for (int y = 0; y < 8; y++) {
						uint8_t *dst = u_plane + (fy * 8 + y) * u_stride + (fx * 8);
						for (int x = 0; x < 8; x++) dst[x] = clamp_u8(pixels[y * 8 + x] + 128);
					}
				} else {
					int ox = ((b - 2) & 1) ? 8 : 0;
					int oy = ((b - 2) & 2) ? 8 : 0;
					for (int y = 0; y < 8; y++) {
						uint8_t *dst = y_plane + (fy * 16 + oy + y) * y_stride + (fx * 16 + ox);
						for (int x = 0; x < 8; x++) dst[x] = clamp_u8(pixels[y * 8 + x] + 128);
					}
				}
			}
		}
	}
	return true;
}
