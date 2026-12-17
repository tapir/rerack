/* Phaser as the firmware runs it: program change 119 loads the $771x DSP set,
 * and every knob turn goes through the OS's own NRPN path and the page
 * conversions, or through the panel for a value NRPN cannot carry. Parameter
 * writes land atomically between audio frames once the effect is at rest.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_panel.h"
#include "h35k_phaser.h"

#include <stdio.h>
#include <stdlib.h>

#define PHASER_BOOT_FRAMES (44100 * 30)
#define PHASER_SETTLE_FRAMES (44100 * 5)
#define PHASER_BIO_PHASE 90
#define PHASER_DSP_WORDS 21u

typedef struct {
  h35k_firmware_base base;
} phaser_firmware;

static const struct {
  uint8_t dsp;
  uint8_t addr;
} k_dsp_words[PHASER_DSP_WORDS] = {
    {1u, 0x1Eu}, {1u, 0x1Fu}, {1u, 0x5Bu}, {1u, 0x28u}, {1u, 0x2Bu}, {1u, 0x2Eu}, {1u, 0x2Fu},
    {1u, 0x31u}, {3u, 0x23u}, {1u, 0x30u}, {1u, 0x32u}, {1u, 0x33u}, {1u, 0x6Eu}, {1u, 0x6Fu},
    {1u, 0x70u}, {1u, 0x71u}, {1u, 0x72u}, {1u, 0x73u}, {1u, 0x7Eu}, {1u, 0x2Du}, {1u, 0x2Cu},
};

static const uint16_t k_address[H35K_PHASER_KNOBS] = {
    0x7018u, 0x7020u, 0x7028u, 0x7030u, 0x7038u, 0x7040u, 0x70A0u, 0x7098u,
    0x7060u, 0x7068u, 0x7070u, 0x7078u, 0x7080u, 0x7088u, 0x7050u, 0x7058u};

static const unsigned char k_nrpn[H35K_PHASER_KNOBS] = {0, 1, 2,  3,  4,  5,  6,  7,
                                                        8, 9, 10, 11, 12, 13, 15, 16};

static void phaser_zero_lfo_and_enter_atomic(phaser_firmware *self) {
  h35k_cosim_set_dsp_data(self->base.cosim, 3, 0x14, 0u);
  h35k_cosim_set_dsp_data(self->base.cosim, 3, 0x15, 0u);
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
}

static int phaser_knob_value(const phaser_firmware *self, unsigned knob) {
  return (int16_t)h35k_firmware_read_word(self->base.cosim, k_address[knob]);
}

/* cppcheck-suppress constParameterCallback */
static int phaser_defaults(void *instance, int32_t *values) {
  const phaser_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_PHASER_KNOBS; knob++) {
    values[knob] = phaser_knob_value(self, knob);
  }
  return 0;
}

static int phaser_boot(phaser_firmware *self) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  config.bio_phase = PHASER_BIO_PHASE;
  h35k_cosim_destroy(self->base.cosim);
  self->base.cosim = h35k_cosim_create(&config);
  self->base.mdac_scanned = 0;
  if (self->base.cosim == NULL || h35k_cosim_boot(self->base.cosim, PHASER_BOOT_FRAMES) != 0 ||
      h35k_cosim_load_program(self->base.cosim, 119) < 0 ||
      h35k_firmware_settle(self->base.cosim, PHASER_SETTLE_FRAMES) != 0) {
    return -1;
  }
  phaser_zero_lfo_and_enter_atomic(self);
  return h35k_firmware_refresh_mdac(&self->base);
}

static int phaser_restart(void *instance) {
  phaser_firmware *self = instance;
  h35k_cosim_set_atomic_host(self->base.cosim, 0);
  if (h35k_cosim_load_program(self->base.cosim, 119) < 0 ||
      h35k_firmware_settle(self->base.cosim, PHASER_SETTLE_FRAMES) != 0) {
    return -1;
  }
  phaser_zero_lfo_and_enter_atomic(self);
  return h35k_firmware_refresh_mdac(&self->base);
}

