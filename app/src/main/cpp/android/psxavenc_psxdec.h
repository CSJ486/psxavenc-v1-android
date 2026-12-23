#ifndef PSXAVENC_PSXDEC_H
#define PSXAVENC_PSXDEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	int32_t prev1;
	int32_t prev2;
} psxdec_adpcm_state_t;

typedef struct {
	psxdec_adpcm_state_t left;
	psxdec_adpcm_state_t right;
} psxdec_xa_state_t;

/* Decodes a single 16-byte SPU-ADPCM block into 28 mono s16 PCM samples.
 * Returns false if end-of-stream trap flag (0x01|0x04) is encountered. */
int psxdec_spu_decode_block(psxdec_adpcm_state_t *state, const uint8_t block[16], int16_t out_pcm[28], uint8_t *out_flags);

/* Decodes an XA-ADPCM 2304-byte audio payload (18 sound groups x 128 bytes) into
 * interleaved s16 PCM samples. Returns number of sample frames written. */
int psxdec_xa_decode_payload(psxdec_xa_state_t *state, const uint8_t *payload, size_t payload_len,
                             bool stereo, int bits_per_sample, int16_t *out_pcm, int max_frames);

/* Decodes a PlayStation BS v2/v3 frame into planar YUV420P (caller-owned buffers).
 * width and height must be positive multiples of 16. */
bool psxdec_mdec_decode_bs_to_yuv420p(const uint8_t *bs_data, size_t bs_size,
                                      int width, int height,
                                      uint8_t *y_plane, int y_stride,
                                      uint8_t *u_plane, int u_stride,
                                      uint8_t *v_plane, int v_stride,
                                      int *out_bs_version,
                                      char *err_buf, size_t err_size);

/* IEEE 754 80-bit extended precision float parser for AIFF-APCM (.adp) sample rate. */
uint32_t psxdec_decode_ieee_extended(const uint8_t in[10]);

#endif /* PSXAVENC_PSXDEC_H */
