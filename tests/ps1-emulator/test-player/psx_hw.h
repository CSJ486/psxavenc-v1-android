#ifndef PSX_HW_H
#define PSX_HW_H

#include <stdint.h>
#include <stddef.h>

/* Uncached KSEG1 hardware I/O registers */
#define REG32(addr) (*(volatile uint32_t *)(addr))
#define REG16(addr) (*(volatile uint16_t *)(addr))
#define REG8(addr)  (*(volatile uint8_t *)(addr))

#define GPU_GP0     REG32(0xBF801810u)
#define GPU_GP1     REG32(0xBF801814u)

#define MDEC_DATA   REG32(0xBF801820u)
#define MDEC_CTRL   REG32(0xBF801824u)

#define CDROM_REG0  REG8(0xBF801800u)
#define CDROM_REG1  REG8(0xBF801801u)
#define CDROM_REG2  REG8(0xBF801802u)
#define CDROM_REG3  REG8(0xBF801803u)

#define DMA_MADR(ch) REG32(0xBF801080u + ((uint32_t)(ch) * 0x10u))
#define DMA_BCR(ch)  REG32(0xBF801084u + ((uint32_t)(ch) * 0x10u))
#define DMA_CHCR(ch) REG32(0xBF801088u + ((uint32_t)(ch) * 0x10u))
#define DMA_DPCR     REG32(0xBF8010F0u)
#define DMA_DICR     REG32(0xBF8010F4u)

#define SPU_VOICE_VOL_L(v) REG16(0xBF801C00u + ((uint32_t)(v) * 0x10u))
#define SPU_VOICE_VOL_R(v) REG16(0xBF801C02u + ((uint32_t)(v) * 0x10u))
#define SPU_VOICE_PITCH(v) REG16(0xBF801C04u + ((uint32_t)(v) * 0x10u))
#define SPU_VOICE_ADDR(v)  REG16(0xBF801C06u + ((uint32_t)(v) * 0x10u))
#define SPU_VOICE_ADSR1(v) REG16(0xBF801C08u + ((uint32_t)(v) * 0x10u))
#define SPU_VOICE_ADSR2(v) REG16(0xBF801C0Au + ((uint32_t)(v) * 0x10u))

#define SPU_MAIN_VOL_L REG16(0xBF801D80u)
#define SPU_MAIN_VOL_R REG16(0xBF801D82u)
#define SPU_KEY_ON_L   REG16(0xBF801D88u)
#define SPU_KEY_ON_H   REG16(0xBF801D8Au)
#define SPU_KEY_OFF_L  REG16(0xBF801D8Cu)
#define SPU_KEY_OFF_H  REG16(0xBF801D8Eu)
#define SPU_RAM_DTC    REG16(0xBF801DACu)
#define SPU_RAM_ADDR   REG16(0xBF801DA6u)
#define SPU_RAM_FIFO   REG16(0xBF801DA8u)
#define SPU_CNT        REG16(0xBF801DAAu)
#define SPU_STAT       REG16(0xBF801DAEu)
#define SPU_CD_VOL_L   REG16(0xBF801DB0u)
#define SPU_CD_VOL_R   REG16(0xBF801DB2u)
#define SPU_EXT_VOL_L  REG16(0xBF801DB4u)
#define SPU_EXT_VOL_R  REG16(0xBF801DB6u)

/* Stage flags for visual telemetry blocks */
#define STAGE_DISC_OK   (1u << 0)
#define STAGE_SBS_OK    (1u << 1)
#define STAGE_STRV_OK   (1u << 2)
#define STAGE_SPU_OK    (1u << 3)
#define STAGE_VAG_OK    (1u << 4)
#define STAGE_XA_OK     (1u << 5)
#define STAGE_STRCD_OK  (1u << 6)
#define STAGE_ALL_OK    (1u << 7)

static inline void delay_cycles(volatile uint32_t n) {
    while (n--) {
        __asm__ volatile("nop");
    }
}

static inline void bios_putchar(int c) {
    register int a0 __asm__("a0") = c;
    __asm__ volatile(
        "li $t1, 0x3D\n"
        "li $t2, 0xB0\n"
        "jalr $t2\n"
        "nop\n"
        :
        : "r"(a0)
        : "v0", "v1", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "t8", "t9", "ra", "memory"
    );
}

static inline void psx_puts(const char *s) {
    while (*s) {
        bios_putchar((unsigned char)*s++);
    }
}

static inline void psx_puthex(uint32_t v) {
    static const char hex[] = "0123456789ABCDEF";
    for (int shift = 28; shift >= 0; shift -= 4) {
        bios_putchar(hex[(v >> shift) & 0xFu]);
    }
}

