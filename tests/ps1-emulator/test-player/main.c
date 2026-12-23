#include "psx_hw.h"

static uint8_t g_file_buf[256u * 1024u] __attribute__((aligned(4)));
static uint8_t g_bs_accum[128u * 1024u] __attribute__((aligned(4)));

static uint32_t read_le32(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t read_be32(const uint8_t *p) {
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int test_sbs_file(uint32_t lba, uint32_t size) {
	const uint32_t align = 65536u;
	uint32_t frames_to_test = size / align;
	if (frames_to_test > 4u) frames_to_test = 4u;
	if (frames_to_test < 2u) return -1;

	uint32_t sectors = (frames_to_test * align) / 2048u;
	if (cd_read_sectors_data(lba, sectors, g_file_buf) != 0) return -2;

	uint32_t prev_crc = 0;
	uint32_t distinct = 0;
	for (uint32_t i = 0; i < frames_to_test; i++) {
		uint32_t crc = 0;
		if (mdec_decode_bs_frame_to_vram(g_file_buf + (i * align), align, 160, 128, 80, 32, &crc) != 0) {
			return -3;
		}
		if (i == 0 || crc != prev_crc) distinct++;
		prev_crc = crc;
		delay_cycles(200000);
	}
	psx_puts("[SBS] frames=");
	psx_putdec(frames_to_test);
	psx_puts(" distinct=");
	psx_putdec(distinct);
	psx_puts(" last_crc=0x");
	psx_puthex(prev_crc);
	psx_puts("\n");
	return (distinct >= 2u) ? 0 : -4;
}

static int test_strv_file(uint32_t lba, uint32_t size) {
	uint32_t total_sectors = size / 2048u;
	if (total_sectors == 0) return -1;
	uint32_t batch_max = sizeof(g_file_buf) / 2048u; /* 128 sectors */

	int32_t cur_frame = -1;
	uint16_t exp_chunks = 0, got_chunks = 0;
	uint32_t cur_bs_size = 0;
	uint32_t frames_ok = 0, distinct = 0, prev_crc = 0;

	uint32_t pos = 0;
	while (pos < total_sectors) {
		uint32_t n = total_sectors - pos;
		if (n > batch_max) n = batch_max;
		if (cd_read_sectors_data(lba + pos, n, g_file_buf) != 0) return -2;

		for (uint32_t s = 0; s < n; s++) {
			const uint8_t *sh = g_file_buf + (s * 2048u);
			if (sh[0] != 0x60 || sh[1] != 0x01) continue;
			uint16_t chunk_idx = (uint16_t)sh[4] | ((uint16_t)sh[5] << 8);
			uint16_t chunk_cnt = (uint16_t)sh[6] | ((uint16_t)sh[7] << 8);
			int32_t  frame_id  = (int32_t)((uint16_t)sh[8] | ((uint16_t)sh[9] << 8));
			uint32_t bs_bytes  = read_le32(sh + 12);
			if (chunk_cnt == 0 || (uint32_t)chunk_cnt * 2016u > sizeof(g_bs_accum)) continue;

			if (frame_id != cur_frame) {
				cur_frame = frame_id;
				exp_chunks = chunk_cnt;
				got_chunks = 0;
				cur_bs_size = bs_bytes;
			}
			if (chunk_idx < exp_chunks) {
				uint8_t *dst = g_bs_accum + ((uint32_t)chunk_idx * 2016u);
				const uint8_t *src = sh + 32;
				for (uint32_t k = 0; k < 2016u; k++) dst[k] = src[k];
				got_chunks++;
			}
			if (got_chunks == exp_chunks) {
				uint32_t crc = 0;
				if (mdec_decode_bs_frame_to_vram(g_bs_accum, cur_bs_size, 160, 128, 80, 32, &crc) == 0) {
					if (frames_ok == 0 || crc != prev_crc) distinct++;
					prev_crc = crc;
					frames_ok++;
				}
				cur_frame = -1;
				delay_cycles(80000);
			}
		}
		pos += n;
	}

	psx_puts("[STRV] frames=");
	psx_putdec(frames_ok);
	psx_puts(" distinct=");
	psx_putdec(distinct);
	psx_puts(" last_crc=0x");
	psx_puthex(prev_crc);
	psx_puts("\n");
	return (frames_ok >= 10u && distinct >= 2u) ? 0 : -3;
}

static int test_spu_file(uint32_t lba, uint32_t size) {
	uint32_t sectors = (size + 2047u) / 2048u;
	if (sectors * 2048u > sizeof(g_file_buf) || size < 64u) return -1;
	if (cd_read_sectors_data(lba, sectors, g_file_buf) != 0) return -2;

	psx_puts("[SPU] playing bytes=");
	psx_putdec(size);
	psx_puts(" rate=37800\n");
	spu_play_adpcm_file(g_file_buf, size, 37800u, 3600000u);
	return 0;
}

static int test_vag_file(uint32_t lba, uint32_t size) {
	uint32_t sectors = (size + 2047u) / 2048u;
	if (sectors * 2048u > sizeof(g_file_buf) || size < 64u) return -1;
	if (cd_read_sectors_data(lba, sectors, g_file_buf) != 0) return -2;
	if (g_file_buf[0] != 'V' || g_file_buf[1] != 'A' || g_file_buf[2] != 'G' || g_file_buf[3] != 'p') {
		return -3;
	}
	uint32_t payload_len = read_be32(g_file_buf + 0x0C);
	uint32_t sample_rate = read_be32(g_file_buf + 0x10);
	if (payload_len > size - 0x30u) payload_len = size - 0x30u;
	if (sample_rate == 0) sample_rate = 37800u;

	psx_puts("[VAG] playing payload=");
	psx_putdec(payload_len);
	psx_puts(" rate=");
	psx_putdec(sample_rate);
	psx_puts("\n");
	spu_play_adpcm_file(g_file_buf + 0x30, payload_len, sample_rate, 3600000u);
	return 0;
}

int main(void) {
	uint32_t stages = 0u;

	psx_puts("PSX_TEST_PLAYER_START\n");
	gpu_init_320x240();
	psx_puts("INIT_GPU_OK\n");
	gpu_draw_telemetry_bar(stages);
	psx_puts("INIT_HUD_OK\n");
	mdec_hw_init();
	psx_puts("INIT_MDEC_OK\n");
	spu_init_hardware();
	psx_puts("INIT_SPU_OK\n");

	if (cd_init_hardware() != 0) {
		psx_puts("STAGE_FAIL: CD_INIT\n");
		for (;;) {}
	}

	uint32_t sbs_lba = 0, sbs_sz = 0;
	uint32_t strv_lba = 0, strv_sz = 0;
	uint32_t spu_lba = 0, spu_sz = 0;
	uint32_t vag_lba = 0, vag_sz = 0;
	uint32_t xa_lba = 0, xa_sz = 0;
	uint32_t strcd_lba = 0, strcd_sz = 0;

	if (cd_find_file("TESTSBS.BS", &sbs_lba, &sbs_sz) != 0 ||
	    cd_find_file("TESTV.STR", &strv_lba, &strv_sz) != 0 ||
	    cd_find_file("TESTSPU.SPU", &spu_lba, &spu_sz) != 0 ||
	    cd_find_file("TESTVAG.VAG", &vag_lba, &vag_sz) != 0 ||
	    cd_find_file("TESTXA.XA", &xa_lba, &xa_sz) != 0 ||
	    cd_find_file("TESTCD.STR", &strcd_lba, &strcd_sz) != 0) {
		psx_puts("STAGE_FAIL: DISC_FILES\n");
		for (;;) {}
	}
	stages |= STAGE_DISC_OK;
	gpu_draw_telemetry_bar(stages);
	psx_puts("[DISC] ISO9660_MOUNT_OK\n");

	if (test_sbs_file(sbs_lba, sbs_sz) == 0) {
		stages |= STAGE_SBS_OK;
		gpu_draw_telemetry_bar(stages);
	} else {
		psx_puts("STAGE_FAIL: SBS\n");
	}

	if (test_strv_file(strv_lba, strv_sz) == 0) {
		stages |= STAGE_STRV_OK;
		gpu_draw_telemetry_bar(stages);
	} else {
		psx_puts("STAGE_FAIL: STRV\n");
	}

	if (test_spu_file(spu_lba, spu_sz) == 0) {
		stages |= STAGE_SPU_OK;
		gpu_draw_telemetry_bar(stages);
	} else {
		psx_puts("STAGE_FAIL: SPU\n");
	}

	if (test_vag_file(vag_lba, vag_sz) == 0) {
		stages |= STAGE_VAG_OK;
		gpu_draw_telemetry_bar(stages);
	} else {
		psx_puts("STAGE_FAIL: VAG\n");
	}

	uint32_t xa_sectors = (xa_sz + 2047u) / 2048u;
	psx_puts("[XA] streaming sectors=");
	psx_putdec(xa_sectors);
	psx_puts("\n");
	if (cd_play_xa_stream(xa_lba, xa_sectors, 1, 0) == 0 &&
	    cd_play_xa_stream(xa_lba, xa_sectors, 1, 0) == 0) {
		stages |= STAGE_XA_OK;
		gpu_draw_telemetry_bar(stages);
		psx_puts("[XA] CD_XA_PLAYBACK_OK\n");
	} else {
		psx_puts("STAGE_FAIL: XA\n");
	}

	uint32_t cd_sectors = (strcd_sz + 2047u) / 2048u;
	uint32_t cd_frames = 0, cd_crc = 0;
	psx_puts("[STRCD] combined playback sectors=");
	psx_putdec(cd_sectors);
	psx_puts("\n");
	if (cd_play_strcd_stream(strcd_lba, cd_sectors, 1, 0, 160, 128, &cd_frames, &cd_crc) == 0) {
		stages |= STAGE_STRCD_OK;
		gpu_draw_telemetry_bar(stages);
		psx_puts("[STRCD] frames=");
		psx_putdec(cd_frames);
		psx_puts(" crc=0x");
		psx_puthex(cd_crc);
		psx_puts("\n");
	} else {
		psx_puts("STAGE_FAIL: STRCD\n");
	}

	uint32_t required = STAGE_DISC_OK | STAGE_SBS_OK | STAGE_STRV_OK |
	                    STAGE_SPU_OK | STAGE_VAG_OK | STAGE_XA_OK | STAGE_STRCD_OK;
	if ((stages & required) == required) {
		stages |= STAGE_ALL_OK;
		gpu_draw_telemetry_bar(stages);
		psx_puts("\nALL_TESTS_PASSED\n");
	} else {
		psx_puts("\nTESTS_FAILED mask=0x");
		psx_puthex(stages);
		psx_puts("\n");
	}

	for (;;) {
		delay_cycles(100000);
	}
	return 0;
}
