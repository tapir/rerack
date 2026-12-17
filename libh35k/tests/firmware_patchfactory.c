/* Patch Factory as the firmware runs it: the main board runs real 6809 + DSP1
 * + DSP2 with atomic parameter delivery and DSP3 frozen (eliminating hardware
 * delay-bus contention and 5 MHz cycle jitter). When DSP2 enters its splice
 * pass, a second board runs real TMS32010 DSP3 ($0012/$6F12 from $083E to
 * $086F) on the clean chronological delay stretch and hands real DSP3's chosen
 * splice length to DSP2 via mailbox 1.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_patchfactory.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PATCHFACTORY_BOOT_FRAMES (44100 * 5)
#define PATCHFACTORY_REST_MAX 200000
#define PATCHFACTORY_BIO_PHASE 90

typedef struct {
  h35k_firmware_base base;
  h35k_cosim *dsp3;
  int dsp3_done;
  int dsp3_inited;
} patchfactory_firmware;

/* Each knob's host RAM word, in effect order. */
static const uint16_t k_address[H35K_PATCHFACTORY_KNOBS] = {
    0x7000u, 0x7008u, 0x7010u, 0x7018u, 0x7020u, 0x7028u, 0x7030u, 0x7038u, 0x708Eu, 0x7096u,
    0x70BEu, 0x70C6u, 0x70DEu, 0x70E0u, 0x70E2u, 0x7040u, 0x7042u, 0x7044u, 0x7046u, 0x7048u,
    0x704Au, 0x704Cu, 0x704Eu, 0x7050u, 0x7052u, 0x7058u, 0x7054u, 0x7056u};

/* Each knob's NRPN, in effect order; the four analog Levels are 12..15. */
static const unsigned char k_nrpn[H35K_PATCHFACTORY_KNOBS] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 16, 17,
    18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};

static h35k_cosim *patchfactory_boot_one(void) {
  h35k_cosim *cosim = h35k_firmware_boot_one(PATCHFACTORY_BOOT_FRAMES, 111, PATCHFACTORY_BIO_PHASE,
                                             0, PATCHFACTORY_REST_MAX, 0x083Fu, 0x083Fu, 0);
  if (cosim != NULL) {
    h35k_cosim_set_atomic_host(cosim, 1);
  }
  return cosim;
}

static int patchfactory_knob_value(const patchfactory_firmware *self, unsigned knob) {
  return (int16_t)h35k_firmware_read_word(self->base.cosim, k_address[knob]);
}

/* cppcheck-suppress constParameterCallback */
static int patchfactory_defaults(void *instance, int32_t *values) {
  const patchfactory_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_PATCHFACTORY_KNOBS; knob++) {
    const h35k_knob *record = &h35k_effect_patchfactory.knob[knob];
    values[knob] =
        h35k_knob_snap(record, h35k_knob_clamp(record, patchfactory_knob_value(self, knob)));
  }
  return 0;
}

static int patchfactory_boot(patchfactory_firmware *self) {
  h35k_cosim_destroy(self->base.cosim);
  h35k_cosim_destroy(self->dsp3);
  self->base.cosim = patchfactory_boot_one();
  self->dsp3 = NULL;
  self->dsp3_inited = 0;
  self->base.mdac_scanned = 0u;
  if (self->base.cosim == NULL) {
    return -1;
  }
  /* Let DSP1 run one silent frame with DSP2/DSP3 frozen so AR1 loads Left Out
   * instead of the boot load's last host address (Q Factor 2), then restore
   * DSP1's delay write pointer to 0x8000. */
  h35k_cosim_set_dsp_freeze(self->base.cosim, 6u);
  if (h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  h35k_cosim_set_dsp_data(self->base.cosim, 1, 0x32, 0x8000u);
  h35k_cosim_set_dsp_freeze(self->base.cosim, 4u);
  return h35k_firmware_refresh_mdac(&self->base);
}

static int patchfactory_restart(void *instance) {
  patchfactory_firmware *self = instance;
  return patchfactory_boot(self);
}

static void *patchfactory_open(void) {
  patchfactory_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (patchfactory_boot(self) != 0) {
    fprintf(stderr, "patchfactory: the firmware did not reach program 111's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int patchfactory_set_knob(void *instance, unsigned knob, int value) {
  patchfactory_firmware *self = instance;
  if (h35k_cosim_nrpn(self->base.cosim, (int)k_nrpn[knob],
                      h35k_firmware_nrpn_data(&h35k_effect_patchfactory.knob[knob], value)) != 0) {
    return -1;
  }
  return patchfactory_knob_value(self, knob) == value ? h35k_firmware_refresh_mdac(&self->base)
                                                      : -1;
}

static int patchfactory_words(void *instance, int16_t *words) {
  patchfactory_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  for (unsigned i = 0u; i < 21u; i++) {
    words[i] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 1, (int)(0x40u + i));
  }
  for (unsigned i = 0u; i < 3u; i++) {
    words[21u + i] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 2, (int)(0x40u + i));
  }
  words[24] = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x713Eu);
  const int16_t high = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x70E0u);
  for (unsigned i = 0u; i < 5u; i++) {
    words[25u + i] =
        high < 4 ? (int16_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x7116u + 2u * i))
                 : 0;
  }
  words[30] = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7122u);
  words[31] = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7124u);
  words[32] = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7126u);
  words[33] = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x712Eu);
  words[34] = self->base.dry[0];
  words[35] = self->base.wet[0];
  words[36] = self->base.dry[1];
  words[37] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned patchfactory_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(111);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_111[i];
  }
  return count;
}