static inline void psx_putdec(uint32_t v) {
    char buf[12];
    int i = 0;
    if (v == 0) {
        bios_putchar('0');
        return;
    }
    while (v > 0 && i < 11) {
        buf[i++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (i > 0) {
        bios_putchar(buf[--i]);
    }
}

static inline uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

static inline void gpu_wait_cmd(void) {
    while ((GPU_GP1 & (1u << 26)) == 0) {}
}

static inline void gpu_gp0(uint32_t v) {
    gpu_wait_cmd();
    GPU_GP0 = v;
}

static inline void gpu_fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint32_t bgr24) {
    gpu_wait_cmd();
    GPU_GP0 = 0x02000000u | (bgr24 & 0x00FFFFFFu);
    GPU_GP0 = ((uint32_t)y << 16) | x;
    GPU_GP0 = ((uint32_t)h << 16) | w;
}

static inline void gpu_init_320x240(void) {
    GPU_GP1 = 0x00000000u; /* Reset GPU */
    GPU_GP1 = 0x08000001u; /* 320x240, 15-bit, NTSC */
    GPU_GP1 = 0x06C60260u; /* Horizontal display range */
    GPU_GP1 = 0x07040010u; /* Vertical display range */
    GPU_GP1 = 0x05000000u; /* Display VRAM start (0,0) */
    GPU_GP1 = 0x03000000u; /* Display ON */

    gpu_gp0(0xE1000400u);  /* Draw mode */
    gpu_gp0(0xE3000000u);  /* Drawing area top-left (0,0) */
    gpu_gp0(0xE403FFFFu);  /* Drawing area bottom-right */
    gpu_gp0(0xE5000000u);  /* Drawing offset (0,0) */

    /* Clear screen to dark slate navy (BGR = 0x281810) */
    gpu_fill_rect(0, 0, 320, 240, 0x281810u);
}

/* Upload 15-bit pixels (must have even pixel count w*h) via GP0(0xA0) */
static inline void gpu_load_image(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint16_t *pixels) {
    uint32_t words = ((uint32_t)w * (uint32_t)h) >> 1;
    const uint32_t *p32 = (const uint32_t *)pixels;
    gpu_wait_cmd();
    GPU_GP0 = 0xA0000000u;
    GPU_GP0 = ((uint32_t)y << 16) | x;
    GPU_GP0 = ((uint32_t)h << 16) | w;
    for (uint32_t i = 0; i < words; i++) {
        GPU_GP0 = p32[i];
    }
}

/* Draw unambiguous 16x16 telemetry blocks aligned to 16px grid (32px pitch) at y=196 on 320x240 display */
static inline void gpu_draw_telemetry_bar(uint32_t stage_mask) {
    /* Dark background strip */
    gpu_fill_rect(0, 188, 320, 40, 0x101010u);
    /* Block 0: Pure White calibration anchor at x=16 */
    gpu_fill_rect(16, 196, 16, 16, 0xFFFFFFu);
    /* Blocks 1..7: Stages 0..6 at x=48..240 (Green = pass, Amber = pending) */
    for (uint32_t i = 0; i < 7; i++) {
        uint32_t color = (stage_mask & (1u << i)) ? 0x00FF00u : 0x004080u;
        gpu_fill_rect((uint16_t)(48u + i * 32u), 196, 16, 16, color);
    }
    /* Block 8: Final ALL_OK cyan anchor at x=272 (0xFFFF00 in BGR = Cyan) */
    uint32_t final_col = (stage_mask & STAGE_ALL_OK) ? 0xFFFF00u : 0x202020u;
    gpu_fill_rect(272, 196, 16, 16, final_col);
}

/* Hardware declarations */
int  cd_init_hardware(void);
int  cd_find_file(const char *name, uint32_t *out_lba, uint32_t *out_size);
int  cd_read_sectors_data(uint32_t lba, uint32_t count, uint8_t *dst);
int  cd_play_xa_stream(uint32_t start_lba, uint32_t num_sectors, uint8_t file_num, uint8_t chan_num);
int  cd_play_strcd_stream(uint32_t start_lba, uint32_t num_sectors, uint8_t file_num, uint8_t chan_num,
                          uint16_t width, uint16_t height, uint32_t *out_frames, uint32_t *out_crc);

void mdec_hw_init(void);
void mdec_set_poll_cb(void (*cb)(void));
int  mdec_decode_bs_frame_to_vram(const uint8_t *bs_data, uint32_t bs_size,
                                  uint16_t width, uint16_t height,
                                  uint16_t dst_x, uint16_t dst_y,
                                  uint32_t *out_pixel_crc);

void spu_init_hardware(void);
void spu_play_adpcm_file(const uint8_t *adpcm_data, uint32_t byte_len, uint32_t sample_rate, uint32_t duration_ticks);

#endif
