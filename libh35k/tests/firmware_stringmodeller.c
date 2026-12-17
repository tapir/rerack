/* String Modeller as the firmware runs it: program change 118 loads the $761x
 * DSP set, and every knob turn goes through the OS's own NRPN path and the page
 * conversions. Parameter writes land atomically between audio frames once the
 * effect is at rest.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_panel.h"
#include "h35k_stringmodeller.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STRINGMODELLER_BOOT_FRAMES (44100 * 30)
#define STRINGMODELLER_SETTLE_FRAMES (44100 * 5)
#define STRINGMODELLER_REST_MAX 200000
#define STRINGMODELLER_BIO_PHASE 90
#define STRINGMODELLER_DSP_WORDS 58u

typedef struct {
  h35k_firmware_base base;
  size_t words_scanned;
  int16_t sent[0x90];
} stringmodeller_firmware;

static const uint8_t k_word_address[STRINGMODELLER_DSP_WORDS] = {
    0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x07u, 0x09u, 0x0Au, 0x0Bu, 0x0Du, 0x0Eu, 0x0Fu,
    0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x16u, 0x17u, 0x18u, 0x19u, 0x1Au, 0x1Bu, 0x1Cu,
    0x1Du, 0x1Fu, 0x20u, 0x21u, 0x22u, 0x23u, 0x24u, 0x25u, 0x26u, 0x28u, 0x29u, 0x2Au,
    0x2Bu, 0x2Cu, 0x2Du, 0x2Eu, 0x2Fu, 0x31u, 0x32u, 0x33u, 0x34u, 0x35u, 0x36u, 0x37u,
    0x38u, 0x3Au, 0x3Bu, 0x3Cu, 0x3Du, 0x3Eu, 0x3Fu, 0x40u, 0x41u, 0x43u,
};

static const uint16_t k_address[H35K_STRINGMODELLER_KNOBS] = {
    0x7096u, 0x7000u, 0x701Eu, 0x709Eu, 0x705Au, 0x70CAu, 0x70A2u, 0x709Au, 0x70A6u, 0x70AAu,
    0x703Cu, 0x70AEu, 0x70B2u, 0x70B6u, 0x70BAu, 0x70CCu, 0x70D0u, 0x70CEu, 0x70BEu, 0x700Au,
    0x7064u, 0x7082u, 0x7046u, 0x7014u, 0x706Eu, 0x708Cu, 0x7050u, 0x7028u, 0x70D2u, 0x70D6u,
    0x70DAu, 0x70DEu, 0x70E2u, 0x70E6u, 0x70D4u, 0x70D8u, 0x70DCu, 0x70E0u, 0x70E4u, 0x70E8u};

static const unsigned char k_nrpn[H35K_STRINGMODELLER_KNOBS] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 19, 20,
    21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40};

static void stringmodeller_refresh_sent(stringmodeller_firmware *self) {
  const size_t count = h35k_cosim_host_word_count(self->base.cosim);
  for (size_t i = self->words_scanned; i < count; i++) {
    int64_t frame = 0;
    uint16_t index = 0;
    uint16_t value = 0;
    if (h35k_cosim_host_word(self->base.cosim, i, &frame, &index, &value) == 0 &&
        (index & 0xFFu) < 0x90u) {
      self->sent[index & 0xFFu] = (int16_t)value;
    }
  }
  self->words_scanned = count;
}

static void stringmodeller_forget_sent(stringmodeller_firmware *self) {
  h35k_cosim_clear_host_words(self->base.cosim);
  self->words_scanned = 0;
  memset(self->sent, 0, sizeof self->sent);
}

static int stringmodeller_knob_value(const stringmodeller_firmware *self, unsigned knob) {
  return (int16_t)h35k_firmware_read_word(self->base.cosim, k_address[knob]);
}

/* cppcheck-suppress constParameterCallback */
static int stringmodeller_defaults(void *instance, int32_t *values) {
  const stringmodeller_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_STRINGMODELLER_KNOBS; knob++) {
    values[knob] = stringmodeller_knob_value(self, knob);
  }
  return 0;
}

