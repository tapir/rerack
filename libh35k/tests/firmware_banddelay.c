/* Band Delay as the firmware runs it: program change 117 loads the $751x DSP
 * set, and every knob turn goes through the OS's own NRPN path and the page
 * conversions, or through the panel for a value NRPN cannot carry. Parameter
 * writes land atomically between audio frames once the effect is at rest.
 */
#include "h35k_banddelay.h"
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_panel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BANDDELAY_BOOT_FRAMES (44100 * 30)
#define BANDDELAY_SETTLE_FRAMES (44100 * 5)
#define BANDDELAY_REST_MAX 200000
#define BANDDELAY_BIO_PHASE 90
#define BANDDELAY_DSP_WORDS 42u

typedef struct {
  h35k_firmware_base base;
} banddelay_firmware;

static const uint8_t k_dsp_addr[BANDDELAY_DSP_WORDS] = {
    0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x07u, 0x08u, 0x09u, 0x0Au, 0x0Bu, 0x0Du,
    0x0Eu, 0x0Fu, 0x10u, 0x11u, 0x13u, 0x14u, 0x15u, 0x16u, 0x17u, 0x19u, 0x1Au,
    0x1Bu, 0x1Cu, 0x1Du, 0x1Fu, 0x20u, 0x21u, 0x22u, 0x23u, 0x25u, 0x26u, 0x27u,
    0x28u, 0x29u, 0x2Bu, 0x2Cu, 0x2Du, 0x2Eu, 0x2Fu, 0x31u, 0x32u,
};

static const uint16_t k_address[H35K_BANDDELAY_KNOBS] = {
    0x7008u, 0x7012u, 0x7026u, 0x7000u, 0x701Cu, 0x705Eu, 0x7060u, 0x7062u, 0x7064u, 0x7066u,
    0x7068u, 0x706Au, 0x706Cu, 0x706Eu, 0x7070u, 0x7072u, 0x7074u, 0x7076u, 0x7078u, 0x707Au,
    0x707Cu, 0x707Eu, 0x7080u, 0x7082u, 0x7084u, 0x7086u, 0x7088u, 0x708Au, 0x708Cu, 0x708Eu,
    0x7090u, 0x7092u, 0x7094u, 0x7096u, 0x7098u, 0x709Au, 0x709Cu, 0x709Eu, 0x70A0u, 0x70A2u,
    0x70A4u, 0x70A6u, 0x70A8u, 0x70AAu, 0x70ACu, 0x70AEu, 0x70B0u, 0x70B2u, 0x70B4u, 0x70B6u,
    0x70B8u, 0x70BAu, 0x70BCu, 0x7040u, 0x7030u, 0x7038u};

static const unsigned char k_nrpn[H35K_BANDDELAY_KNOBS] = {
    0,  1,  2,  3,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
    23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41,
    42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59};

static int banddelay_knob_value(const banddelay_firmware *self, unsigned knob) {
  return (int16_t)h35k_firmware_read_word(self->base.cosim, k_address[knob]);
}

/* cppcheck-suppress constParameterCallback */
static int banddelay_defaults(void *instance, int32_t *values) {
  const banddelay_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_BANDDELAY_KNOBS; knob++) {
    values[knob] = banddelay_knob_value(self, knob);
  }
  return 0;
}

static int banddelay_boot(banddelay_firmware *self) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  config.bio_phase = BANDDELAY_BIO_PHASE;
  h35k_cosim_destroy(self->base.cosim);
  self->base.cosim = h35k_cosim_create(&config);
  self->base.mdac_scanned = 0;
  if (self->base.cosim == NULL || h35k_cosim_boot(self->base.cosim, BANDDELAY_BOOT_FRAMES) != 0 ||
      h35k_cosim_load_program(self->base.cosim, 117) < 0 ||
      h35k_firmware_run_to_rest(self->base.cosim, BANDDELAY_REST_MAX, 0x082Fu, 0x0831u, 0x0831u) !=
          0 ||
      h35k_firmware_settle(self->base.cosim, BANDDELAY_SETTLE_FRAMES) != 0) {
    return -1;
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  return h35k_firmware_refresh_mdac(&self->base);
}

static int banddelay_restart(void *instance) {
  banddelay_firmware *self = instance;
  h35k_cosim_set_atomic_host(self->base.cosim, 0);
  if (h35k_cosim_load_program(self->base.cosim, 117) < 0 ||
      h35k_firmware_run_to_rest(self->base.cosim, BANDDELAY_REST_MAX, 0x082Fu, 0x0831u, 0x0831u) !=
          0 ||
      h35k_firmware_settle(self->base.cosim, BANDDELAY_SETTLE_FRAMES) != 0) {
    return -1;
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  return h35k_firmware_refresh_mdac(&self->base);
}

static void *banddelay_open(void) {
  banddelay_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (banddelay_boot(self) != 0) {
    fprintf(stderr, "banddelay: the firmware did not reach program 117's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int banddelay_set_knob(void *instance, unsigned knob, int value) {
  banddelay_firmware *self = instance;
  const int step =
      h35k_effect_banddelay.knob[knob].step > 1 ? h35k_effect_banddelay.knob[knob].step : 1;

  if (value % step != 0) {
    if (knob != H35K_BANDDELAY_Q_FACTOR ||
        h35k_panel_enter_hundredths(self->base.cosim, "q factor", "return", value) != 0) {
      return -1;
    }
  } else if (h35k_cosim_nrpn(self->base.cosim, (int)k_nrpn[knob], value / step) != 0) {
    return -1;
  }
  return banddelay_knob_value(self, knob) == value ? h35k_firmware_refresh_mdac(&self->base) : -1;
}

static int banddelay_words(void *instance, int16_t *words) {
  banddelay_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  for (unsigned i = 0; i < BANDDELAY_DSP_WORDS; i++) {
    words[i] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 1, k_dsp_addr[i]);
  }
  words[BANDDELAY_DSP_WORDS] = self->base.dry[0];
  words[BANDDELAY_DSP_WORDS + 1u] = self->base.wet[0];
  words[BANDDELAY_DSP_WORDS + 2u] = self->base.dry[1];
  words[BANDDELAY_DSP_WORDS + 3u] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned banddelay_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(117);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_117[i];
  }
  return count;
}

static int banddelay_load_program(void *instance, int program, int32_t *values) {
  banddelay_firmware *self = instance;
  h35k_cosim_set_atomic_host(self->base.cosim, 0);
  if (h35k_cosim_load_program(self->base.cosim, program) < 0 ||
      h35k_firmware_settle(self->base.cosim, BANDDELAY_SETTLE_FRAMES) != 0) {
    return -1;
  }
  (void)banddelay_defaults(self, values);
  for (unsigned knob = 0; knob < H35K_BANDDELAY_KNOBS; knob++) {
    values[knob] = h35k_knob_clamp(&h35k_effect_banddelay.knob[knob], (int)values[knob]);
  }
  return banddelay_restart(self);
}

static int banddelay_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                           int16_t *out_right) {
  banddelay_firmware *self = instance;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void banddelay_close(void *instance) {
  banddelay_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_banddelay = {
    .effect = &h35k_effect_banddelay,
    .open = banddelay_open,
    .restart = banddelay_restart,
    .defaults = banddelay_defaults,
    .factory = banddelay_factory,
    .load_program = banddelay_load_program,
    .set_knob = banddelay_set_knob,
    .words = banddelay_words,
    .frame = banddelay_frame,
    .close = banddelay_close,
};
