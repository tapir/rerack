/* Vocoder as the firmware runs it: the main board runs real 6809 + DSP1 + DSP2
 * with atomic parameter delivery and DSP3 frozen (eliminating hardware
 * delay-bus contention and 5 MHz cycle jitter). At each fixed 900-frame
 * analysis hop, a second board runs real DSP3 ($093D..$0B0B) in isolation on
 * the clean 512-sample modulator window and feeds real DSP3's reflection
 * coefficients and excitation gain back to DSP1.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_vocoder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VOCODER_BOOT_FRAMES (44100 * 30)
#define VOCODER_REST_MAX 200000
#define VOCODER_BIO_PHASE 90
#define VOCODER_HOOK_DIRTY 0x7086u
#define VOCODER_HOOK_MAX 4000
#define VOCODER_HOP_FRAMES 900u

typedef struct {
  h35k_firmware_base base;
  h35k_cosim *dsp3;
  int dsp3_done;
  int dsp3_inited;
  uint16_t hop_count;
} vocoder_firmware;

static const uint8_t k_dsp1_addr[7] = {0x40u, 0x41u, 0x42u, 0x43u, 0x44u, 0x46u, 0x45u};

static const uint16_t k_address[H35K_VOCODER_KNOBS] = {0x7008u, 0x7010u, 0x7022u, 0x7050u, 0x7048u,
                                                       0x7000u, 0x702Cu, 0x7036u, 0x7018u};

static const unsigned char k_nrpn[H35K_VOCODER_KNOBS] = {0, 1, 2, 3, 4, 5, 10, 11, 12};

static h35k_cosim *vocoder_boot_one(void) {
  h35k_cosim *cosim = h35k_firmware_boot_one(VOCODER_BOOT_FRAMES, 115, VOCODER_BIO_PHASE, 0,
                                             VOCODER_REST_MAX, 0x08BFu, 0x08ADu, 0x0B0Du);
  if (cosim != NULL) {
    h35k_cosim_set_atomic_host(cosim, 1);
  }
  return cosim;
}

static int vocoder_knob_value(const h35k_cosim *cosim, unsigned knob) {
  return (int16_t)h35k_firmware_read_word(cosim, k_address[knob]);
}

/* cppcheck-suppress constParameterCallback */
static int vocoder_defaults(void *instance, int32_t *values) {
  const vocoder_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_VOCODER_KNOBS; knob++) {
    values[knob] = vocoder_knob_value(self->base.cosim, knob);
  }
  return 0;
}

static void vocoder_dsp3_hook(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  if (dsp == 3 && pc == 0x08B1u) {
    vocoder_firmware *self = user;
    self->dsp3_done = 1;
  }
}

static int vocoder_boot(vocoder_firmware *self) {
  h35k_cosim_destroy(self->base.cosim);
  h35k_cosim_destroy(self->dsp3);
  self->base.cosim = vocoder_boot_one();
  self->dsp3 = NULL;
  self->dsp3_inited = 0;
  self->hop_count = 0u;
  self->base.mdac_scanned = 0u;
  if (self->base.cosim == NULL) {
    return -1;
  }
  return h35k_firmware_refresh_mdac(&self->base);
}

static int vocoder_restart(void *instance) {
  vocoder_firmware *self = instance;
  return vocoder_boot(self);
}

static void *vocoder_open(void) {
  vocoder_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (vocoder_boot(self) != 0) {
    fprintf(stderr, "vocoder: the firmware did not reach program 115's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int vocoder_send_knob_to(h35k_cosim *cosim, unsigned knob, int value) {
  for (unsigned attempt = 0; attempt < 4u; attempt++) {
    if (h35k_cosim_nrpn(cosim, (int)k_nrpn[knob], value) != 0) {
      return -1;
    }
    if (vocoder_knob_value(cosim, knob) == value) {
      return 0;
    }
  }
  return -1;
}

static int vocoder_set_knob(void *instance, unsigned knob, int value) {
  vocoder_firmware *self = instance;
  if (vocoder_send_knob_to(self->base.cosim, knob, value) != 0) {
    return -1;
  }
  if (self->dsp3 != NULL && vocoder_send_knob_to(self->dsp3, knob, value) != 0) {
    return -1;
  }
  return h35k_firmware_refresh_mdac(&self->base);
}

static int vocoder_run_hook(vocoder_firmware *self) {
  for (int frame = 0; frame < VOCODER_HOOK_MAX; frame++) {
    if (h35k_firmware_read_word(self->base.cosim, VOCODER_HOOK_DIRTY) == 0u) {
      return 0;
    }
    if (h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
      return -1;
    }
  }
  return -1;
}

static int vocoder_words(void *instance, int16_t *words) {
  vocoder_firmware *self = instance;
  if (vocoder_run_hook(self) != 0 || h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  for (unsigned i = 0; i < 7u; i++) {
    words[i] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 1, k_dsp1_addr[i]);
  }
  words[7] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 3, 0x78);
  words[8] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 3, 0x7A);
  words[9] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 3, 0x7B);
  words[10] = self->base.dry[0];
  words[11] = self->base.wet[0];
  words[12] = self->base.dry[1];
  words[13] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned vocoder_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(115);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_115[i];
  }
  return count;
}

