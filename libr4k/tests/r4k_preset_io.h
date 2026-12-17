#ifndef R4K_PRESET_IO_H
#define R4K_PRESET_IO_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define R4K_AMBIATOR_BOX_MAGIC "R4KAB007"
#define R4K_NONLIN2_PRESET_MAGIC "R4KNP001"
#define R4K_REVERB4_PRESET_MAGIC "R4KRP001"
#define R4K_VSS4TS_PRESET_MAGIC "R4KTP001"
#define R4K_AUTOMATION_MAGIC "R4KAU001"
#define R4K_AUTOMATION_DRY_MAGIC "R4KAU002"
#define R4K_AUTOMATION_SEQUENCE_MAGIC "R4KAS001"
#define R4K_AUTOMATION_SEQUENCE_DRY_MAGIC "R4KAS002"
#define R4K_PRESET_DRY_MAGIC "R4KDR001"
#define R4K_DVR2_PRESET_MAGIC "R4KDP004"
#define R4K_VSS3_PRESET_MAGIC "R4K3P004"
#define R4K_VSS4_PRESET_MAGIC "R4K4P004"
#define R4K_VSS4_PAN_MAGIC "R4K4P005"
#define R4K_AUDIO_MAGIC "R4KAV001"
/* An optional prefix: two more streams follow the effect's own streams. */
#define R4K_STATUS_MAGIC "R4KST001"

/* The input of an R4K_AUDIO_MAGIC fixture, generated again at replay. */
enum {
  R4K_AUDIO_SIGNAL = 0,
  R4K_AUDIO_IMPULSE = 1,
  R4K_AUDIO_SILENCE = 2,
  R4K_AUDIO_MODE_COUNT = 3,
  /* 524,288 eight-frame blocks: 4,194,304 frames, 43.7 s at 96 kHz. */
  R4K_AUDIO_BLOCKS_MAX = 1 << 19,
  /* Edits one R4K_AUTOMATION_SEQUENCE_MAGIC fixture may hold. */
  R4K_EDITS_MAX = 256,
};

enum {
  R4K_AMBIATOR_BOX_BASE = 0x180000,
  R4K_AMBIATOR_BOX_ARENA = 0x80000,
  R4K_AMBIATOR_BOX_BLOCKS = 2048,
  R4K_PRESET_BLOCKS = 4096,
  R4K_PRESET_IMPULSE = 0x100000,
};

static inline uint32_t r4k_preset_input_word(uint32_t frame, unsigned channel, bool stress) {
  if (!stress) {
    return frame == channel ? R4K_PRESET_IMPULSE : 0;
  }
  uint32_t n = 2 * frame + channel + 1;
  n ^= n >> 16;
  n *= UINT32_C(0x7feb352d);
  n ^= n >> 15;
  n *= UINT32_C(0x846ca68b);
  n ^= n >> 16;
  return n >> 8;
}

static inline bool r4k_preset_write_word(FILE *file, uint32_t word) {
  const uint8_t bytes[] = {(uint8_t)(word >> 16), (uint8_t)(word >> 8), (uint8_t)word};
  return fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
}

static inline bool r4k_preset_read_word(FILE *file, uint32_t *word) {
  uint8_t bytes[3];
  if (fread(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) {
    return false;
  }
  *word = (uint32_t)bytes[0] << 16 | (uint32_t)bytes[1] << 8 | bytes[2];
  return true;
}

static inline uint32_t r4k_preset_be32(const uint8_t bytes[4]) {
  return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

static inline bool r4k_preset_read_be32(FILE *file, uint32_t *word) {
  uint8_t bytes[4];
  if (fread(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) {
    return false;
  }
  *word = r4k_preset_be32(bytes);
  return true;
}

/* The high bit of the rate word selects noise without changing the fixture layout. */
enum { R4K_PRESET_STRESS_BIT = 0x800000 };

static inline bool r4k_preset_write_rate(FILE *file, unsigned hz, bool stress) {
  return r4k_preset_write_word(file, hz | (stress ? R4K_PRESET_STRESS_BIT : 0));
}

static inline bool r4k_preset_read_rate(FILE *file, uint32_t *hz, bool *stress) {
  if (!r4k_preset_read_word(file, hz)) {
    return false;
  }
  *stress = (*hz & R4K_PRESET_STRESS_BIT) != 0;
  *hz &= ~(uint32_t)R4K_PRESET_STRESS_BIT;
  return true;
}

#endif /* R4K_PRESET_IO_H */
