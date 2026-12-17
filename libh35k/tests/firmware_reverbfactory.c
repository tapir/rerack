/* Reverb Factory as the firmware runs it: the unit powers up on program 107,
 * whose load starts the $281x DSP set with the 6809's FIRQ unmasked, and every
 * knob turn goes through the OS's own NRPN path and the page conversions.
 * Parameter writes land atomically between audio frames once at rest.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_reverbfactory.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REVERBFACTORY_BOOT_FRAMES (44100 * 30)
#define REVERBFACTORY_REST_MAX 200000
#define REVERBFACTORY_BIO_PHASE 90
#define REVERBFACTORY_DSP_WORDS 21u

typedef struct {
  h35k_firmware_base base;
} reverbfactory_firmware;

static const struct {
  uint8_t dsp;
  uint8_t addr;
} k_dsp_words[REVERBFACTORY_DSP_WORDS] = {
    {1u, 0x40u}, {1u, 0x41u}, {1u, 0x42u}, {1u, 0x43u}, {1u, 0x44u}, {1u, 0x45u}, {1u, 0x46u},
    {1u, 0x47u}, {1u, 0x48u}, {1u, 0x49u}, {1u, 0x4Au}, {2u, 0x4Bu}, {2u, 0x4Cu}, {2u, 0x4Du},
    {3u, 0x4Bu}, {3u, 0x4Cu}, {3u, 0x4Du}, {3u, 0x4Eu}, {3u, 0x4Fu}, {3u, 0x50u}, {3u, 0x51u},
};

static const uint16_t k_address[H35K_REVERBFACTORY_KNOBS] = {
    0x7038u, 0x7020u, 0x7028u, 0x7030u, 0x7000u, 0x7052u, 0x7056u, 0x7054u,
    0x7058u, 0x705Au, 0x705Eu, 0x705Cu, 0x7060u, 0x7042u, 0x7040u, 0x7044u,
    0x7046u, 0x7048u, 0x704Au, 0x704Cu, 0x704Eu, 0x7050u};

static const unsigned char k_nrpn[H35K_REVERBFACTORY_KNOBS] = {
    1, 2, 3, 4, 0, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21};

static int reverbfactory_knob_value(const reverbfactory_firmware *self, unsigned knob) {
  const unsigned word = h35k_firmware_read_word(self->base.cosim, k_address[knob]);
  if (knob >= H35K_REVERBFACTORY_DELAY1) {
    return (int)word;
  }
  const int16_t firmware = (int16_t)word;
  return knob == H35K_REVERBFACTORY_ENABLE ? (firmware != 0 ? 0 : 1) : firmware;
}

/* cppcheck-suppress constParameterCallback */
static int reverbfactory_defaults(void *instance, int32_t *values) {
  const reverbfactory_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_REVERBFACTORY_KNOBS; knob++) {
    values[knob] = reverbfactory_knob_value(self, knob);
  }
  return 0;
}

static int reverbfactory_boot(reverbfactory_firmware *self) {
  h35k_cosim_destroy(self->base.cosim);
  self->base.cosim = h35k_firmware_boot_one(REVERBFACTORY_BOOT_FRAMES, 107, REVERBFACTORY_BIO_PHASE,
                                            64, REVERBFACTORY_REST_MAX, 0x0891u, 0x094Du, 0x087Cu);
  self->base.mdac_scanned = 0;
  if (self->base.cosim == NULL) {
    return -1;
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  return h35k_firmware_refresh_mdac(&self->base);
}

static int reverbfactory_restart(void *instance) {
  reverbfactory_firmware *self = instance;
  if (h35k_cosim_program_change(self->base.cosim, 109) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0 ||
      h35k_cosim_program_change(self->base.cosim, 107) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  return h35k_firmware_refresh_mdac(&self->base);
}

static void *reverbfactory_open(void) {
  reverbfactory_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (reverbfactory_boot(self) != 0) {
    fprintf(stderr, "reverbfactory: the firmware did not reach program 107's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int reverbfactory_set_knob(void *instance, unsigned knob, int value) {
  reverbfactory_firmware *self = instance;
  const int nrpn = knob == H35K_REVERBFACTORY_ENABLE ? (value != 0 ? 0 : -1) : value;
  const int expected = knob == H35K_REVERBFACTORY_ENABLE ? (value != 0 ? 0 : -1) : value;

  if (h35k_firmware_nrpn_retry(self->base.cosim, (int)k_nrpn[knob], nrpn, k_address[knob],
                               expected) != 0) {
    return -1;
  }
  return h35k_firmware_refresh_mdac(&self->base);
}

static int reverbfactory_words(void *instance, int16_t *words) {
  reverbfactory_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  for (unsigned i = 0; i < REVERBFACTORY_DSP_WORDS; i++) {
    words[i] =
        (int16_t)h35k_cosim_dsp_data(self->base.cosim, k_dsp_words[i].dsp, k_dsp_words[i].addr);
  }
  words[REVERBFACTORY_DSP_WORDS] = self->base.dry[0];
  words[REVERBFACTORY_DSP_WORDS + 1u] = self->base.wet[0];
  words[REVERBFACTORY_DSP_WORDS + 2u] = self->base.dry[1];
  words[REVERBFACTORY_DSP_WORDS + 3u] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned reverbfactory_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(107);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_107[i];
  }
  return count;
}

static int reverbfactory_load_program(void *instance, int program, int32_t *values) {
  reverbfactory_firmware *self = instance;
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0 ||
      h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  (void)reverbfactory_defaults(self, values);
  for (unsigned knob = 0; knob < H35K_REVERBFACTORY_KNOBS; knob++) {
    if (values[knob] > h35k_knob_top(&h35k_effect_reverbfactory.knob[knob])) {
      if (reverbfactory_boot(self) != 0) {
        return -1;
      }
      h35k_cosim_set_atomic_host(self->base.cosim, 0);
      if (h35k_cosim_load_program(self->base.cosim, program) < 0 ||
          h35k_cosim_settle(self->base.cosim, 44100 * 5) < 0 ||
          h35k_firmware_refresh_mdac(&self->base) != 0) {
        return -1;
      }
      h35k_cosim_set_atomic_host(self->base.cosim, 1);
      (void)reverbfactory_defaults(self, values);
      return 0;
    }
  }
  return reverbfactory_restart(self);
}

static int reverbfactory_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                               int16_t *out_right) {
  reverbfactory_firmware *self = instance;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void reverbfactory_close(void *instance) {
  reverbfactory_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_reverbfactory = {
    .effect = &h35k_effect_reverbfactory,
    .open = reverbfactory_open,
    .restart = reverbfactory_restart,
    .defaults = reverbfactory_defaults,
    .factory = reverbfactory_factory,
    .load_program = reverbfactory_load_program,
    .set_knob = reverbfactory_set_knob,
    .words = reverbfactory_words,
    .frame = reverbfactory_frame,
    .close = reverbfactory_close,
};
