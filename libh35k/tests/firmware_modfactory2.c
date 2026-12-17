/* mod factory|two as the firmware runs it, at BIO phase 101: there DSP1's two
 * A/D reads fall on their own channels and every port access of the three
 * programs lies inside one frame. Every run powers up on 123 and rests on a
 * frame where all three programs start their four-frame loop. Knob turns go
 * through the OS's own NRPN path with atomic parameter delivery.
 *
 * The page sends a Delay In patch even while that delay loops, and a Highcut
 * edit without the cut-mod word the new cutoff implies; the adapter repeats
 * the Loop or Cut Mod edit after them, as the page does when those knobs are
 * turned. The audio starts from a clean rest: noise, envelope, detuners, LFO,
 * knob clock and the delay memory at their power-up values.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_modfactory2.h"

#include <stdio.h>
#include <stdlib.h>

#define MODFACTORY2_BOOT_FRAMES (44100 * 5)
#define MODFACTORY2_REST_FRAMES 5000
#define MODFACTORY2_BIO_PHASE 101

typedef struct {
  h35k_firmware_base base;
} modfactory2_firmware;

static int16_t modfactory2_dsp_word(const modfactory2_firmware *self, int dsp, int address) {
  return (int16_t)h35k_cosim_dsp_data(self->base.cosim, dsp, address);
}

/* Each knob's NRPN word past the 28 patch words, in effect order. The page
 * keeps no unclamped Mod Knob word; the delays' clamped copies hold the delay
 * with its BPM share added, so the unclamped words are read instead. */
static const uint16_t k_address[H35K_MODFACTORY2_KNOBS - H35K_MODFACTORY2_DESTS] = {
    0x70ECu, 0x7046u, 0x7048u, 0x704Cu, 0x704Eu, 0x7050u, 0x7052u, 0x7054u, 0x7056u,
    0x7058u, 0x705Au, 0x705Cu, 0x705Eu, 0x7060u, 0x7062u, 0x7064u, 0x7066u, 0x7068u,
    0x706Au, 0x706Cu, 0x706Eu, 0x7070u, 0x7072u, 0x7074u, 0x7078u, 0x707Cu, 0x707Eu,
    0x7080u, 0x7082u, 0x7084u, 0x7088u, 0x708Au, 0x708Cu, 0x708Eu, 0x7090u, 0x7092u,
    0x7094u, 0x7096u, 0x709Au, 0x709Cu, 0x709Eu, 0x70A0u, 0x70A2u, 0x70A6u, 0x70AAu,
    0x70AEu, 0x70B2u, 0x70B6u, 0x70BAu, 0x70BEu, 0x70C2u, 0x70C6u};

static uint16_t modfactory2_knob_address(unsigned knob) {
  return knob < H35K_MODFACTORY2_DESTS ? (uint16_t)(0x700Au + 2u * knob)
                                       : k_address[knob - H35K_MODFACTORY2_DESTS];
}

static unsigned modfactory2_knob_nrpn(unsigned knob) {
  return knob < H35K_MODFACTORY2_DESTS       ? knob
         : knob <= H35K_MODFACTORY2_SPLICE_2 ? knob + 2u
                                             : knob + 4u;
}

static int modfactory2_knob_value(const modfactory2_firmware *self, unsigned knob) {
  return h35k_firmware_read_s16(self->base.cosim, modfactory2_knob_address(knob));
}

static int modfactory2_set_knob(void *instance, unsigned knob, int value);

static void modfactory2_lfo_hook(void *user, int dsp, uint16_t pc, int64_t tick) {
  modfactory2_firmware *self = user;
  (void)tick;
  if (dsp == 3 && pc == 0x0A41u && modfactory2_dsp_word(self, 3, 0x78) > 0x3F) {
    h35k_cosim_set_dsp_data(self->base.cosim, 3, 0x78, 0x3F);
  }
}

static void modfactory2_zero_words(h35k_cosim *c, int dsp, int from, int to) {
  for (int a = from; a <= to; a++) {
    h35k_cosim_set_dsp_data(c, dsp, a, 0u);
  }
}

static uint16_t modfactory2_abs_word(int16_t v) {
  return v == -0x8000 ? 0x7FFFu : (uint16_t)(v < 0 ? -v : v);
}

