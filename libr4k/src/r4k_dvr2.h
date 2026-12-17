/* Reverb 4000 DVR-2 (algorithm 7): the EMT250-style generic reverb.
 *
 * The H8 boot fetches the algorithm image, uploads the room response and the
 * modulation ramp, runs the preset loaders and then feeds the DSP in eight
 * frame blocks. The wet engine keeps its tank and reflection delays above
 * X:0x180000; the low banks hold the front end, the mixer and the algorithm's
 * live words.
 *
 * A config carries the coefficient groups the preset translation stages, in
 * the order the firmware writes them; the knobs are already resolved into
 * them. state_init copies them into the state and settles the engine; a
 * process call whose config differs applies only the words that moved, at the
 * next eight frame block, so the tail keeps running. A config belongs to the
 * sample rate it was built for; a config for another rate is ignored until the
 * state is initialized again.
 */
#ifndef R4K_DVR2_H
#define R4K_DVR2_H

#include <stddef.h>
#include <stdint.h>

#include "r4k_base.h"

enum {
  /* The firmware's low banks the reference fixtures dump. */
  R4K_DVR2_WORDS = 0x800,
  /* Delay memory X:0x180000..0x1a0fff; the modulation ramp above it is a
   * firmware table, not state. */
  R4K_DVR2_LONG_BASE = 0x180000,
  R4K_DVR2_LONG_WORDS = 0x21000,
  /* The larger of the two room responses, 150 words at 44.1/88.2 kHz. */
  R4K_DVR2_IMPULSE_WORDS = 150,
};

/* The coefficient groups the preset translation stages. Each base names a run
 * of consecutive firmware addresses, given in its comment; the setup's private
 * address map fills them, last write wins, and the runtime copies them into the
 * matching state groups. */
enum {
  R4K_DVR2_COEF_X_FLAGS = 0,                         /* X:0x09..0x0a */
  R4K_DVR2_COEF_X_GRAPH = R4K_DVR2_COEF_X_FLAGS + 2, /* X:0x0c..0x0d */
  R4K_DVR2_COEF_X_SMOOTH = R4K_DVR2_COEF_X_GRAPH + 2, /* X:0x5a..0x5b */
  R4K_DVR2_COEF_X_TAPS = R4K_DVR2_COEF_X_SMOOTH + 2, /* X:0x74..0x8d */
  R4K_DVR2_COEF_X_DELAY = R4K_DVR2_COEF_X_TAPS + 26, /* X:0xd6..0xd7 */
  R4K_DVR2_COEF_X_RATE = R4K_DVR2_COEF_X_DELAY + 2,  /* X:0xd9 */
  R4K_DVR2_COEF_X_MIX = R4K_DVR2_COEF_X_RATE + 1,    /* X:0x400..0x404 */
  R4K_DVR2_COEF_X_BANKS = R4K_DVR2_COEF_X_MIX + 5,   /* X:0x620..0x638 */
  R4K_DVR2_COEF_Y_GATE = R4K_DVR2_COEF_X_BANKS + 25, /* Y:0x12..0x13 */
  R4K_DVR2_COEF_Y_GRAPH = R4K_DVR2_COEF_Y_GATE + 2,  /* Y:0x41..0x4c */
  R4K_DVR2_COEF_Y_TANK = R4K_DVR2_COEF_Y_GRAPH + 12, /* Y:0x57..0xe5 */
  R4K_DVR2_COEF_Y_PREDELAY_A = R4K_DVR2_COEF_Y_TANK + 143, /* Y:0xea */
  R4K_DVR2_COEF_Y_PREDELAY_B = R4K_DVR2_COEF_Y_PREDELAY_A + 1, /* Y:0xec..0xed */
  R4K_DVR2_COEF_Y_PREDELAY_C = R4K_DVR2_COEF_Y_PREDELAY_B + 2, /* Y:0xef */
  R4K_DVR2_COEF_Y_OUTPUT = R4K_DVR2_COEF_Y_PREDELAY_C + 1, /* Y:0xf1..0x151 */
  R4K_DVR2_COEF_Y_MIXER = R4K_DVR2_COEF_Y_OUTPUT + 97, /* Y:0x430..0x435 */
  R4K_DVR2_COEF_Y_WEIGHTS = R4K_DVR2_COEF_Y_MIXER + 6, /* Y:0x652..0x655 */
  R4K_DVR2_COEFS = R4K_DVR2_COEF_Y_WEIGHTS + 4,
};

typedef struct {
  unsigned sample_rate; /* 44100, 48000, 88200 or 96000 */
  int32_t coef[R4K_DVR2_COEFS];
  bool legacy_mode;
} r4k_dvr2_config;

