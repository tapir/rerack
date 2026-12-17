/* The firmware side of one effect: the co-simulation adapter the recorder drives.
 * The recorder owns the test description (h35k_effect); an adapter only boots the
 * firmware, applies the device's own knob edits and reports the words and audio
 * the firmware produces.
 */
#ifndef H35K_FIRMWARE_H
#define H35K_FIRMWARE_H

#include "h35k_cosim.h"
#include "h35k_effect.h"

#include <stdint.h>

/* The state every adapter shares: the co-simulation and the last MDAC codes it
 * has read. One adapter's firmware struct embeds it first. */
typedef struct {
  h35k_cosim *cosim;
  size_t mdac_scanned;
  int16_t dry[2];
  int16_t wet[2];
} h35k_firmware_base;

/* The ideal MDAC blend, floored and saturated, kept independent of
 * h35k_mix_sample so a fixture never checks the code it was recorded with. */
static inline int16_t h35k_firmware_mix(const h35k_firmware_base *base, unsigned channel,
                                        int16_t wet, int16_t dry) {
  const int32_t sum = (int32_t)wet * base->wet[channel] + (int32_t)dry * base->dry[channel];
  const int32_t scaled = sum >= 0 ? sum / 256 : (sum - 255) / 256;
  return (int16_t)(scaled > 32767 ? 32767 : scaled < -32768 ? -32768 : scaled);
}

/* A big-endian word of the 6809's RAM. */
unsigned h35k_firmware_read_word(const h35k_cosim *cosim, uint16_t address);
int16_t h35k_firmware_read_s16(const h35k_cosim *cosim, uint16_t address);
int h35k_firmware_run_silence(h35k_cosim *cosim, int frames);
int h35k_firmware_settle(h35k_cosim *cosim, int frames);
/* Silence until the DSPs sit at these PCs at a frame's start; pc3 0 leaves DSP3 out. */
int h35k_firmware_run_to_rest(h35k_cosim *cosim, int max_frames, uint16_t pc1, uint16_t pc2,
                              uint16_t pc3);
/* Takes the MDAC writes since the last call into the base's Mix codes, and the
 * feedback codes where an effect has them. */
int h35k_firmware_refresh_mdac(h35k_firmware_base *base);
int h35k_firmware_refresh_mdac_feedback(h35k_firmware_base *base, int16_t *left, int16_t *right);
/* The NRPN data for a value: a knob beyond 14 bits is sent halved, its upper
 * half as negative data. */
int h35k_firmware_nrpn_data(const h35k_knob *knob, int value);
/* Sends an NRPN until the page word at address holds the expected value. */
int h35k_firmware_nrpn_retry(h35k_cosim *cosim, int parameter, int value, uint16_t address,
                             int expected);
/* A freshly booted board at rest; rest_frames 0 keeps its power-up state, and
 * pc3 0 waits for DSP1 and DSP2 only. */
h35k_cosim *h35k_firmware_boot_one(int boot_frames, int boot_program, int bio_phase, int nmi_period,
                                   int rest_frames, uint16_t pc1, uint16_t pc2, uint16_t pc3);

typedef struct {
  const h35k_effect *effect;
  void *(*open)(void);
  /* Reloads the effect's default program and returns to its aligned rest state. */
  int (*restart)(void *instance);
  /* The raw knob values the firmware holds after a fresh load, in table order;
   * -1 on failure. */
  int (*defaults)(void *instance, int32_t *values);
  /* The factory program numbers built on this algorithm, ascending; returns
   * the count, or 0 when the effect has none. */
  unsigned (*factory)(void *instance, int *programs, unsigned capacity);
  /* Loads one factory program and reports its knob values; 0 on success. */
  int (*load_program)(void *instance, int program, int32_t *values);
  /* One knob turn through the 6809's own edit path; 0 on success. */
  int (*set_knob)(void *instance, unsigned knob, int value);
  /* The setup words, in the order h35k_effect::setup writes them; 0 on success. */
  int (*words)(void *instance, int16_t *words);
  /* One stereo frame; 0 on success. */
  int (*frame)(void *instance, int16_t left, int16_t right, int16_t *out_left, int16_t *out_right);
  /* Synthesizer-clocked effects only, NULL for the others, which use `frame`:
   * one stereo frame's conversions in time order, at most `capacity`; 0 on
   * success. */
  int (*conversions)(void *instance, int16_t left, int16_t right, h35k_da_conversion *conversions,
                     size_t capacity, size_t *count);
  /* With `conversions`: the Mix MDAC codes in force; 0 on success. */
  int (*mix)(void *instance, int16_t wet[2], int16_t dry[2]);
  void (*close)(void *instance);
} h35k_firmware_ops;

#define H35K_FIRMWARE_ENTRY(name) extern const h35k_firmware_ops h35k_firmware_##name;
H35K_EFFECTS(H35K_FIRMWARE_ENTRY)
#undef H35K_FIRMWARE_ENTRY

#endif /* H35K_FIRMWARE_H */
