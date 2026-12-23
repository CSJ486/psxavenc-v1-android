#include "psx_hw.h"

/* Standard PSX MDEC quantization matrix (raster 8x8) & zigzag order */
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

#define SF0 0x5A82
#define SF1 0x7D8A
#define SF2 0x7641
#define SF3 0x6A6D
#define SF4 0x5A82
#define SF5 0x471C
#define SF6 0x30FB
#define SF7 0x18F8

static const int16_t IDCT_SCALE[64] = {
	SF0,  SF0,  SF0,  SF0,  SF0,  SF0,  SF0,  SF0,
	SF1,  SF3,  SF5,  SF7, -SF7, -SF5, -SF3, -SF1,
	SF2,  SF6, -SF6, -SF2, -SF2, -SF6,  SF6,  SF2,
	SF3, -SF7, -SF1, -SF5,  SF5,  SF1,  SF7, -SF3,
	SF4, -SF4, -SF4,  SF4,  SF4, -SF4, -SF4,  SF4,
	SF5, -SF1,  SF7,  SF3, -SF3, -SF7,  SF1, -SF5,
	SF6, -SF2,  SF2, -SF6, -SF6,  SF2, -SF2,  SF6,
	SF7, -SF5,  SF3, -SF1,  SF1, -SF3,  SF5, -SF7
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

typedef struct {
	const uint8_t *data;
	uint32_t size;
	uint32_t byte_pos;
	uint32_t bitbuf;
	int bits_avail;
} bs_reader_t;

static inline void br_refill(bs_reader_t *br) {
	while (br->bits_avail <= 16 && br->byte_pos + 1 < br->size) {
		uint32_t hw = (uint32_t)br->data[br->byte_pos] | ((uint32_t)br->data[br->byte_pos + 1] << 8);
		br->byte_pos += 2;
		br->bitbuf = (br->bitbuf << 16) | hw;
		br->bits_avail += 16;
	}
}

static inline uint32_t br_peek(bs_reader_t *br, int n) {
	br_refill(br);
	if (n <= 0) return 0;
	if (br->bits_avail < n) {
		return (br->bitbuf << (n - br->bits_avail)) & ((1u << n) - 1u);
	}
	return (br->bitbuf >> (br->bits_avail - n)) & ((1u << n) - 1u);
}

static inline void br_skip(bs_reader_t *br, int n) {
	br_refill(br);
	if (n > br->bits_avail) {
		br->bits_avail = 0;
		br->bitbuf = 0;
	} else {
		br->bits_avail -= n;
		br->bitbuf &= (br->bits_avail == 32) ? 0xFFFFFFFFu : ((1u << br->bits_avail) - 1u);
	}
}

static inline uint32_t br_read(bs_reader_t *br, int n) {
	uint32_t v = br_peek(br, n);
	br_skip(br, n);
	return v;
}

/* Fast O(1) LUT for all 2..8-bit AC codes + EOB + ESC */
typedef struct {
	uint8_t bits;   /* 0 = slow path (>8 bits), 0xFE = EOB, 0xFF = ESC, 2..8 = symbol bits */
	uint8_t zeroes;
	int8_t value;
} ac_fast_t;

static ac_fast_t g_ac_lut8[256];
static uint8_t g_ac_lut_ready = 0;

static void init_ac_lut(void) {
	if (g_ac_lut_ready) return;
	for (int p = 0; p < 256; p++) {
		g_ac_lut8[p].bits = 0;
		if ((p >> 6) == 0x2) {
			g_ac_lut8[p].bits = 0xFE; /* EOB (2 bits: 10) */
		} else if ((p >> 2) == 0x1) {
			g_ac_lut8[p].bits = 0xFF; /* ESC (6 bits: 000001) */
		} else {
			/* Scan 2..8 bit entries in AC_TABLE (indices 0..22) */
			for (int i = 0; i < 23; i++) {
				int b = AC_TABLE[i].bits;
				if ((p >> (8 - b)) == AC_TABLE[i].code) {
					g_ac_lut8[p].bits = (uint8_t)b;
					g_ac_lut8[p].zeroes = AC_TABLE[i].zeroes;
					g_ac_lut8[p].value = AC_TABLE[i].value;
					break;
				}
			}
		}
	}
	g_ac_lut_ready = 1;
}

static int decode_dc_v3(bs_reader_t *br, int is_luma) {
	int dc_bits = 0;
	if (is_luma) {
		if (br_peek(br, 3) == 0x4) { br_skip(br, 3); return 0; }
		static const struct { uint8_t bits, code, sz; } ytab[8] = {
			{2, 0x0, 0}, {2, 0x1, 1}, {3, 0x5, 2}, {3, 0x6, 3},
			{4, 0xE, 4}, {5, 0x1E, 5}, {6, 0x3E, 6}, {7, 0x7E, 7}
		};
		for (int i = 0; i < 8; i++) {
			if (br_peek(br, ytab[i].bits) == ytab[i].code) {
				br_skip(br, ytab[i].bits);
				dc_bits = ytab[i].sz;
				break;
			}
		}
	} else {
		if (br_peek(br, 2) == 0x0) { br_skip(br, 2); return 0; }
		static const struct { uint8_t bits, code, sz; } ctab[8] = {
			{2, 0x1, 0}, {2, 0x2, 1}, {3, 0x6, 2}, {4, 0xE, 3},
			{5, 0x1E, 4}, {6, 0x3E, 5}, {7, 0x7E, 6}, {8, 0xFE, 7}
		};
		for (int i = 0; i < 8; i++) {
			if (br_peek(br, ctab[i].bits) == ctab[i].code) {
				br_skip(br, ctab[i].bits);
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

static inline int decode_ac_symbol(bs_reader_t *br, int *out_zeroes, int *out_val, int *out_eob) {
	*out_eob = 0;
	uint32_t p8 = br_peek(br, 8);
	ac_fast_t f = g_ac_lut8[p8];
	if (f.bits == 0xFE) {
		br_skip(br, 2);
		*out_eob = 1;
		return 1;
	}
	if (f.bits == 0xFF) {
		br_skip(br, 6);
		uint32_t raw = br_read(br, 16);
		*out_zeroes = (int)(raw >> 10);
		*out_val = (int)(raw & 0x3FFu);
		return 1;
	}
	if (f.bits != 0) {
		br_skip(br, f.bits);
		uint32_t sign = br_read(br, 1);
		int v = sign ? -f.value : f.value;
		*out_zeroes = f.zeroes;
		*out_val = v & 0x3FF;
		return 1;
	}
	const uint32_t n = (uint32_t)(sizeof(AC_TABLE) / sizeof(AC_TABLE[0]));
	for (uint32_t i = 23; i < n; i++) {
		if (br_peek(br, AC_TABLE[i].bits) == AC_TABLE[i].code) {
			br_skip(br, AC_TABLE[i].bits);
			uint32_t sign = br_read(br, 1);
			int v = sign ? -AC_TABLE[i].value : AC_TABLE[i].value;
			*out_zeroes = AC_TABLE[i].zeroes;
			*out_val = v & 0x3FF;
			return 1;
		}
	}
	return 0;
}

/* Aligned DMA buffers in BSS (up to 320x240 = 300 macroblocks) */
static uint32_t g_rle_dma[32768] __attribute__((aligned(16)));
static uint16_t g_mdec_rgb[320 * 240] __attribute__((aligned(16)));

static void mdec_wait_in_fifo(void) {
	uint32_t guard = 2000000u;
	while ((MDEC_CTRL & (1u << 30)) && --guard) {}
}

void mdec_hw_init(void) {
	init_ac_lut();
	MDEC_CTRL = 0x80000000u; /* Reset MDEC */
	DMA_DPCR |= 0x00000888u; /* Enable DMA0 (MDECin), DMA1 (MDECout), DMA2 (GPU) */

	/* Prepare zigzag quantization table (luma + chroma) */
	uint8_t qzz[64];
	for (int k = 0; k < 64; k++) {
		qzz[k] = QUANT_DEC[ZAGZIG[k]];
	}

	/* Command 2: Set Quant Table (64 bytes luma + 64 bytes chroma = 32 words) */
	mdec_wait_in_fifo();
	MDEC_DATA = 0x60000001u;
	for (int rep = 0; rep < 2; rep++) {
		for (int i = 0; i < 64; i += 4) {
			uint32_t w = (uint32_t)qzz[i] |
			             ((uint32_t)qzz[i + 1] << 8) |
			             ((uint32_t)qzz[i + 2] << 16) |
			             ((uint32_t)qzz[i + 3] << 24);
			mdec_wait_in_fifo();
			MDEC_DATA = w;
		}
	}

	/* Command 3: Set IDCT Scale Table (64 halfwords = 32 words) */
	mdec_wait_in_fifo();
	MDEC_DATA = 0x40000001u;
	for (int i = 0; i < 64; i += 2) {
		uint32_t w = ((uint16_t)IDCT_SCALE[i]) | (((uint32_t)(uint16_t)IDCT_SCALE[i + 1]) << 16);
		mdec_wait_in_fifo();
		MDEC_DATA = w;
	}
}

static void (*g_mdec_poll_cb)(void) = NULL;

void mdec_set_poll_cb(void (*cb)(void)) {
	g_mdec_poll_cb = cb;
}

static inline void mdec_poll_yield(void) {
	if (g_mdec_poll_cb) g_mdec_poll_cb();
}

int mdec_decode_bs_frame_to_vram(const uint8_t *bs_data, uint32_t bs_size,
                                 uint16_t width, uint16_t height,
                                 uint16_t dst_x, uint16_t dst_y,
                                 uint32_t *out_pixel_crc) {
	if (!bs_data || bs_size < 10 || bs_data[3] != 0x38) {
		return -1;
	}

	uint16_t quant_scale = (uint16_t)bs_data[4] | ((uint16_t)bs_data[5] << 8);
	uint8_t bs_ver = bs_data[6];
	if (bs_ver != 2 && bs_ver != 3) {
		return -2;
	}

	bs_reader_t br = { bs_data + 8, bs_size - 8, 0, 0, 0 };
	uint16_t *rle16 = (uint16_t *)g_rle_dma;
	uint32_t hw_count = 0;
	const uint32_t max_hw = (uint32_t)((sizeof(g_rle_dma) / 2u) - 64u);

	uint32_t mb_x = width / 16u;
	uint32_t mb_y = height / 16u;
	int16_t last_dc[3] = { 0, 0, 0 };

	for (uint32_t fx = 0; fx < mb_x; fx++) {
		mdec_poll_yield();
		for (uint32_t fy = 0; fy < mb_y; fy++) {
			for (int b = 0; b < 6; b++) {
				if (hw_count + 66 >= max_hw) return -3;
				uint16_t dc;
				if (bs_ver == 2) {
					dc = (uint16_t)(br_read(&br, 10) & 0x3FFu);
				} else {
					int idx = (b > 2) ? 2 : b;
					int delta = decode_dc_v3(&br, b >= 2);
					int next = (last_dc[idx] + delta * 4) & 0x3FF;
					last_dc[idx] = (next & 0x200) ? (int16_t)(next - 0x400) : (int16_t)next;
					dc = (uint16_t)(next & 0x3FF);
				}
				rle16[hw_count++] = (uint16_t)(((quant_scale & 0x3Fu) << 10) | dc);

				int k = 1;
				while (k < 64) {
					int zeroes = 0, val = 0, eob = 0;
					if (!decode_ac_symbol(&br, &zeroes, &val, &eob)) break;
					if (eob) break;
					rle16[hw_count++] = (uint16_t)(((zeroes & 0x3Fu) << 10) | (val & 0x3FF));
					k += zeroes + 1;
				}
				rle16[hw_count++] = 0xFE00u; /* End of Block */
			}
		}
	}

	/* Pad RLE halfwords to 32-bit word boundary and DMA 32-word block boundary */
	while ((hw_count & 1u) != 0) {
		rle16[hw_count++] = 0xFE00u;
	}
	uint32_t payload_words = hw_count >> 1;
	while ((payload_words & 31u) != 0) {
		rle16[hw_count++] = 0xFE00u;
		rle16[hw_count++] = 0xFE00u;
		payload_words++;
	}

	uint32_t dma0_blocks = payload_words >> 5;
	uint32_t mb_total = mb_x * mb_y;
	uint32_t dma1_blocks = mb_total * 4u; /* 128 words per 16x16 macroblock = 4 x 32-word blocks */

	mdec_poll_yield();
	MDEC_CTRL = 0x60000000u; /* Enable DMA0 in + DMA1 out */

	/* Write Command 1: Decode Macroblocks -> 15-bit RGB (depth=3, STP=1) so MDEC raises DRQ0 */
	mdec_wait_in_fifo();
	MDEC_DATA = 0x3A000000u | (payload_words & 0xFFFFu);

	/* Start DMA1 (MDEC -> RAM) first so output FIFO never stalls */
	DMA_MADR(1) = (uint32_t)g_mdec_rgb & 0x1FFFFFFFu;
	DMA_BCR(1)  = (dma1_blocks << 16) | 32u;
	DMA_CHCR(1) = 0x01000200u;

	/* Start DMA0 (RAM -> MDEC) */
	DMA_MADR(0) = (uint32_t)g_rle_dma & 0x1FFFFFFFu;
	DMA_BCR(0)  = (dma0_blocks << 16) | 32u;
	DMA_CHCR(0) = 0x01000201u;

	uint32_t timeout = 5000000u;
	while (((DMA_CHCR(0) & (1u << 24)) || (DMA_CHCR(1) & (1u << 24))) && --timeout) {}
	if (timeout == 0) {
		DMA_CHCR(0) = 0;
		DMA_CHCR(1) = 0;
		return -4;
	}

	mdec_poll_yield();

	/* Read via KSEG1 uncached alias and upload each 16x16 macroblock tile to VRAM */
	const uint16_t *uncached = (const uint16_t *)(((uint32_t)g_mdec_rgb & 0x1FFFFFFFu) | 0xA0000000u);
	uint32_t idx = 0;
	for (uint32_t fx = 0; fx < mb_x; fx++) {
		mdec_poll_yield();
		for (uint32_t fy = 0; fy < mb_y; fy++) {
			gpu_load_image((uint16_t)(dst_x + fx * 16u), (uint16_t)(dst_y + fy * 16u), 16, 16, &uncached[idx * 256u]);
			idx++;
		}
	}

	if (out_pixel_crc) {
		const uint32_t *w32 = (const uint32_t *)uncached;
		uint32_t total_w32 = mb_total * 128u;
		uint32_t h = 2166136261u;
		for (uint32_t i = 0; i < total_w32; i += 4u) {
			h ^= w32[i];
			h *= 16777619u;
		}
		*out_pixel_crc = h;
	}
	return 0;
}
