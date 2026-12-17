/* Dense Room as the firmware runs it: program change 114 loads the $721x DSP
 * set, and every knob turn goes through the OS's own NRPN path and the page
 * conversions. Parameter writes land atomically between audio frames once the
 * effect is at rest.
 */
#include "h35k_cosim.h"
#include "h35k_denseroom.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DENSEROOM_BOOT_FRAMES (44100 * 30)
#define DENSEROOM_SETTLE_FRAMES (44100 * 5)
#define DENSEROOM_REST_MAX 200000
#define DENSEROOM_BIO_PHASE 90
#define DENSEROOM_DSP_WORDS 32u

typedef struct {
  h35k_firmware_base base;
} denseroom_firmware;

static const struct {
  uint8_t dsp;
  uint8_t addr;
} k_dsp_words[DENSEROOM_DSP_WORDS] = {
    {1u, 0x40u}, {1u, 0x41u}, {1u, 0x42u}, {1u, 0x43u}, {1u, 0x44u}, {1u, 0x45u}, {1u, 0x46u},
    {1u, 0x47u}, {1u, 0x48u}, {1u, 0x49u}, {1u, 0x4Au}, {1u, 0x4Bu}, {1u, 0x4Cu}, {1u, 0x4Du},
    {1u, 0x4Eu}, {1u, 0x4Fu}, {1u, 0x50u}, {1u, 0x51u}, {2u, 0x4Du}, {3u, 0x4Bu}, {3u, 0x4Cu},
    {3u, 0x4Du}, {3u, 0x4Eu}, {3u, 0x4Fu}, {3u, 0x50u}, {3u, 0x51u}, {3u, 0x52u}, {3u, 0x53u},
    {3u, 0x54u}, {3u, 0x55u}, {3u, 0x56u}, {3u, 0x57u},
};

static const uint16_t k_address[H35K_DENSEROOM_KNOBS] = {
    0x7030u, 0x7020u, 0x7028u, 0x7080u, 0x7038u, 0x7044u, 0x7050u, 0x7064u, 0x7000u,
    0x706Eu, 0x7070u, 0x7072u, 0x7074u, 0x7076u, 0x7078u, 0x707Au, 0x707Cu, 0x707Eu,
    0x7096u, 0x7098u, 0x709Au, 0x70A8u, 0x70AAu, 0x70ACu, 0x70AEu, 0x70B0u, 0x70B2u,
    0x70C0u, 0x70C2u, 0x70C4u, 0x70C6u, 0x70C8u, 0x70CAu};

static const unsigned char k_nrpn[H35K_DENSEROOM_KNOBS] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  13, 14, 15, 16, 17, 18, 19, 20,
    21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36};

static int denseroom_knob_value(const denseroom_firmware *self, unsigned knob) {
  const int16_t firmware = (int16_t)h35k_firmware_read_word(self->base.cosim, k_address[knob]);
  if (knob == H35K_DENSEROOM_DIFFUSION && firmware > 100) {
    return 100;
  }
  return firmware;
}

/* cppcheck-suppress constParameterCallback */
static int denseroom_defaults(void *instance, int32_t *values) {
  const denseroom_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_DENSEROOM_KNOBS; knob++) {
    values[knob] = denseroom_knob_value(self, knob);
  }
  return 0;
}

static int denseroom_boot(denseroom_firmware *self) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  config.bio_phase = DENSEROOM_BIO_PHASE;
  h35k_cosim_destroy(self->base.cosim);
  self->base.cosim = h35k_cosim_create(&config);
  self->base.mdac_scanned = 0;
  if (self->base.cosim == NULL || h35k_cosim_boot(self->base.cosim, DENSEROOM_BOOT_FRAMES) != 0 ||
      h35k_cosim_load_program(self->base.cosim, 114) < 0 ||
      h35k_firmware_run_to_rest(self->base.cosim, DENSEROOM_REST_MAX, 0x085Fu, 0x0863u, 0x0863u) !=
          0 ||
      h35k_firmware_settle(self->base.cosim, DENSEROOM_SETTLE_FRAMES) != 0) {
    return -1;
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  return h35k_firmware_refresh_mdac(&self->base);
}

static int denseroom_restart(void *instance) {
  denseroom_firmware *self = instance;
  h35k_cosim_set_atomic_host(self->base.cosim, 0);
  if (h35k_cosim_load_program(self->base.cosim, 114) < 0 ||
      h35k_firmware_run_to_rest(self->base.cosim, DENSEROOM_REST_MAX, 0x085Fu, 0x0863u, 0x0863u) !=
          0 ||
      h35k_firmware_settle(self->base.cosim, DENSEROOM_SETTLE_FRAMES) != 0) {
    return -1;
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  return h35k_firmware_refresh_mdac(&self->base);
}

static void *denseroom_open(void) {
  denseroom_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (denseroom_boot(self) != 0) {
    fprintf(stderr, "denseroom: the firmware did not reach program 114's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int denseroom_set_knob(void *instance, unsigned knob, int value) {
  denseroom_firmware *self = instance;
  if (h35k_firmware_nrpn_retry(self->base.cosim, (int)k_nrpn[knob], value, k_address[knob],
                               value) != 0) {
    return -1;
  }
  return h35k_firmware_refresh_mdac(&self->base);
}

static int denseroom_words(void *instance, int16_t *words) {
  denseroom_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  for (unsigned i = 0; i < DENSEROOM_DSP_WORDS; i++) {
    words[i] =
        (int16_t)h35k_cosim_dsp_data(self->base.cosim, k_dsp_words[i].dsp, k_dsp_words[i].addr);
  }
  words[DENSEROOM_DSP_WORDS] = self->base.dry[0];
  words[DENSEROOM_DSP_WORDS + 1u] = self->base.wet[0];
  words[DENSEROOM_DSP_WORDS + 2u] = self->base.dry[1];
  words[DENSEROOM_DSP_WORDS + 3u] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned denseroom_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(114);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_114[i];
  }
  return count;
}

static int denseroom_load_program(void *instance, int program, int32_t *values) {
  denseroom_firmware *self = instance;
  h35k_cosim_set_atomic_host(self->base.cosim, 0);
  if (h35k_cosim_load_program(self->base.cosim, program) < 0 ||
      h35k_firmware_run_to_rest(self->base.cosim, DENSEROOM_REST_MAX, 0x085Fu, 0x0863u, 0x0863u) !=
          0 ||
      h35k_firmware_settle(self->base.cosim, DENSEROOM_SETTLE_FRAMES) != 0 ||
      h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  (void)denseroom_defaults(self, values);
  for (unsigned knob = 0; knob < H35K_DENSEROOM_KNOBS; knob++) {
    if (values[knob] > h35k_knob_top(&h35k_effect_denseroom.knob[knob])) {
      h35k_cosim_set_atomic_host(self->base.cosim, 1);
      return 0;
    }
  }
  return denseroom_restart(self);
}

static int denseroom_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                           int16_t *out_right) {
  denseroom_firmware *self = instance;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void denseroom_close(void *instance) {
  denseroom_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_denseroom = {
    .effect = &h35k_effect_denseroom,
    .open = denseroom_open,
    .restart = denseroom_restart,
    .defaults = denseroom_defaults,
    .factory = denseroom_factory,
    .load_program = denseroom_load_program,
    .set_knob = denseroom_set_knob,
    .words = denseroom_words,
    .frame = denseroom_frame,
    .close = denseroom_close,
};
