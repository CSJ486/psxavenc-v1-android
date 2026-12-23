#include "psx_hw.h"

static uint8_t to_bcd(uint32_t v) {
	return (uint8_t)(((v / 10u) << 4) | (v % 10u));
}

static uint32_t from_bcd(uint8_t b) {
	return (uint32_t)(((b >> 4) * 10u) + (b & 0x0Fu));
}

static void lba_to_msf(uint32_t lba, uint8_t out_msf[3]) {
	uint32_t abs = lba + 150u;
	uint32_t m = abs / 4500u;
	uint32_t rem = abs % 4500u;
	uint32_t s = rem / 75u;
	uint32_t f = rem % 75u;
	out_msf[0] = to_bcd(m);
	out_msf[1] = to_bcd(s);
	out_msf[2] = to_bcd(f);
}

static uint32_t msf_to_lba(uint8_t m, uint8_t s, uint8_t f) {
	uint32_t total = from_bcd(m) * 4500u + from_bcd(s) * 75u + from_bcd(f);
	return (total >= 150u) ? (total - 150u) : 0u;
}

static void cd_ack_and_drain(uint8_t *out_irq, uint8_t *resp, uint32_t *out_len) {
	CDROM_REG0 = 1;
	uint8_t irq = CDROM_REG3 & 0x07u;
	uint32_t n = 0;
	while ((CDROM_REG0 & (1u << 5)) && n < 16u) {
		uint8_t b = CDROM_REG1;
		if (resp) resp[n] = b;
		n++;
	}
	/* Ack INT flags */
	CDROM_REG0 = 1;
	CDROM_REG3 = 0x1Fu;
	delay_cycles(16);
	if (out_irq) *out_irq = irq;
	if (out_len) *out_len = n;
}

static int cd_wait_irq(uint8_t *out_irq, uint8_t *resp, uint32_t *out_len, uint32_t max_loops) {
	for (uint32_t i = 0; i < max_loops; i++) {
		CDROM_REG0 = 1;
		uint8_t irq = CDROM_REG3 & 0x07u;
		if (irq != 0) {
			cd_ack_and_drain(out_irq, resp, out_len);
			return 0;
		}
	}
	return -1;
}

static int cd_send_cmd(uint8_t cmd, const uint8_t *params, uint32_t nparams, uint8_t *resp, uint32_t *out_len) {
	/* Clear any pending IRQ before sending */
	CDROM_REG0 = 1;
	if (CDROM_REG3 & 0x07u) {
		cd_ack_and_drain(NULL, NULL, NULL);
	}
	uint32_t guard = 200000u;
	while ((CDROM_REG0 & (1u << 7)) && --guard) {}

	CDROM_REG0 = 0;
	for (uint32_t i = 0; i < nparams; i++) {
		CDROM_REG2 = params[i];
	}
	CDROM_REG1 = cmd;

	uint8_t irq = 0;
	if (cd_wait_irq(&irq, resp, out_len, 2000000u) != 0) return -1;
	if (irq == 5) return -2;
	return (int)irq;
}

static int cd_send_cmd_wait2(uint8_t cmd, const uint8_t *params, uint32_t nparams) {
	uint8_t resp[16];
	uint32_t len = 0;
	int irq = cd_send_cmd(cmd, params, nparams, resp, &len);
	if (irq < 0) return irq;
	uint8_t irq2 = 0;
	if (cd_wait_irq(&irq2, resp, &len, 8000000u) != 0) return -3;
	return (irq2 == 5) ? -4 : 0;
}

int cd_init_hardware(void) {
	/* Enable all CDROM IRQs in status mask so IF flags latch */
	CDROM_REG0 = 1;
	CDROM_REG2 = 0x1Fu;
	CDROM_REG3 = 0x1Fu;

	if (cd_send_cmd_wait2(0x0A /* Init */, NULL, 0) != 0) return -1;
	cd_send_cmd(0x0C /* Demute */, NULL, 0, NULL, NULL);

	/* Configure CD Audio Volume Matrix (ATV): L->L 0x80, R->R 0x80 */
	CDROM_REG0 = 2;
	CDROM_REG2 = 0x80u;
	CDROM_REG3 = 0x00u;
	CDROM_REG0 = 3;
	CDROM_REG1 = 0x00u;
	CDROM_REG2 = 0x80u;
	CDROM_REG3 = 0x20u; /* ADPCTL: apply volume change, unmute */
	return 0;
}

