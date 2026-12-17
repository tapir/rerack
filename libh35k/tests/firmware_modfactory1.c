/* mod factory|one as the firmware runs it, at BIO phase 101: there DSP1's two
 * A/D reads fall on their own channels and every port access of the three
 * programs lies inside one frame. Every run powers up on 122 and rests on a
 * frame where all three programs start their four-frame loop. Knob turns go
 * through the OS's own NRPN path with atomic parameter delivery.
 *
 * Two firmware faults are corrected on the DSPs: a falling LFO ramp that
 * underruns its table clamps at the table's start ($0A7A, $0B75 read the phase
 * high instead of low), and a fall that starts beyond the table starts at its
 * end. A Delay In patch made while the delay loops is put back to the loop,
 * as Loop On leaves it. The audio starts from clean DSP state with the two
 * knob clocks at their long-idle count.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_modfactory1.h"

#include <stdio.h>
#include <stdlib.h>

#define MODFACTORY1_BOOT_FRAMES (44100 * 5)
#define MODFACTORY1_REST_FRAMES 5000
#define MODFACTORY1_BIO_PHASE 101

typedef struct {
  h35k_firmware_base base;
} modfactory1_firmware;

/* Each knob's host RAM word past the 28 patch words, in effect order. */
static const uint16_t k_address[H35K_MODFACTORY1_KNOBS - H35K_MODFACTORY1_DESTS] = {
    0x7042u, 0x7046u, 0x704Au, 0x704Cu, 0x7050u, 0x7052u, 0x7054u, 0x7056u, 0x7058u,
    0x705Au, 0x705Cu, 0x705Eu, 0x7060u, 0x7062u, 0x7064u, 0x7066u, 0x7068u, 0x706Au,
    0x706Cu, 0x7070u, 0x7074u, 0x7076u, 0x7078u, 0x707Cu, 0x7080u, 0x7082u, 0x7084u,
    0x7086u, 0x7088u, 0x708Au, 0x708Cu, 0x708Eu, 0x7090u, 0x7092u, 0x7094u, 0x7096u,
    0x7098u, 0x709Au, 0x709Cu, 0x709Eu, 0x70A0u, 0x70A2u, 0x70A4u, 0x70A6u, 0x70A8u,
    0x70ACu, 0x70B0u, 0x70B4u, 0x70B8u, 0x70BCu, 0x70C0u, 0x70C4u, 0x70C8u, 0x70CCu};

static int16_t modfactory1_dsp_word(const modfactory1_firmware *self, int dsp, int address) {
  return (int16_t)h35k_cosim_dsp_data(self->base.cosim, dsp, address);
}

static uint16_t modfactory1_knob_address(unsigned knob) {
  return knob < H35K_MODFACTORY1_DESTS ? (uint16_t)(0x700Au + 2u * knob)
                                       : k_address[knob - H35K_MODFACTORY1_DESTS];
}

static unsigned modfactory1_knob_nrpn(unsigned knob) {
  return knob < H35K_MODFACTORY1_DESTS ? knob : knob + 2u;
}

static int modfactory1_knob_value(const modfactory1_firmware *self, unsigned knob);
static int modfactory1_set_knob(void *instance, unsigned knob, int value);

static void modfactory1_lfo_hook(void *user, int dsp, uint16_t pc, int64_t tick) {
  modfactory1_firmware *self = user;
  (void)tick;
  if (dsp != 3) {
    return;
  }
  if (pc == 0x0AF0u && modfactory1_dsp_word(self, 3, 0x11) > 0x3F) {
    h35k_cosim_set_dsp_data(self->base.cosim, 3, 0x11, 0x3F);
  }
  if (pc == 0x0BEBu && modfactory1_dsp_word(self, 3, 0x13) > 0x3F) {
    h35k_cosim_set_dsp_data(self->base.cosim, 3, 0x13, 0x3F);
  }
}