static void modfactory2_clean_rest(modfactory2_firmware *self) {
  h35k_cosim *c = self->base.cosim;
  modfactory2_zero_words(c, 1, 0x02, 0x11);
  modfactory2_zero_words(c, 1, 0x15, 0x16);
  modfactory2_zero_words(c, 1, 0x27, 0x28);
  h35k_cosim_set_dsp_data(c, 1, 0x12, 0x000Du);
  h35k_cosim_set_dsp_data(c, 1, 0x29, 0x0011u);
  modfactory2_zero_words(c, 2, 0x05, 0x05);
  modfactory2_zero_words(c, 2, 0x09, 0x24);
  modfactory2_zero_words(c, 2, 0x80, 0x87);
  modfactory2_zero_words(c, 2, 0x8C, 0x8D);
  h35k_cosim_set_dsp_data(c, 2, 0x07, modfactory2_abs_word(modfactory2_dsp_word(self, 2, 0x5B)));
  h35k_cosim_set_dsp_data(c, 2, 0x08, modfactory2_abs_word(modfactory2_dsp_word(self, 2, 0x5F)));
  modfactory2_zero_words(c, 3, 0x04, 0x06);
  modfactory2_zero_words(c, 3, 0x0A, 0x28);
  modfactory2_zero_words(c, 3, 0x2A, 0x2B);
  modfactory2_zero_words(c, 3, 0x78, 0x79);
  modfactory2_zero_words(c, 3, 0x7C, 0x7E);
  modfactory2_zero_words(c, 3, 0x80, 0x89);
  h35k_cosim_set_dsp_data(c, 3, 0x77, 0x7FFFu);
  h35k_cosim_set_mailbox(c, 2, 0u);
  h35k_cosim_delay_fill(c, 0u);
}

static int modfactory2_boot(modfactory2_firmware *self) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  config.bio_phase = MODFACTORY2_BIO_PHASE;
  config.boot_program = 123;
  h35k_cosim_destroy(self->base.cosim);
  self->base.cosim = h35k_cosim_create(&config);
  self->base.mdac_scanned = 0;
  if (self->base.cosim == NULL || h35k_cosim_boot(self->base.cosim, MODFACTORY2_BOOT_FRAMES) != 0) {
    return -1;
  }
  int16_t zero = 0;
  int16_t out[2];
  for (int i = 0;
       i < MODFACTORY2_REST_FRAMES || h35k_cosim_sample_index(self->base.cosim) % 4u != 2u; i++) {
    if (h35k_cosim_run(self->base.cosim, &zero, &zero, &out[0], &out[1], 1) != 0) {
      return -1;
    }
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  /* NRPN reaches only even words of a window above 8191, so a default odd one
   * is turned to the value the script can return to. */
  for (unsigned knob = 0; knob < H35K_MODFACTORY2_KNOBS; knob++) {
    const h35k_knob *record = &h35k_effect_modfactory2.knob[knob];
    const int value = modfactory2_knob_value(self, knob);
    const int snapped = h35k_knob_snap(record, h35k_knob_clamp(record, value));
    if (snapped != value && modfactory2_set_knob(self, knob, snapped) != 0) {
      return -1;
    }
  }
  if (h35k_cosim_dsp_program(self->base.cosim, 3, 0x09CB) != 0x6678u) {
    fprintf(stderr, "modfactory2: unexpected DSP3 LFO lower-bound test\n");
    return -1;
  }
  h35k_cosim_set_dsp_program(self->base.cosim, 3, 0x09CB, 0x6578u);
  h35k_cosim_set_dsp_hook(self->base.cosim, modfactory2_lfo_hook, self);
  modfactory2_clean_rest(self);
  return h35k_firmware_refresh_mdac(&self->base);
}

/* cppcheck-suppress constParameterCallback */
static int modfactory2_defaults(void *instance, int32_t *values) {
  const modfactory2_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_MODFACTORY2_KNOBS; knob++) {
    const h35k_knob *record = &h35k_effect_modfactory2.knob[knob];
    values[knob] =
        h35k_knob_snap(record, h35k_knob_clamp(record, modfactory2_knob_value(self, knob)));
  }
  return 0;
}

static int modfactory2_restart(void *instance) { return modfactory2_boot(instance); }