static void cd_read_fifo_2048(uint8_t *dst) {
	CDROM_REG0 = 0;
	CDROM_REG3 = 0x80u; /* BFRD = 1 */
	uint32_t guard = 50000u;
	while (((CDROM_REG0 & (1u << 6)) == 0) && --guard) {}
	for (int i = 0; i < 2048; i++) {
		dst[i] = CDROM_REG2;
	}
	CDROM_REG0 = 0;
	CDROM_REG3 = 0x00u;
}

int cd_read_sectors_data(uint32_t lba, uint32_t count, uint8_t *dst) {
	uint8_t mode = 0x80u; /* 2x speed, 2048-byte Form 1 */
	uint8_t msf[3];
	lba_to_msf(lba, msf);

	if (cd_send_cmd(0x0E /* Setmode */, &mode, 1, NULL, NULL) < 0) return -1;
	if (cd_send_cmd(0x02 /* Setloc */, msf, 3, NULL, NULL) < 0) return -2;
	if (cd_send_cmd(0x06 /* ReadN */, NULL, 0, NULL, NULL) < 0) return -3;

	for (uint32_t i = 0; i < count; i++) {
		uint8_t irq = 0, resp[16];
		uint32_t rlen = 0;
		if (cd_wait_irq(&irq, resp, &rlen, 8000000u) != 0) {
			cd_send_cmd_wait2(0x09 /* Pause */, NULL, 0);
			return -4;
		}
		if (irq == 5) {
			cd_send_cmd_wait2(0x09, NULL, 0);
			return -5;
		}
		if (irq == 1) {
			cd_read_fifo_2048(dst + (i * 2048u));
		} else {
			i--;
		}
	}
	cd_send_cmd_wait2(0x09 /* Pause */, NULL, 0);
	return 0;
}