/* Each group is one of the firmware's contiguous runs, with the addresses in
 * the comment; a run keeps the few words inside it the engine never touches, so
 * the registers' translated addresses stay consecutive. */
typedef struct {
  int32_t x_control[0x20];      /* X:0x000..0x01f: cursors, meters, flags */
  int32_t x_smoothing[0x04];    /* X:0x058..0x05b: mixer job words */
  int32_t x_lattice[0x10];      /* X:0x05e..0x06d: lattice working pair */
  int32_t x_lines[0x56];        /* X:0x074..0x0c9: tap and allpass lines */
  int32_t x_late[0x0d];         /* X:0x0d2..0x0de: late filter and delay words */
  int32_t x_tank_scratch[0x16]; /* X:0x0e8..0x0fd: tank FIR and interpolation */
  int32_t x_decimator[0xc8];    /* X:0x100..0x1c7: half-band decimator ring */
  int32_t x_mix_gains[0x05];    /* X:0x400..0x404: wet and dry gain words */
  int32_t x_job[0x04];          /* X:0x405..0x408: smoothing job and phase */
  int32_t x_dry[0x10];          /* X:0x409..0x418: dry block, [frame][channel] */
  int32_t x_accumulators[0x06]; /* X:0x600..0x605: tank 48-bit accumulators */
  int32_t x_tank[0x2d];         /* X:0x60c..0x638: interpolator and bank words */
  int32_t x_mix_belt[0x40];     /* X:0x700..0x73f: mixer belt */
  int32_t x_wet_belt[0x40];     /* X:0x740..0x77f: wet belt */
  int32_t x_dc[0x02];           /* X:0x781..0x782: input DC filter high words */

  int32_t y_control[0x20];       /* Y:0x000..0x01f: drive, meter and gate words */
  int32_t y_graph[0x0c];         /* Y:0x041..0x04c: tank pointer and step graph */
  int32_t y_tank[0xfb];          /* Y:0x057..0x151: tank coefficients and state */
  int32_t y_interp_left[0x64];   /* Y:0x280..0x2e3: interpolator ring, left */
  int32_t y_interp_right[0x64];  /* Y:0x300..0x363: interpolator ring, right */
  int32_t y_wet_gain[0x05];      /* Y:0x400..0x404: wet and dry glide words */
  int32_t y_mixer[0x20];         /* Y:0x420..0x43f: live gains and targets */
  int32_t y_peaks[0x04];         /* Y:0x440..0x443: wet and mix peaks */
  int32_t y_status[0x24];        /* Y:0x444..0x467: status words and captured mix */
  int32_t y_tap_state[0x05];     /* Y:0x601..0x605: delay tap words */
  int32_t y_filter_state[0x05];  /* Y:0x607..0x60b: tank filter state */
  int32_t y_bank_state[0x14];    /* Y:0x60c..0x61f: bank filter state */
  int32_t y_bank_gain[0x19];     /* Y:0x639..0x651: gliding bank gains */
  int32_t y_weights[0x04];       /* Y:0x652..0x655: late reflection weights */
  int32_t y_dc[0x02];            /* Y:0x781..0x782: input DC filter low words */

  int32_t long_state[R4K_DVR2_LONG_WORDS]; /* X:0x180000..0x1a0fff */
  int32_t impulse[R4K_DVR2_IMPULSE_WORDS]; /* the rate's room response */
  unsigned impulse_words;                  /* 110 at 48 and 96 kHz, 150 at 44.1/88.2, else 0 */
  r4k_dvr2_config applied;
  r4k_chunk chunk;
  unsigned sample_rate;
} r4k_dvr2_state;

/* The rest point: the boot words, the config's coefficients, a cleared delay
 * memory, the rate's room response and eight silent blocks. A NULL argument or
 * a config for another rate than the four the library runs at leaves the state
 * untouched. */
void r4k_dvr2_state_init(r4k_dvr2_state *state, const r4k_dvr2_config *config);

void r4k_dvr2_process_split(r4k_dvr2_state *state, const r4k_dvr2_config *config,
                            const int32_t *in_l, const int32_t *in_r, int32_t *out_l,
                            int32_t *out_r, size_t frames);

void r4k_dvr2_process_f32(r4k_dvr2_state *state, const r4k_dvr2_config *config, const float *in_l,
                          const float *in_r, float *out_l, float *out_r, size_t frames);

void r4k_dvr2_process_interleaved(r4k_dvr2_state *state, const r4k_dvr2_config *config,
                                  const int32_t *in, int32_t *out, size_t frames);

void r4k_dvr2_process_frame(r4k_dvr2_state *state, const r4k_dvr2_config *config,
                            const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]);

#endif /* R4K_DVR2_H */