static void modfactory1_clean_rest(modfactory1_firmware *self) {
  h35k_cosim *c = self->base.cosim;
  static const uint8_t k_dsp3_zero[] = {0x04, 0x05, 0x07, 0x09, 0x11, 0x12, 0x13,
                                        0x14, 0x28, 0x29, 0x2C, 0x2D, 0x4F};
  for (size_t i = 0; i < sizeof k_dsp3_zero; i++) {
    h35k_cosim_set_dsp_data(c, 3, k_dsp3_zero[i], 0u);
  }
  h35k_cosim_set_dsp_data(c, 3, 0x7C, 0x7FFFu);
  h35k_cosim_set_dsp_data(c, 3, 0x7F, 0x7FFFu);
  h35k_cosim_set_dsp_data(c, 1, 0x16, 0x000Du);
  h35k_cosim_set_dsp_data(c, 1, 0x29, 0x0011u);
  h35k_cosim_set_dsp_data(c, 1, 0x12, 0u);
  h35k_cosim_set_dsp_data(c, 1, 0x13, 0u);
  h35k_cosim_set_dsp_data(c, 2, 0x21, 0u);
  h35k_cosim_set_dsp_data(c, 2, 0x22, 0u);
  h35k_cosim_set_mailbox(c, 2, 0x7FFFu);
  h35k_cosim_delay_fill(c, 0u);
}

static int modfactory1_boot(modfactory1_firmware *self) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  config.bio_phase = MODFACTORY1_BIO_PHASE;
  config.boot_program = 122;
  h35k_cosim_destroy(self->base.cosim);
  self->base.cosim = h35k_cosim_create(&config);
  self->base.mdac_scanned = 0;
  if (self->base.cosim == NULL || h35k_cosim_boot(self->base.cosim, MODFACTORY1_BOOT_FRAMES) != 0) {
    return -1;
  }
  int16_t zero = 0;
  int16_t out[2];
  for (int i = 0;
       i < MODFACTORY1_REST_FRAMES || h35k_cosim_sample_index(self->base.cosim) % 4u != 0u; i++) {
    if (h35k_cosim_run(self->base.cosim, &zero, &zero, &out[0], &out[1], 1) != 0) {
      return -1;
    }
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  /* NRPN reaches only even words of a window above 8191, so a default odd one
   * (LFO 2 Freq's 9) is turned to the value the script can return to. */
  for (unsigned knob = 0; knob < H35K_MODFACTORY1_KNOBS; knob++) {
    const h35k_knob *record = &h35k_effect_modfactory1.knob[knob];
    const int value = modfactory1_knob_value(self, knob);
    const int snapped = h35k_knob_snap(record, h35k_knob_clamp(record, value));
    if (snapped != value && modfactory1_set_knob(self, knob, snapped) != 0) {
      return -1;
    }
  }
  if (h35k_cosim_dsp_program(self->base.cosim, 3, 0x0A7A) != 0x6611u ||
      h35k_cosim_dsp_program(self->base.cosim, 3, 0x0B75) != 0x6613u) {
    fprintf(stderr, "modfactory1: unexpected DSP3 LFO lower-bound tests\n");
    return -1;
  }
  h35k_cosim_set_dsp_program(self->base.cosim, 3, 0x0A7A, 0x6511u);
  h35k_cosim_set_dsp_program(self->base.cosim, 3, 0x0B75, 0x6513u);
  h35k_cosim_set_dsp_hook(self->base.cosim, modfactory1_lfo_hook, self);
  modfactory1_clean_rest(self);
  return h35k_firmware_refresh_mdac(&self->base);
}

static int modfactory1_knob_value(const modfactory1_firmware *self, unsigned knob) {
  return h35k_firmware_read_s16(self->base.cosim, modfactory1_knob_address(knob));
}

/* cppcheck-suppress constParameterCallback */
static int modfactory1_defaults(void *instance, int32_t *values) {
  const modfactory1_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_MODFACTORY1_KNOBS; knob++) {
    const h35k_knob *record = &h35k_effect_modfactory1.knob[knob];
    values[knob] =
        h35k_knob_snap(record, h35k_knob_clamp(record, modfactory1_knob_value(self, knob)));
  }
  return 0;
}

static int modfactory1_restart(void *instance) { return modfactory1_boot(instance); }

