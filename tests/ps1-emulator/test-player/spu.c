#include "psx_hw.h"

void spu_init_hardware(void) {
	SPU_CNT = 0x0000u;
	SPU_MAIN_VOL_L = 0x3FFFu;
	SPU_MAIN_VOL_R = 0x3FFFu;
	SPU_KEY_OFF_L = 0xFFFFu;
	SPU_KEY_OFF_H = 0x00FFu;
	SPU_CD_VOL_L = 0x7FFFu;
	SPU_CD_VOL_R = 0x7FFFu;
	SPU_EXT_VOL_L = 0x0000u;
	SPU_EXT_VOL_R = 0x0000u;
	SPU_RAM_DTC = 0x0004u;
	/* Bit 15: SPU Enable, Bit 14: Unmute SPU, Bit 0: CD Audio Enable */
	SPU_CNT = 0xC001u;
	delay_cycles(4000);
}

void spu_play_adpcm_file(const uint8_t *adpcm_data, uint32_t byte_len, uint32_t sample_rate, uint32_t duration_ticks) {
	if (!adpcm_data || byte_len < 16) return;

	/* Stop voice 0 before updating SPU RAM */
	SPU_KEY_OFF_L = 0x0001u;
	delay_cycles(2000);

	/* Upload ADPCM data to SPU Sound RAM at 0x1000 (address unit = 8 bytes -> 0x0200) */
	uint32_t aligned_len = byte_len & ~15u;
	/* SPU Sound RAM starts at 0x0000..0x7FFFF; reserve 0x1000..0x60000 (~380 KB) */
	if (aligned_len > 360u * 1024u) aligned_len = 360u * 1024u;

	const uint32_t spu_base = 0x1000u;
	SPU_RAM_DTC = 0x0004u;

	/* Transfer in 64-byte chunks (SPU FIFO is 64 bytes = 32 halfwords) */
	uint32_t off = 0;
	while (off < aligned_len) {
		uint32_t chunk = aligned_len - off;
		if (chunk > 64u) chunk = 64u;
		SPU_RAM_ADDR = (uint16_t)((spu_base + off) >> 3);
		for (uint32_t i = 0; i < chunk; i += 2u) {
			uint16_t hw = (uint16_t)adpcm_data[off + i] | ((uint16_t)adpcm_data[off + i + 1u] << 8);
			SPU_RAM_FIFO = hw;
		}
		/* Enable Manual Write DMA transfer mode (bits 4..5 = 1) */
		SPU_CNT = 0xC011u;
		uint32_t guard = 200000u;
		while ((SPU_STAT & 0x0400u) && --guard) {}
		SPU_CNT = 0xC001u;
		off += chunk;
	}

	/* Configure Voice 0 */
	uint32_t pitch = (sample_rate << 12) / 44100u;
	SPU_VOICE_VOL_L(0) = 0x3FFFu;
	SPU_VOICE_VOL_R(0) = 0x3FFFu;
	SPU_VOICE_PITCH(0) = (uint16_t)pitch;
	SPU_VOICE_ADDR(0)  = (uint16_t)(spu_base >> 3);
	/* Fast attack, full sustain */
	SPU_VOICE_ADSR1(0) = 0x00FFu;
	SPU_VOICE_ADSR2(0) = 0x7FC0u;

	SPU_KEY_ON_L = 0x0001u;
	delay_cycles(duration_ticks);
	SPU_KEY_OFF_L = 0x0001u;
	delay_cycles(10000);
}