static int patchfactory_load_program(void *instance, int program, int32_t *values) {
  patchfactory_firmware *self = instance;
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  (void)patchfactory_defaults(self, values);
  return patchfactory_restart(self);
}

static void patchfactory_dsp3_hook(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  if (dsp != 3) {
    return;
  }
  patchfactory_firmware *self = user;
  if (pc == 0x08A8u && (int16_t)h35k_cosim_dsp_data(self->dsp3, 3, 0x00) < 0) {
    h35k_cosim_set_dsp_pc(self->dsp3, 3, 0x08C7u);
  } else if (pc == 0x086Fu) {
    self->dsp3_done = 1;
    h35k_cosim_set_dsp_freeze(self->dsp3, 7u);
  }
}

static int patchfactory_ensure_dsp3(patchfactory_firmware *self) {
  if (self->dsp3_inited != 0) {
    return 0;
  }
  self->dsp3 = patchfactory_boot_one();
  if (self->dsp3 == NULL) {
    return -1;
  }
  h35k_cosim_set_dsp_freeze(self->dsp3, 7u);
  for (int addr = 0x3B; addr <= 0x3E; ++addr) {
    h35k_cosim_set_dsp_data(self->dsp3, 3, addr, 0u);
  }
  h35k_cosim_set_dsp_hook(self->dsp3, patchfactory_dsp3_hook, self);
  self->dsp3_inited = 1;
  return 0;
}

static int patchfactory_run_dsp3_deglitch(patchfactory_firmware *self) {
  if (patchfactory_ensure_dsp3(self) != 0) {
    return -1;
  }

  h35k_cosim_copy_delay(self->dsp3, self->base.cosim);
  const uint16_t shift_write = h35k_cosim_dsp_data(self->base.cosim, 2, 0x10);
  const uint16_t offset = (uint16_t)h35k_firmware_read_word(self->base.cosim, 0x712Au);

  for (int addr = 0x0C08; addr < 0x1000; addr++) {
    h35k_cosim_set_dsp_program(self->dsp3, 3, addr, 0u);
  }
  for (unsigned i = 0u; i < 5u; i++) {
    h35k_cosim_set_dsp_data(
        self->dsp3, 3, (int)(0x28u + i),
        (uint16_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x7116u + 2u * i)));
  }
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x20, offset);
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x21,
                          (uint16_t)h35k_firmware_read_word(self->base.cosim, 0x7122u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x22,
                          (uint16_t)h35k_firmware_read_word(self->base.cosim, 0x7124u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x23,
                          (uint16_t)h35k_firmware_read_word(self->base.cosim, 0x7126u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x24,
                          (uint16_t)h35k_firmware_read_word(self->base.cosim, 0x7128u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x26,
                          (uint16_t)h35k_firmware_read_word(self->base.cosim, 0x712Eu));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x2D,
                          (uint16_t)h35k_firmware_read_word(self->base.cosim, 0x70E4u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x1E, (uint16_t)h35k_cosim_mailbox(self->base.cosim, 0));
  h35k_cosim_set_mailbox(self->dsp3, 1, shift_write);

  self->dsp3_done = 0;
  h35k_cosim_set_dsp_pc(self->dsp3, 3, 0x083Cu);
  h35k_cosim_set_dsp_freeze(self->dsp3, 3u);
  for (int f = 0; f < 10000 && !self->dsp3_done; f++) {
    if (h35k_firmware_run_silence(self->dsp3, 1) != 0) {
      return -1;
    }
  }
  if (!self->dsp3_done) {
    fprintf(stderr, "patchfactory: isolated DSP3 did not finish ($%04X)\n",
            h35k_cosim_dsp_pc(self->dsp3, 3));
    return -1;
  }

  h35k_cosim_set_mailbox(self->base.cosim, 0, h35k_cosim_dsp_data(self->dsp3, 3, 0x1E));
  return 0;
}

static int patchfactory_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                              int16_t *out_right) {
  patchfactory_firmware *self = instance;
  const int was_splice = h35k_cosim_dsp_pc(self->base.cosim, 2) >= 0x08A4u;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  const int now_splice = h35k_cosim_dsp_pc(self->base.cosim, 2) >= 0x08A4u;
  if (!was_splice && now_splice) {
    if (patchfactory_run_dsp3_deglitch(self) != 0) {
      return -1;
    }
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void patchfactory_close(void *instance) {
  patchfactory_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->dsp3);
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_patchfactory = {
    .effect = &h35k_effect_patchfactory,
    .open = patchfactory_open,
    .restart = patchfactory_restart,
    .defaults = patchfactory_defaults,
    .factory = patchfactory_factory,
    .load_program = patchfactory_load_program,
    .set_knob = patchfactory_set_knob,
    .words = patchfactory_words,
    .frame = patchfactory_frame,
    .close = patchfactory_close,
};
