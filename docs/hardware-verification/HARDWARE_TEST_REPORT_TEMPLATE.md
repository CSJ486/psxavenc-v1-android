# Physical PS1 Hardware Verification Report Template

**Tester:**  
**Date:**  
**App Version:** (`com.csj486.psxencoderandroidv1`)  
**Console Model & Revision:** (e.g., SCPH-5501 PU-18 / PSone SCPH-101)  
**Region:** (`NTSC-U/C` / `NTSC-J` / `PAL`)  
**Boot Method:** (Modchip CD-R / Tonyhax / Unirom / XStation / PSIO / MODE)  
**Display Output:** (Composite / S-Video / RGB SCART CRT / Retrotink)  

| Format | Fixture / Encoded File | Video Playback | Audio Playback | Notes | Status |
|---|---|---|---|---|---|
| `STRCD` (2352 B) | `TESTCD.STR` | MDEC sync / glitches? | XA 37.8 kHz pitch / dropouts? | | PENDING |
| `STRV` (2048 B) | `TESTV.STR` | Frame cadence smooth? | N/A | | PENDING |
| `SBS` (raw BS) | `TESTSBS.BS` | Macroblocks & aspect OK? | N/A | | PENDING |
| `XACD` / `XA` | `TESTXA.XA` | N/A | Stereo channel clean? | | PENDING |
| `SPU` / `VAG` | `TESTSPU.SPU` / `TESTVAG.VAG` | N/A | Pitch & loop point clean? | | PENDING |
| `ADP` (AIFF-APCM) | `TESTADP.ADP` | N/A | Decoded output clean? | | PENDING |

## Observations & Issues Found
- CD-ROM seek behavior:
- SPU reverb / channel mix observations:
- Overall Result: `NOT TESTED`