static void *modfactory2_open(void) {
  modfactory2_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (modfactory2_boot(self) != 0) {
    fprintf(stderr, "modfactory2: the firmware did not reach program 123's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int modfactory2_resend(modfactory2_firmware *self, unsigned knob) {
  return h35k_cosim_nrpn(self->base.cosim, (int)modfactory2_knob_nrpn(knob),
                         h35k_firmware_nrpn_data(&h35k_effect_modfactory2.knob[knob],
                                                 modfactory2_knob_value(self, knob)));
}

static int modfactory2_set_knob(void *instance, unsigned knob, int value) {
  modfactory2_firmware *self = instance;
  if (h35k_cosim_nrpn(self->base.cosim, (int)modfactory2_knob_nrpn(knob),
                      h35k_firmware_nrpn_data(&h35k_effect_modfactory2.knob[knob], value)) != 0) {
    return -1;
  }
  if ((knob == H35K_MODFACTORY2_DELAY_1_IN || knob == H35K_MODFACTORY2_DELAY_2_IN) &&
      modfactory2_knob_value(self, knob == H35K_MODFACTORY2_DELAY_1_IN
                                       ? H35K_MODFACTORY2_LOOP_1
                                       : H35K_MODFACTORY2_LOOP_2) != 0 &&
      modfactory2_resend(self, knob == H35K_MODFACTORY2_DELAY_1_IN
                                   ? H35K_MODFACTORY2_LOOP_1
                                   : H35K_MODFACTORY2_LOOP_2) != 0) {
    return -1;
  }
  if ((knob == H35K_MODFACTORY2_HIGHCUT_1 || knob == H35K_MODFACTORY2_HIGHCUT_2) &&
      modfactory2_resend(self, knob == H35K_MODFACTORY2_HIGHCUT_1
                                   ? H35K_MODFACTORY2_CUT_MOD_1
                                   : H35K_MODFACTORY2_CUT_MOD_2) != 0) {
    return -1;
  }
  return modfactory2_knob_value(self, knob) == value ? h35k_firmware_refresh_mdac(&self->base) : -1;
}

static int modfactory2_words(void *instance, int16_t *words) {
  modfactory2_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  unsigned n = 0;
  for (int d = 0; d < H35K_MODFACTORY2_DESTS; d++) {
    words[n++] = modfactory2_dsp_word(self, 1, 0x2C + d);
  }
  words[n++] = modfactory2_dsp_word(self, 2, 0x48);
  words[n++] = modfactory2_dsp_word(self, 2, 0x49);
  for (int a = 0x4C; a <= 0x57; a++) {
    words[n++] = modfactory2_dsp_word(self, 1, a);
  }
  for (int a = 0x58; a <= 0x5F; a++) {
    words[n++] = modfactory2_dsp_word(self, 2, a);
  }
  for (int a = 0x60; a <= 0x6B; a++) {
    words[n++] = modfactory2_dsp_word(self, 3, a);
  }
  for (int a = 0x6C; a <= 0x6F; a++) {
    words[n++] = modfactory2_dsp_word(self, 2, a);
  }
  for (int a = 0x70; a <= 0x74; a++) {
    words[n++] = modfactory2_dsp_word(self, 3, a);
  }
  words[n++] = modfactory2_dsp_word(self, 1, 0x8A);
  words[n++] = modfactory2_dsp_word(self, 1, 0x8B);
  words[n++] = self->base.dry[0];
  words[n++] = self->base.wet[0];
  words[n++] = self->base.dry[1];
  words[n] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned modfactory2_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(123);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_123[i];
  }
  return count;
}

static int modfactory2_load_program(void *instance, int program, int32_t *values) {
  modfactory2_firmware *self = instance;
  int16_t zero = 0;
  int16_t out[2];
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_cosim_run(self->base.cosim, &zero, &zero, &out[0], &out[1], 1) != 0) {
    return -1;
  }
  (void)modfactory2_defaults(self, values);
  return modfactory2_boot(self);
}

static int modfactory2_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                             int16_t *out_right) {
  modfactory2_firmware *self = instance;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void modfactory2_close(void *instance) {
  modfactory2_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_modfactory2 = {
    .effect = &h35k_effect_modfactory2,
    .open = modfactory2_open,
    .restart = modfactory2_restart,
    .defaults = modfactory2_defaults,
    .factory = modfactory2_factory,
    .load_program = modfactory2_load_program,
    .set_knob = modfactory2_set_knob,
    .words = modfactory2_words,
    .frame = modfactory2_frame,
    .close = modfactory2_close,
};