static void *phaser_open(void) {
  phaser_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (phaser_boot(self) != 0) {
    fprintf(stderr, "phaser: the firmware did not reach program 119's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static const char *phaser_panel_label(unsigned knob, int *expert) {
  *expert = 1;
  switch (knob) {
  case H35K_PHASER_SWEEP_RATE:
    *expert = 0;
    return "swp rate";
  case H35K_PHASER_ADSR_ATTACK:
    return "attack";
  case H35K_PHASER_ADSR_DECAY:
    return "decay";
  case H35K_PHASER_ADSR_RELEASE:
    return "release";
  default:
    return NULL;
  }
}

static int phaser_panel_set(phaser_firmware *self, unsigned knob, int value) {
  int expert = 0;
  const char *label = phaser_panel_label(knob, &expert);
  return label != NULL ? h35k_panel_enter_hundredths(self->base.cosim, label,
                                                     expert ? "expert" : "return", value)
                       : -1;
}

static int phaser_nrpn_value(unsigned knob, int value) {
  int expert = 0;
  if (knob == H35K_PHASER_ENV_CHANNEL || knob == H35K_PHASER_ENV_EXPONENTIAL) {
    return 1 - value;
  }
  return phaser_panel_label(knob, &expert) != NULL ? value / 2 : value;
}

static int phaser_set_knob(void *instance, unsigned knob, int value) {
  phaser_firmware *self = instance;
  int expert = 0;

  if (phaser_panel_label(knob, &expert) != NULL && (value & 1) != 0) {
    if (phaser_panel_set(self, knob, value) != 0) {
      return -1;
    }
  } else if (h35k_cosim_nrpn(self->base.cosim, (int)k_nrpn[knob], phaser_nrpn_value(knob, value)) !=
             0) {
    return -1;
  }
  return phaser_knob_value(self, knob) == value ? h35k_firmware_refresh_mdac(&self->base) : -1;
}

static int phaser_words(void *instance, int16_t *words) {
  phaser_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  for (unsigned i = 0; i < PHASER_DSP_WORDS; i++) {
    words[i] =
        (int16_t)h35k_cosim_dsp_data(self->base.cosim, k_dsp_words[i].dsp, k_dsp_words[i].addr);
  }
  words[PHASER_DSP_WORDS] = self->base.dry[0];
  words[PHASER_DSP_WORDS + 1u] = self->base.wet[0];
  words[PHASER_DSP_WORDS + 2u] = self->base.dry[1];
  words[PHASER_DSP_WORDS + 3u] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned phaser_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(119);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_119[i];
  }
  return count;
}

static int phaser_load_program(void *instance, int program, int32_t *values) {
  phaser_firmware *self = instance;
  h35k_cosim_set_atomic_host(self->base.cosim, 0);
  if (h35k_cosim_load_program(self->base.cosim, program) < 0 ||
      h35k_firmware_settle(self->base.cosim, PHASER_SETTLE_FRAMES) != 0 ||
      h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  (void)phaser_defaults(self, values);
  for (unsigned knob = 0; knob < H35K_PHASER_KNOBS; knob++) {
    if (values[knob] > h35k_knob_top(&h35k_effect_phaser.knob[knob])) {
      phaser_zero_lfo_and_enter_atomic(self);
      return 0;
    }
  }
  return phaser_restart(self);
}

static int phaser_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                        int16_t *out_right) {
  phaser_firmware *self = instance;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void phaser_close(void *instance) {
  phaser_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_phaser = {
    .effect = &h35k_effect_phaser,
    .open = phaser_open,
    .restart = phaser_restart,
    .defaults = phaser_defaults,
    .factory = phaser_factory,
    .load_program = phaser_load_program,
    .set_knob = phaser_set_knob,
    .words = phaser_words,
    .frame = phaser_frame,
    .close = phaser_close,
};