static int stringmodeller_boot(stringmodeller_firmware *self) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  config.bio_phase = STRINGMODELLER_BIO_PHASE;
  h35k_cosim_destroy(self->base.cosim);
  self->base.cosim = h35k_cosim_create(&config);
  self->base.mdac_scanned = 0;
  if (self->base.cosim == NULL ||
      h35k_cosim_boot(self->base.cosim, STRINGMODELLER_BOOT_FRAMES) != 0 ||
      (stringmodeller_forget_sent(self), h35k_cosim_load_program(self->base.cosim, 118) < 0) ||
      h35k_firmware_run_to_rest(self->base.cosim, STRINGMODELLER_REST_MAX, 0x0836u, 0x0831u,
                                0x0830u) != 0) {
    return -1;
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  return h35k_firmware_refresh_mdac(&self->base);
}

static int stringmodeller_restart(void *instance) {
  stringmodeller_firmware *self = instance;
  h35k_cosim_set_atomic_host(self->base.cosim, 0);
  stringmodeller_forget_sent(self);
  if (h35k_cosim_load_program(self->base.cosim, 118) < 0 ||
      h35k_firmware_settle(self->base.cosim, STRINGMODELLER_SETTLE_FRAMES) != 0) {
    return -1;
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  return h35k_firmware_refresh_mdac(&self->base);
}

static void *stringmodeller_open(void) {
  stringmodeller_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (stringmodeller_boot(self) != 0) {
    fprintf(stderr, "stringmodeller: the firmware did not reach program 118's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static const char *stringmodeller_panel_label(unsigned knob) {
  switch (knob) {
  case H35K_STRINGMODELLER_PITCH:
    return "pitch";
  case H35K_STRINGMODELLER_OFFSET:
    return "offset";
  case H35K_STRINGMODELLER_NOISE_FREQUENCY:
    return "fil freq";
  default:
    return NULL;
  }
}

static int stringmodeller_set_knob(void *instance, unsigned knob, int value) {
  stringmodeller_firmware *self = instance;
  const int step = h35k_effect_stringmodeller.knob[knob].step > 1
                       ? h35k_effect_stringmodeller.knob[knob].step
                       : 1;

  if (value % step != 0) {
    const char *label = stringmodeller_panel_label(knob);
    if (label == NULL ||
        h35k_panel_enter_hundredths(self->base.cosim, label, "return", value) != 0) {
      return -1;
    }
  } else if (h35k_cosim_nrpn(self->base.cosim, (int)k_nrpn[knob], value / step) != 0) {
    return -1;
  }
  return stringmodeller_knob_value(self, knob) == value ? h35k_firmware_refresh_mdac(&self->base)
                                                        : -1;
}

static int stringmodeller_words(void *instance, int16_t *words) {
  stringmodeller_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  stringmodeller_refresh_sent(self);
  for (unsigned i = 0; i < STRINGMODELLER_DSP_WORDS; i++) {
    words[i] = self->sent[k_word_address[i]];
  }
  words[STRINGMODELLER_DSP_WORDS] = self->base.dry[0];
  words[STRINGMODELLER_DSP_WORDS + 1u] = self->base.wet[0];
  words[STRINGMODELLER_DSP_WORDS + 2u] = self->base.dry[1];
  words[STRINGMODELLER_DSP_WORDS + 3u] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned stringmodeller_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(118);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_118[i];
  }
  return count;
}

static int stringmodeller_load_program(void *instance, int program, int32_t *values) {
  stringmodeller_firmware *self = instance;
  h35k_cosim_set_atomic_host(self->base.cosim, 0);
  if (h35k_cosim_load_program(self->base.cosim, program) < 0 ||
      h35k_firmware_settle(self->base.cosim, STRINGMODELLER_SETTLE_FRAMES) != 0) {
    return -1;
  }
  (void)stringmodeller_defaults(self, values);
  return stringmodeller_restart(self);
}

static int stringmodeller_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                                int16_t *out_right) {
  stringmodeller_firmware *self = instance;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void stringmodeller_close(void *instance) {
  stringmodeller_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_stringmodeller = {
    .effect = &h35k_effect_stringmodeller,
    .open = stringmodeller_open,
    .restart = stringmodeller_restart,
    .defaults = stringmodeller_defaults,
    .factory = stringmodeller_factory,
    .load_program = stringmodeller_load_program,
    .set_knob = stringmodeller_set_knob,
    .words = stringmodeller_words,
    .frame = stringmodeller_frame,
    .close = stringmodeller_close,
};
