/* The patch bay (mixers and amplitude modulators), curves, LFO waveforms and
 * delay-write block mod factory|one (122) and mod factory|two (123) share.
 */
#ifndef H35K_MODFACTORY_CORE_H
#define H35K_MODFACTORY_CORE_H

#include <stdint.h>

enum {
  H35K_MODFACTORY_CORE_DESTS = 28,
  H35K_MODFACTORY_CORE_SOURCES = 26, /* the larger bus, mod factory|one's */
  H35K_MODFACTORY_CORE_LFO_MASK = 0x3F,
  H35K_MODFACTORY_CORE_PEAK_DECAY = 0x0100,
  H35K_MODFACTORY_CORE_KNOB_CLOCK_REST = 0x7FFF,
  H35K_MODFACTORY_CORE_NOISE_REST = 0x000D,
  H35K_MODFACTORY_CORE_NOISE_CARRY_REST = 0x0011
};

typedef struct {
  uint8_t dest[H35K_MODFACTORY_CORE_DESTS]; /* source index per destination */
  int16_t mix_amount[8];                    /* 1a, 1b, .., 4b */
  int16_t am_amount[2];
  int16_t am_offset[2];
  int16_t mod_scale[2];
} h35k_modfactory_core_config;

typedef struct {
  int16_t bus[H35K_MODFACTORY_CORE_SOURCES]; /* every source's word */
  int32_t mix_product;                       /* mixer 1's A input times its amount */
  int16_t am_gain[2];
  int32_t am_acc; /* a modulator's offset plus its modulation, and the product alone */
  int32_t am_product;
  uint16_t noise_carry;
} h35k_modfactory_core_state;

extern const int16_t h35k_modfactory_core_env_curve[257];
extern const int16_t h35k_modfactory_core_duck_curve[257];
extern const int16_t h35k_modfactory_core_lfo_wave[390];

/* The word of the source patched to a destination. */
int16_t h35k_modfactory_core_src(const h35k_modfactory_core_state *state,
                                 const h35k_modfactory_core_config *config, unsigned dest);

/* a + frac * (b - a), as the DSPs interpolate a table or a delay tap; the
 * _acc form also gives the accumulator. */
int16_t h35k_modfactory_core_interp(uint16_t frac, int16_t a, int16_t b);
int16_t h35k_modfactory_core_interp_acc(uint16_t frac, int16_t a, int16_t b, int32_t *acc_out);

/* A 257-word curve at a level. */
int16_t h35k_modfactory_core_curve(const int16_t *table, int32_t acc);

/* The four mixers and the two amplitude modulators, onto the bus. */
void h35k_modfactory_core_mixers(h35k_modfactory_core_state *state,
                                 const h35k_modfactory_core_config *config);

/* A delay's next four-word block: input plus feedback. */
void h35k_modfactory_core_delay_fill(int16_t block[4], int16_t feedback, const int16_t in[4],
                                     const int16_t out[4]);

void h35k_modfactory_core_lfo_set_phase(int16_t *phase, uint16_t *phase_lo, int32_t acc);

/* A free-running LFO's phase words after `loops` steps of `rate` from phase 0. */
void h35k_modfactory_core_lfo_align(int16_t *phase, uint16_t *phase_lo, int16_t rate,
                                    uint64_t loops);

/* A triggered LFO's phase words after `loops` steps of `rate` from the rest state with
 * no trigger: it ramps up once to the end of its waveform and holds there. Returns 1
 * once it holds. */
int h35k_modfactory_core_ramp_align(int16_t *phase, uint16_t *phase_lo, int16_t rate,
                                    uint64_t loops);

/* The noise source's words after `loops` steps from the rest state. */
void h35k_modfactory_core_noise_align(int16_t *noise, uint16_t *carry, uint64_t loops);

#endif /* H35K_MODFACTORY_CORE_H */