static void *modfactory1_open(void) {
  modfactory1_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (modfactory1_boot(self) != 0) {
    fprintf(stderr, "modfactory1: the firmware did not reach program 122's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int modfactory1_set_knob(void *instance, unsigned knob, int value) {
  modfactory1_firmware *self = instance;
  if (knob == H35K_MODFACTORY1_KNOB_1 || knob == H35K_MODFACTORY1_KNOB_2) {
    /* The instant host cannot advance DSP3 during the page's busy wait. */
    const int clock = knob == H35K_MODFACTORY1_KNOB_1 ? 0x7C : 0x7F;
    h35k_cosim_set_mailbox(self->base.cosim, 2, (uint16_t)modfactory1_dsp_word(self, 3, clock));
  }
  if (h35k_cosim_nrpn(self->base.cosim, (int)modfactory1_knob_nrpn(knob),
                      h35k_firmware_nrpn_data(&h35k_effect_modfactory1.knob[knob], value)) != 0) {
    return -1;
  }
  if (knob == H35K_MODFACTORY1_DELAY_1_IN || knob == H35K_MODFACTORY1_DELAY_2_IN) {
    const unsigned loop =
        knob == H35K_MODFACTORY1_DELAY_1_IN ? H35K_MODFACTORY1_LOOP_1 : H35K_MODFACTORY1_LOOP_2;
    if (modfactory1_knob_value(self, loop) != 0 &&
        h35k_cosim_nrpn(self->base.cosim, (int)modfactory1_knob_nrpn(loop), 1) != 0) {
      return -1;
    }
  }
  return modfactory1_knob_value(self, knob) == value ? h35k_firmware_refresh_mdac(&self->base) : -1;
}

static int modfactory1_words(void *instance, int16_t *words) {
  modfactory1_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  unsigned n = 0;
  for (int d = 0; d < H35K_MODFACTORY1_DESTS; d++) {
    words[n++] = modfactory1_dsp_word(self, 1, 0x30 + d);
  }
  for (int i = 0; i < 8; i++) {
    words[n++] = modfactory1_dsp_word(self, 1, 0x50 + i);
  }
  for (int k = 0; k < 2; k++) {
    words[n++] = modfactory1_dsp_word(self, 1, 0x58 + k);
    words[n++] = modfactory1_dsp_word(self, 1, 0x5A + k);
    words[n++] = modfactory1_dsp_word(self, 1, 0x88 + k);
    words[n++] = modfactory1_dsp_word(self, 2, 0x4D + k);
    words[n++] = modfactory1_dsp_word(self, 2, 0x5C + 2 * k);
    words[n++] = modfactory1_dsp_word(self, 2, 0x5D + 2 * k);
    words[n++] = modfactory1_dsp_word(self, 2, 0x68 + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 2, 0x69 + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 2, 0x6A + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 2, 0x6B + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 3, 0x60 + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 3, 0x61 + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 3, 0x62 + 4 * k);
    words[n++] = (int16_t)(modfactory1_dsp_word(self, 3, 0x63 + 4 * k) - (k != 0 ? 0x19 : 0x15));
    words[n++] = modfactory1_dsp_word(self, 3, 0x70 + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 3, 0x71 + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 3, 0x72 + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 3, 0x73 + 4 * k);
    words[n++] = modfactory1_dsp_word(self, 3, 0x78 + k);
    words[n++] = modfactory1_dsp_word(self, 3, 0x7A + 3 * k);
  }
  words[n++] = self->base.dry[0];
  words[n++] = self->base.wet[0];
  words[n++] = self->base.dry[1];
  words[n] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned modfactory1_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(122);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_122[i];
  }
  return count;
}

/* A program is replayed from a fresh power-up, so its own analog Levels and
 * modulation stay out of the record. */
static int modfactory1_load_program(void *instance, int program, int32_t *values) {
  modfactory1_firmware *self = instance;
  int16_t zero = 0;
  int16_t out[2];
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_cosim_run(self->base.cosim, &zero, &zero, &out[0], &out[1], 1) != 0) {
    return -1;
  }
  (void)modfactory1_defaults(self, values);
  return modfactory1_boot(self);
}

static int modfactory1_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                             int16_t *out_right) {
  modfactory1_firmware *self = instance;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void modfactory1_close(void *instance) {
  modfactory1_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_modfactory1 = {
    .effect = &h35k_effect_modfactory1,
    .open = modfactory1_open,
    .restart = modfactory1_restart,
    .defaults = modfactory1_defaults,
    .factory = modfactory1_factory,
    .load_program = modfactory1_load_program,
    .set_knob = modfactory1_set_knob,
    .words = modfactory1_words,
    .frame = modfactory1_frame,
    .close = modfactory1_close,
};