static int vocoder_load_program(void *instance, int program, int32_t *values) {
  vocoder_firmware *self = instance;
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  (void)vocoder_defaults(self, values);
  return vocoder_restart(self);
}

static int vocoder_ensure_audio_mode(vocoder_firmware *self) {
  if (self->dsp3_inited != 0) {
    return 0;
  }
  self->dsp3 = vocoder_boot_one();
  if (self->dsp3 == NULL) {
    return -1;
  }
  /* Replay current knob values onto the isolated DSP3 board before freezing DSP1/2. */
  for (unsigned k = 0; k < H35K_VOCODER_KNOBS; k++) {
    if (vocoder_send_knob_to(self->dsp3, k, vocoder_knob_value(self->base.cosim, k)) != 0) {
      return -1;
    }
  }
  h35k_cosim_set_dsp_freeze(self->base.cosim, 4u); /* freeze DSP3 on main synthesis board */
  h35k_cosim_set_dsp_freeze(self->dsp3, 3u);  /* freeze DSP1+DSP2 on isolated analysis board */
  h35k_cosim_set_dsp_hook(self->dsp3, vocoder_dsp3_hook, self);
  self->dsp3_inited = 1;
  return 0;
}

/* Runs real TMS32010 DSP3 ($08E5..$0B0B) on a snapshot of the main board's
 * delay memory and transfers its exact reflection coefficients and gain into DSP1. */
static int vocoder_run_real_dsp3_analysis(vocoder_firmware *self) {
  h35k_cosim_copy_delay(self->dsp3, self->base.cosim);
  h35k_cosim_set_mailbox(self->dsp3, 0, h35k_cosim_dsp_data(self->base.cosim, 2, 0x13));

  self->dsp3_done = 0;
  for (int guard = 0; guard < 2000 && self->dsp3_done == 0; guard++) {
    if (h35k_firmware_run_silence(self->dsp3, 1) != 0) {
      return -1;
    }
  }
  if (self->dsp3_done == 0) {
    return -1;
  }

  const uint16_t gain = (uint16_t)h35k_cosim_mailbox(self->dsp3, 2);
  const uint16_t root = h35k_cosim_dsp_data(self->dsp3, 3, 0x6B);
  h35k_cosim_set_mailbox(self->base.cosim, 1, 0u);
  h35k_cosim_set_mailbox(self->base.cosim, 2, gain);
  h35k_cosim_set_dsp_data(self->base.cosim, 1, 0x00, gain);
  if (root != 0u) {
    for (unsigned n = 1u; n <= H35K_VOCODER_POLES; n++) {
      const uint16_t k = h35k_cosim_dsp_program(self->dsp3, 3, (int)(0x0E97u + n));
      h35k_cosim_set_dsp_data(self->base.cosim, 1, (int)n, k);
    }
  }
  return 0;
}

static int vocoder_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                         int16_t *out_right) {
  vocoder_firmware *self = instance;
  if (vocoder_ensure_audio_mode(self) != 0) {
    return -1;
  }
  if (self->hop_count >= VOCODER_HOP_FRAMES) {
    self->hop_count = 0u;
    if (vocoder_run_real_dsp3_analysis(self) != 0) {
      return -1;
    }
  }
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  self->hop_count++;
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void vocoder_close(void *instance) {
  vocoder_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->dsp3);
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_vocoder = {
    .effect = &h35k_effect_vocoder,
    .open = vocoder_open,
    .restart = vocoder_restart,
    .defaults = vocoder_defaults,
    .factory = vocoder_factory,
    .load_program = vocoder_load_program,
    .set_knob = vocoder_set_knob,
    .words = vocoder_words,
    .frame = vocoder_frame,
    .close = vocoder_close,
};