static char upper_ascii(char c) {
	return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static int name_match_iso(const uint8_t *rec_name, uint8_t rec_len, const char *target) {
	uint32_t tlen = 0;
	while (target[tlen]) tlen++;
	/* Strip trailing ;1 from directory record for comparison if target has none */
	uint32_t cmp_len = rec_len;
	if (cmp_len >= 2 && rec_name[cmp_len - 2] == ';' && rec_name[cmp_len - 1] == '1') {
		cmp_len -= 2;
	}
	if (cmp_len != tlen && rec_len != tlen) return 0;
	uint32_t n = (rec_len == tlen) ? rec_len : cmp_len;
	for (uint32_t i = 0; i < n; i++) {
		if (upper_ascii((char)rec_name[i]) != upper_ascii(target[i])) return 0;
	}
	return 1;
}

static uint32_t read_le32_u(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int cd_find_file(const char *name, uint32_t *out_lba, uint32_t *out_size) {
	static uint8_t sec_buf[2048] __attribute__((aligned(4)));
	if (cd_read_sectors_data(16u, 1u, sec_buf) != 0) return -1;
	if (sec_buf[1] != 'C' || sec_buf[2] != 'D' || sec_buf[3] != '0' || sec_buf[4] != '0' || sec_buf[5] != '1') {
		return -2;
	}
	uint32_t root_lba = read_le32_u(sec_buf + 158);
	uint32_t root_size = read_le32_u(sec_buf + 166);
	uint32_t dir_sectors = (root_size + 2047u) / 2048u;
	if (dir_sectors == 0 || dir_sectors > 4u) dir_sectors = 1u;

	for (uint32_t s = 0; s < dir_sectors; s++) {
		if (cd_read_sectors_data(root_lba + s, 1u, sec_buf) != 0) return -3;
		uint32_t pos = 0;
		while (pos < 2048u) {
			uint8_t rlen = sec_buf[pos];
			if (rlen == 0) break;
			uint8_t nlen = sec_buf[pos + 32];
			if (pos + 33u + nlen <= 2048u && name_match_iso(sec_buf + pos + 33, nlen, name)) {
				if (out_lba) *out_lba = read_le32_u(sec_buf + pos + 2);
				if (out_size) *out_size = read_le32_u(sec_buf + pos + 10);
				return 0;
			}
			pos += rlen;
		}
	}
	return -4;
}

/* Play pure CD-XA stream directly through CDROM -> SPU CD mixer using Setmode 0x48 (1x speed) or 0xC8 */
int cd_play_xa_stream(uint32_t start_lba, uint32_t num_sectors, uint8_t file_num, uint8_t chan_num) {
	uint8_t filt[2] = { file_num, chan_num };
	uint8_t mode = 0x48u; /* 1x speed + XA-ADPCM to SPU + XA-Filter */
	uint8_t msf[3];
	lba_to_msf(start_lba, msf);

	cd_send_cmd(0x0C /* Demute */, NULL, 0, NULL, NULL);
	cd_send_cmd(0x0D /* Setfilter */, filt, 2, NULL, NULL);
	if (cd_send_cmd(0x0E /* Setmode */, &mode, 1, NULL, NULL) < 0) return -1;
	if (cd_send_cmd(0x02 /* Setloc */, msf, 3, NULL, NULL) < 0) return -2;
	if (cd_send_cmd(0x1B /* ReadS */, NULL, 0, NULL, NULL) < 0) return -3;

	uint32_t end_lba = start_lba + num_sectors;
	for (uint32_t polls = 0; polls < 400u; polls++) {
		delay_cycles(40000);
		uint8_t resp[16];
		uint32_t rlen = 0;
		/* Drain any IRQ cleanly without touching Setmode */
		CDROM_REG0 = 1;
		if (CDROM_REG3 & 0x07u) cd_ack_and_drain(NULL, NULL, NULL);
		if (cd_send_cmd(0x11 /* GetlocP */, NULL, 0, resp, &rlen) > 0 && rlen >= 8) {
			uint32_t cur_lba = msf_to_lba(resp[5], resp[6], resp[7]);
			if (cur_lba + 1u >= end_lba) break;
		}
	}
	cd_send_cmd_wait2(0x09 /* Pause */, NULL, 0);
	return 0;
}

#define STR_RING_SIZE 32u
static uint8_t  g_str_ring[STR_RING_SIZE][2048] __attribute__((aligned(4)));
static volatile uint32_t g_ring_head = 0;
static volatile uint32_t g_ring_tail = 0;
static volatile uint32_t g_ring_cnt  = 0;
static volatile uint8_t  g_ring_err  = 0;

static void cd_str_poll_ring(void) {
	if (g_ring_cnt >= STR_RING_SIZE) return;
	CDROM_REG0 = 1;
	uint8_t irq = CDROM_REG3 & 0x07u;
	if (irq == 0) return;

	uint8_t resp[16];
	uint32_t rlen = 0;
	cd_ack_and_drain(&irq, resp, &rlen);
	if (irq == 5) {
		g_ring_err = 1;
		return;
	}
	if (irq == 1) {
		cd_read_fifo_2048(g_str_ring[g_ring_head]);
		g_ring_head = (g_ring_head + 1u) & (STR_RING_SIZE - 1u);
		g_ring_cnt++;
	}
}

static uint8_t  g_bs_frame[128 * 1024] __attribute__((aligned(4)));

/* Real-time interleaved STRCD playback: XA audio plays via SPU hardware while video sectors decode via MDEC -> VRAM */
int cd_play_strcd_stream(uint32_t start_lba, uint32_t num_sectors, uint8_t file_num, uint8_t chan_num,
                         uint16_t width, uint16_t height, uint32_t *out_frames, uint32_t *out_crc) {
	uint8_t filt[2] = { file_num, chan_num };
	uint8_t mode = 0xC8u; /* 2x speed + XA-ADPCM to SPU + XA-Filter */
	uint8_t msf[3];
	lba_to_msf(start_lba, msf);

	g_ring_head = 0;
	g_ring_tail = 0;
	g_ring_cnt  = 0;
	g_ring_err  = 0;

	cd_send_cmd(0x0C /* Demute */, NULL, 0, NULL, NULL);
	cd_send_cmd(0x0D /* Setfilter */, filt, 2, NULL, NULL);
	if (cd_send_cmd(0x0E /* Setmode */, &mode, 1, NULL, NULL) < 0) return -1;
	if (cd_send_cmd(0x02 /* Setloc */, msf, 3, NULL, NULL) < 0) return -2;
	if (cd_send_cmd(0x1B /* ReadS */, NULL, 0, NULL, NULL) < 0) return -3;

	mdec_set_poll_cb(cd_str_poll_ring);

	int32_t cur_frame = -1;
	uint16_t cur_chunks = 0;
	uint16_t exp_chunks = 0;
	uint32_t cur_bs_size = 0;
	uint32_t frames_ok = 0;
	uint32_t agg_crc = 0;
	uint32_t prev_fcrc = 0;
	uint32_t distinct = 0;

	uint32_t sector_count = 0;
	uint32_t non_str_count = 0;
	uint32_t idle_loops = 0;
	while (sector_count < num_sectors && !g_ring_err && idle_loops < 15000000u) {
		cd_str_poll_ring();
		if (g_ring_cnt == 0) {
			idle_loops++;
			continue;
		}
		idle_loops = 0;

		const uint8_t *sec = g_str_ring[g_ring_tail];
		uint16_t magic = (uint16_t)sec[0] | ((uint16_t)sec[1] << 8);
		if (magic != 0x0160u) {
			g_ring_tail = (g_ring_tail + 1u) & (STR_RING_SIZE - 1u);
			g_ring_cnt--;
			sector_count++;
			if (++non_str_count >= 4u) break; /* Left TESTCD.STR stream */
			continue;
		}
		non_str_count = 0;

		uint16_t chunk_idx = (uint16_t)sec[4] | ((uint16_t)sec[5] << 8);
		uint16_t chunk_cnt = (uint16_t)sec[6] | ((uint16_t)sec[7] << 8);
		int32_t  frame_id  = (int32_t)((uint16_t)sec[8] | ((uint16_t)sec[9] << 8));
		uint32_t bs_bytes  = read_le32_u(sec + 12);

		if (chunk_cnt != 0 && (uint32_t)chunk_cnt * 2016u <= sizeof(g_bs_frame)) {
			if (frame_id != cur_frame) {
				cur_frame = frame_id;
				cur_chunks = 0;
				exp_chunks = chunk_cnt;
				cur_bs_size = bs_bytes;
			}
			if (chunk_idx < exp_chunks) {
				uint8_t *dst = g_bs_frame + ((uint32_t)chunk_idx * 2016u);
				const uint8_t *src = sec + 32;
				for (uint32_t k = 0; k < 2016u; k++) dst[k] = src[k];
				cur_chunks++;
			}
		}

		g_ring_tail = (g_ring_tail + 1u) & (STR_RING_SIZE - 1u);
		g_ring_cnt--;
		sector_count++;

		if (cur_frame >= 0 && cur_chunks == exp_chunks) {
			uint32_t fcrc = 0;
			int drc = mdec_decode_bs_frame_to_vram(g_bs_frame, cur_bs_size, width, height, 80, 32, &fcrc);
			if (drc == 0) {
				if (frames_ok == 0 || fcrc != prev_fcrc) distinct++;
				prev_fcrc = fcrc;
				agg_crc ^= fcrc;
				frames_ok++;
			} else {
				psx_puts("[STRCD_ERR] f=");
				psx_putdec((uint32_t)cur_frame);
				psx_puts(" rc=");
				psx_putdec((uint32_t)(-drc));
				psx_puts("\n");
			}
			cur_frame = -1;
			if (frames_ok >= 27u) break;
		}
	}

	mdec_set_poll_cb(NULL);
	psx_puts("[STRCD_END] secs=");
	psx_putdec(sector_count);
	psx_puts(" frames=");
	psx_putdec(frames_ok);
	psx_puts(" dist=");
	psx_putdec(distinct);
	psx_puts(" idle=");
	psx_putdec(idle_loops);
	psx_puts("\n");
	cd_send_cmd_wait2(0x09 /* Pause */, NULL, 0);
	if (out_frames) *out_frames = frames_ok;
	if (out_crc) *out_crc = agg_crc;
	return (frames_ok >= 10u && distinct >= 2u) ? 0 : -1;
}
