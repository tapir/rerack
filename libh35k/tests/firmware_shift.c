/* Shared co-simulation firmware adapter for the H3500 shift family (100..104).
 * Atomic host writes leave parameter delivery independent of the shifters.
 * Where applicable, DSP3 ($0012 + overlay) searches a clean delay stretch on
 * a second board at crossfade completion; the main board takes its mailbox word.
 */
#include "h35k_cosim.h"
#include "h35k_diatonicshift.h"
#include "h35k_dualshift.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_layeredshift.h"
#include "h35k_reverseshift.h"
#include "h35k_stereoshift.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SHIFT_BOOT_FRAMES (44100 * 5)
#define SHIFT_REST_MAX 50000
#define SHIFT_BIO_PHASE 90

typedef struct {
  const h35k_effect *effect;
  int boot_program;
  uint8_t mode;
  uint16_t rest_pc1;
  uint16_t rest_pc2;
  uint16_t dsp3_start_pc;
  uint16_t dsp3_end_pc;
  const unsigned char *nrpn;
  const uint16_t *address;
  const int *factory;
  unsigned factory_count;
  int sustain_knob; /* -1 when none */
} shift_spec;

typedef struct {
  h35k_firmware_base base;
  const shift_spec *spec;
  h35k_cosim *dsp3;
  int dsp3_done;
  int dsp3_failed;
  int dsp3_loud;
  int diatonic_retrack;
  int audio_ready;
  int16_t feedback[2];
} shift_firmware;

static h35k_cosim *shift_boot_one(const shift_spec *spec, int to_dsp_rest) {
  h35k_cosim *cosim = h35k_firmware_boot_one(SHIFT_BOOT_FRAMES, spec->boot_program, SHIFT_BIO_PHASE,
                                             0, to_dsp_rest != 0 ? SHIFT_REST_MAX : 0,
                                             spec->rest_pc1, spec->rest_pc2, 0);
  if (cosim == NULL) {
    return NULL;
  }
  if (spec->mode == H35K_SHIFT_CORE_MODE_DIATONIC) {
    /* Fix the copy-paste typo in $192D (NRPN 23..34 Scale 2) so MIDI writes
     * Scale 2 at $702E just like the front panel ($0E5E). Segment $6502 lives
     * in ROM4 (0x08000) and ROM2 (0x28000). */
    if (h35k_cosim_patch_rom_byte(cosim, 1, 0x28000u + 0x192Fu, 0x16u, 0x2Eu) != 0 ||
        h35k_cosim_patch_rom_byte(cosim, 3, 0x08000u + 0x192Fu, 0x16u, 0x2Eu) != 0) {
      fprintf(stderr, "diatonicshift: unexpected Scale 2 MIDI handler\n");
      h35k_cosim_destroy(cosim);
      return NULL;
    }
  }
  h35k_cosim_set_atomic_host(cosim, 1);
  return cosim;
}

static void shift_dsp3_hook(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  if (dsp != 3) {
    return;
  }
  shift_firmware *self = user;
  if ((pc == 0x0900u || pc == 0x0910u) && self->spec->mode == H35K_SHIFT_CORE_MODE_STEREO) {
    for (int addr = 0x0D68; addr < 0x1000; addr++) {
      h35k_cosim_set_dsp_program(self->dsp3, 3, addr, 0u);
    }
  } else if (self->spec->mode == H35K_SHIFT_CORE_MODE_STEREO && pc == 0x08A3u &&
             (int16_t)h35k_cosim_dsp_data(self->dsp3, 3, 0x00) < 0) {
    h35k_cosim_set_dsp_pc(self->dsp3, 3, 0x08C5u);
  } else if (self->spec->mode != H35K_SHIFT_CORE_MODE_STEREO && pc == 0x08A8u &&
             (int16_t)h35k_cosim_dsp_data(self->dsp3, 3, 0x00) < 0) {
    /* Return cleanly from $0880 ("not found") when 9-bit AR0 would underflow. */
    h35k_cosim_set_dsp_pc(self->dsp3, 3, 0x08C7u);
  } else if (self->spec->mode == H35K_SHIFT_CORE_MODE_DIATONIC && pc == 0x0857u) {
    self->dsp3_loud = 1;
  } else if (self->spec->mode == H35K_SHIFT_CORE_MODE_DIATONIC && pc == 0x0869u &&
             !self->dsp3_loud) {
    self->dsp3_done = 1;
    h35k_cosim_set_dsp_freeze(self->dsp3, 7u);
  } else if (self->spec->mode == H35K_SHIFT_CORE_MODE_DIATONIC && pc == 0x0B46u) {
    h35k_cosim_set_mailbox(self->base.cosim, 0, h35k_cosim_dsp_data(self->dsp3, 3, 0x1E));
  } else if (self->spec->mode == H35K_SHIFT_CORE_MODE_DIATONIC && pc == 0x0B4Eu) {
    h35k_cosim_set_mailbox(self->base.cosim, 2, h35k_cosim_dsp_data(self->dsp3, 3, 0x1E));
  } else if (pc == self->spec->dsp3_end_pc ||
             (self->spec->mode == H35K_SHIFT_CORE_MODE_STEREO && pc == 0x082Cu)) {
    self->dsp3_done = 1;
    h35k_cosim_set_dsp_freeze(self->dsp3, 7u);
  }
}

static void shift_run_dsp3_deglitch(shift_firmware *self, int side) {
  if (self->dsp3 == NULL) {
    return;
  }

  h35k_cosim_copy_delay(self->dsp3, self->base.cosim);
  const uint16_t write_ptr = h35k_cosim_dsp_data(self->base.cosim, 1, 0x0F);
  const uint16_t off_l = (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x713Au);
  const uint16_t off_r = (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x711Eu);
  const int16_t shortest = (int16_t)h35k_firmware_read_s16(self->base.cosim, 0x7130u);

  for (int addr = 0x0C08; addr < 0x1000; addr++) {
    h35k_cosim_set_dsp_program(self->dsp3, 3, addr, 0u);
  }
  for (unsigned i = 0u; i < 5u; i++) {
    h35k_cosim_set_dsp_data(
        self->dsp3, 3, (int)(0x28u + i),
        (uint16_t)h35k_firmware_read_s16(self->base.cosim, (uint16_t)(0x7120u + 2u * i)));
  }
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x20, off_l);
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x21,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x712Eu));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x22, (uint16_t)shortest);
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x23,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x7136u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x24,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x7138u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x26,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x713Cu));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x2D,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x70C4u));
  h35k_cosim_set_mailbox(self->dsp3, 1, write_ptr);
  if (self->spec->mode == H35K_SHIFT_CORE_MODE_STEREO) {
    h35k_cosim_set_dsp_data(self->dsp3, 3, 0x25, off_r);
    h35k_cosim_set_dsp_data(self->dsp3, 3, 0x27,
                            h35k_firmware_read_s16(self->base.cosim, 0x70C8u) != 0 ? 1u : 0u);
  } else if (self->spec->mode == H35K_SHIFT_CORE_MODE_DIATONIC) {
    h35k_cosim_set_dsp_data(self->dsp3, 3, 0x0A, (uint16_t)(write_ptr + off_l));
    h35k_cosim_set_dsp_data(self->dsp3, 3, 0x25, (uint16_t)shortest);
    h35k_cosim_set_dsp_data(self->dsp3, 3, 0x27, 3u);
    self->dsp3_loud = 0;
  } else {
    h35k_cosim_set_dsp_data(self->dsp3, 3, 0x0A,
                            (uint16_t)(write_ptr + (side == 0 ? off_l : off_r)));
  }
  const int mailbox = side == 0 ? 0 : 2;
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x1E,
                          (uint16_t)h35k_cosim_mailbox(self->base.cosim, mailbox));

  self->dsp3_done = 0;
  h35k_cosim_set_dsp_pc(self->dsp3, 3, self->spec->dsp3_start_pc);
  h35k_cosim_set_dsp_freeze(self->dsp3, 3u);
  for (int f = 0; f < 10000 && !self->dsp3_done; f++) {
    if (h35k_firmware_run_silence(self->dsp3, 1) != 0) {
      break;
    }
  }
  if (!self->dsp3_done) {
    fprintf(stderr, "%s: isolated DSP3 did not finish (side %d, PC $%04X)\n",
            self->spec->effect->name, side, h35k_cosim_dsp_pc(self->dsp3, 3));
    self->dsp3_failed = 1;
    return;
  }
  if (self->spec->mode != H35K_SHIFT_CORE_MODE_DIATONIC) {
    h35k_cosim_set_mailbox(self->base.cosim, mailbox, h35k_cosim_dsp_data(self->dsp3, 3, 0x1E));
  }
}

static void shift_cosim_dsp_hook(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  shift_firmware *self = user;
  if (dsp == 1 && pc == 0x09B6u) {
    shift_run_dsp3_deglitch(self, 0);
    if (self->spec->mode == H35K_SHIFT_CORE_MODE_DIATONIC) {
      self->diatonic_retrack = 1;
    }
  } else if (dsp == 2 && pc == 0x09B7u && self->spec->mode != H35K_SHIFT_CORE_MODE_STEREO &&
             self->spec->mode != H35K_SHIFT_CORE_MODE_DIATONIC) {
    shift_run_dsp3_deglitch(self, 1);
  }
}

static int shift_boot(shift_firmware *self) {
  h35k_cosim_destroy(self->base.cosim);
  h35k_cosim_destroy(self->dsp3);
  self->base.cosim = shift_boot_one(self->spec, 0);
  self->dsp3 = NULL;
  self->audio_ready = 0;
  self->dsp3_failed = 0;
  self->diatonic_retrack = 0;
  self->base.mdac_scanned = 0u;
  if (self->base.cosim == NULL) {
    return -1;
  }
  if (self->spec->mode == H35K_SHIFT_CORE_MODE_DIATONIC) {
    h35k_cosim_set_mailbox(self->base.cosim, 0, 0u);
    h35k_cosim_set_mailbox(self->base.cosim, 2, 0u);
  }
  return h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback[0], &self->feedback[1]);
}

static int shift_ensure_audio_mode(shift_firmware *self) {
  if (self->audio_ready != 0) {
    return 0;
  }
  h35k_cosim_destroy(self->base.cosim);
  h35k_cosim_destroy(self->dsp3);
  self->dsp3 = NULL;
  self->base.cosim = shift_boot_one(self->spec, 1);
  if (self->base.cosim == NULL) {
    return -1;
  }
  if (self->spec->dsp3_start_pc != 0u) {
    self->dsp3 = shift_boot_one(self->spec, 1);
    if (self->dsp3 == NULL) {
      return -1;
    }
    h35k_cosim_set_dsp_freeze(self->dsp3, 7u);
    for (int addr = 0x3B; addr <= 0x3E; ++addr) {
      h35k_cosim_set_dsp_data(self->dsp3, 3, addr, 0u);
    }
    h35k_cosim_set_dsp_hook(self->dsp3, shift_dsp3_hook, self);
    h35k_cosim_set_dsp_hook(self->base.cosim, shift_cosim_dsp_hook, self);
  }
  self->base.mdac_scanned = 0u;
  h35k_cosim_set_dsp_freeze(self->base.cosim, 4u);
  h35k_cosim_reset_da_phase(self->base.cosim);
  /* Clear boot-PROM leftover words in D_OUT0/D_OUT1. */
  h35k_cosim_set_dsp_data(self->base.cosim, 1, 0, 0u);
  h35k_cosim_set_dsp_data(self->base.cosim, 1, 1, 0u);
  h35k_cosim_set_dsp_data(self->base.cosim, 2, 0, 0u);
  h35k_cosim_set_dsp_data(self->base.cosim, 2, 1, 0u);
  h35k_cosim_clear_conversions(self->base.cosim);
  self->audio_ready = 1;
  return h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback[0], &self->feedback[1]);
}

static int shift_knob_value(const shift_firmware *self, unsigned knob) {
  const int raw = h35k_firmware_read_s16(self->base.cosim, self->spec->address[knob]);
  if ((int)knob == self->spec->sustain_knob) {
    return raw != 0 ? 1 : 0;
  }
  return raw;
}

/* cppcheck-suppress constParameterCallback */
static int shift_defaults(void *instance, int32_t *values) {
  const shift_firmware *self = instance;
  for (unsigned knob = 0u; knob < self->spec->effect->knobs; knob++) {
    const h35k_knob *record = &self->spec->effect->knob[knob];
    values[knob] = h35k_knob_snap(record, h35k_knob_clamp(record, shift_knob_value(self, knob)));
  }
  return 0;
}

static int shift_restart(void *instance) { return shift_boot(instance); }

static void *shift_open(const shift_spec *spec) {
  shift_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  self->spec = spec;
  if (shift_boot(self) != 0) {
    fprintf(stderr, "%s: the firmware did not reach program %d's rest state\n", spec->effect->name,
            spec->boot_program);
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int shift_set_knob(void *instance, unsigned knob, int value) {
  shift_firmware *self = instance;
  const int wire =
      (self->spec->mode == H35K_SHIFT_CORE_MODE_DIATONIC && knob == H35K_DIATONICSHIFT_QUANTIZE)
          ? (value != 0 ? -1 : 0)
          : value;
  if (h35k_cosim_nrpn(self->base.cosim, (int)self->spec->nrpn[knob], wire) != 0) {
    return -1;
  }
  return shift_knob_value(self, knob) == value
             ? h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback[0],
                                                   &self->feedback[1])
             : -1;
}

static int shift_words_dual(void *instance, int16_t *words) {
  shift_firmware *self = instance;
  if (h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback[0], &self->feedback[1]) !=
      0) {
    return -1;
  }
  words[0] = h35k_firmware_read_s16(self->base.cosim, 0x70D6u);
  words[1] = h35k_firmware_read_s16(self->base.cosim, 0x70DCu);
  words[2] = h35k_firmware_read_s16(self->base.cosim, 0x713Eu);
  words[3] = h35k_firmware_read_s16(self->base.cosim, 0x70CAu) != 0 ? 1 : 0;
  words[4] = (int16_t)h35k_cosim_synth_word(self->base.cosim, 0);
  words[5] = (int16_t)h35k_cosim_synth_word(self->base.cosim, 1);
  words[6] = h35k_firmware_read_s16(self->base.cosim, 0x7162u);
  const int16_t high = h35k_firmware_read_s16(self->base.cosim, 0x70C0u);
  for (unsigned i = 0u; i < 5u; i++) {
    words[7u + i] =
        high < 4 ? h35k_firmware_read_s16(self->base.cosim, (uint16_t)(0x7120u + 2u * i)) : 0;
  }
  words[12] = h35k_firmware_read_s16(self->base.cosim, 0x712Eu);
  words[13] = h35k_firmware_read_s16(self->base.cosim, 0x7130u);
  words[14] = h35k_firmware_read_s16(self->base.cosim, 0x7136u);
  words[15] = h35k_firmware_read_s16(self->base.cosim, 0x713Cu);
  words[16] = self->base.dry[0];
  words[17] = self->base.wet[0];
  words[18] = self->base.dry[1];
  words[19] = self->base.wet[1];
  words[20] = self->feedback[0];
  words[21] = self->feedback[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned shift_factory(void *instance, int *programs, unsigned capacity) {
  const shift_firmware *self = instance;
  for (unsigned i = 0u; i < self->spec->factory_count && i < capacity; i++) {
    programs[i] = self->spec->factory[i];
  }
  return self->spec->factory_count;
}

static int shift_load_program(void *instance, int program, int32_t *values) {
  shift_firmware *self = instance;
  h35k_cosim_set_dsp_hook(self->base.cosim, NULL, NULL);
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  (void)shift_defaults(self, values);
  return shift_boot(self);
}

static int shift_conversions(void *instance, int16_t left, int16_t right,
                             h35k_da_conversion *conversions, size_t capacity, size_t *count) {
  shift_firmware *self = instance;
  if (shift_ensure_audio_mode(self) != 0) {
    return -1;
  }
  const int64_t start = (int64_t)h35k_cosim_sample_index(self->base.cosim) * 832;
  int16_t out[2];
  if (h35k_cosim_run(self->base.cosim, &left, &right, &out[0], &out[1], 1) != 0 ||
      self->dsp3_failed != 0) {
    return -1;
  }
  if (self->diatonic_retrack != 0) {
    self->diatonic_retrack = 0;
    if (h35k_cosim_nrpn(self->base.cosim, 4, h35k_firmware_read_s16(self->base.cosim, 0x7004u)) !=
        0) {
      return -1;
    }
  }
  const size_t total = h35k_cosim_conversion_count(self->base.cosim);
  if (total > capacity) {
    return -1;
  }
  for (size_t i = 0u; i < total; i++) {
    int64_t at = 0;
    int channel = 0;
    int16_t word = 0;
    if (h35k_cosim_conversion(self->base.cosim, i, &at, &channel, &word) != 0 || at < start ||
        at - start >= 832) {
      return -1;
    }
    conversions[i] = (h35k_da_conversion){(uint16_t)(at - start), (uint8_t)channel, word};
  }
  *count = total;
  h35k_cosim_clear_conversions(self->base.cosim);
  return 0;
}

static int shift_mix(void *instance, int16_t wet[2], int16_t dry[2]) {
  shift_firmware *self = instance;
  if (h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback[0], &self->feedback[1]) !=
      0) {
    return -1;
  }
  memcpy(wet, self->base.wet, sizeof self->base.wet);
  memcpy(dry, self->base.dry, sizeof self->base.dry);
  return 0;
}

static void shift_close(void *instance) {
  shift_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->dsp3);
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

static const unsigned char k_dual_nrpn[H35K_DUALSHIFT_KNOBS] = {0, 1, 2, 3, 4,  5,
                                                                6, 7, 8, 9, 10, 11};
static const uint16_t k_dual_address[H35K_DUALSHIFT_KNOBS] = {0x706Eu, 0x7076u, 0x709Eu, 0x70A6u,
                                                              0x7046u, 0x7056u, 0x704Eu, 0x705Eu,
                                                              0x70BEu, 0x70C0u, 0x70C2u, 0x70CAu};

static const shift_spec k_dualshift_spec = {
    .effect = &h35k_effect_dualshift,
    .boot_program = 102,
    .mode = H35K_SHIFT_CORE_MODE_DUAL,
    .rest_pc1 = 0x09C4u,
    .rest_pc2 = 0x09C7u,
    .dsp3_start_pc = 0x0844u,
    .dsp3_end_pc = 0x0875u,
    .nrpn = k_dual_nrpn,
    .address = k_dual_address,
    .factory = h35k_factory_102,
    .factory_count = H35K_FACTORY_COUNT(102),
    .sustain_knob = H35K_DUALSHIFT_SUSTAIN,
};

static void *dualshift_open(void) { return shift_open(&k_dualshift_spec); }

const h35k_firmware_ops h35k_firmware_dualshift = {
    .effect = &h35k_effect_dualshift,
    .open = dualshift_open,
    .restart = shift_restart,
    .defaults = shift_defaults,
    .factory = shift_factory,
    .load_program = shift_load_program,
    .set_knob = shift_set_knob,
    .words = shift_words_dual,
    .conversions = shift_conversions,
    .mix = shift_mix,
    .close = shift_close,
};

static const shift_spec k_layeredshift_spec = {
    .effect = &h35k_effect_layeredshift,
    .boot_program = 101,
    .mode = H35K_SHIFT_CORE_MODE_LAYERED,
    .rest_pc1 = 0x09C4u,
    .rest_pc2 = 0x09C7u,
    .dsp3_start_pc = 0x0844u,
    .dsp3_end_pc = 0x0875u,
    .nrpn = k_dual_nrpn,
    .address = k_dual_address,
    .factory = h35k_factory_101,
    .factory_count = H35K_FACTORY_COUNT(101),
    .sustain_knob = H35K_LAYEREDSHIFT_SUSTAIN,
};

static void *layeredshift_open(void) { return shift_open(&k_layeredshift_spec); }

const h35k_firmware_ops h35k_firmware_layeredshift = {
    .effect = &h35k_effect_layeredshift,
    .open = layeredshift_open,
    .restart = shift_restart,
    .defaults = shift_defaults,
    .factory = shift_factory,
    .load_program = shift_load_program,
    .set_knob = shift_set_knob,
    .words = shift_words_dual,
    .conversions = shift_conversions,
    .mix = shift_mix,
    .close = shift_close,
};

static int shift_words_stereo(void *instance, int16_t *words) {
  shift_firmware *self = instance;
  if (h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback[0], &self->feedback[1]) !=
      0) {
    return -1;
  }
  words[0] = h35k_firmware_read_s16(self->base.cosim, 0x70DCu);
  words[1] = h35k_firmware_read_s16(self->base.cosim, 0x713Eu);
  words[2] = (int16_t)h35k_cosim_synth_word(self->base.cosim, 1);
  words[3] = h35k_firmware_read_s16(self->base.cosim, 0x7162u);
  const int16_t high = h35k_firmware_read_s16(self->base.cosim, 0x70C0u);
  for (unsigned i = 0u; i < 5u; i++) {
    words[4u + i] =
        high < 4 ? h35k_firmware_read_s16(self->base.cosim, (uint16_t)(0x7120u + 2u * i)) : 0;
  }
  words[9] = h35k_firmware_read_s16(self->base.cosim, 0x712Eu);
  words[10] = h35k_firmware_read_s16(self->base.cosim, 0x7130u);
  words[11] = h35k_firmware_read_s16(self->base.cosim, 0x7136u);
  words[12] = h35k_firmware_read_s16(self->base.cosim, 0x713Cu);
  words[13] = h35k_firmware_read_s16(self->base.cosim, 0x70C8u) != 0 ? 1 : 0;
  words[14] = self->base.dry[0];
  words[15] = self->base.wet[0];
  words[16] = self->base.dry[1];
  words[17] = self->base.wet[1];
  words[18] = self->feedback[0];
  return 0;
}

static const unsigned char k_stereo_nrpn[H35K_STEREOSHIFT_KNOBS] = {0, 1, 6, 7, 8, 9, 10, 11};
static const uint16_t k_stereo_address[H35K_STEREOSHIFT_KNOBS] = {
    0x7066u, 0x7096u, 0x704Eu, 0x705Eu, 0x70BEu, 0x70C0u, 0x70C2u, 0x70C8u};

static const shift_spec k_stereoshift_spec = {
    .effect = &h35k_effect_stereoshift,
    .boot_program = 103,
    .mode = H35K_SHIFT_CORE_MODE_STEREO,
    .rest_pc1 = 0x09C4u,
    .rest_pc2 = 0x09C7u,
    .dsp3_start_pc = 0x082Eu,
    .dsp3_end_pc = 0x0852u,
    .nrpn = k_stereo_nrpn,
    .address = k_stereo_address,
    .factory = h35k_factory_103,
    .factory_count = H35K_FACTORY_COUNT(103),
    .sustain_knob = H35K_STEREOSHIFT_DEGLITCH_MODE,
};

static void *stereoshift_open(void) { return shift_open(&k_stereoshift_spec); }

const h35k_firmware_ops h35k_firmware_stereoshift = {
    .effect = &h35k_effect_stereoshift,
    .open = stereoshift_open,
    .restart = shift_restart,
    .defaults = shift_defaults,
    .factory = shift_factory,
    .load_program = shift_load_program,
    .set_knob = shift_set_knob,
    .words = shift_words_stereo,
    .conversions = shift_conversions,
    .mix = shift_mix,
    .close = shift_close,
};

static int shift_words_reverse(void *instance, int16_t *words) {
  shift_firmware *self = instance;
  if (h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback[0], &self->feedback[1]) !=
      0) {
    return -1;
  }
  words[0] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 1, 0x42);
  words[1] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 2, 0x42);
  words[2] = (int16_t)h35k_cosim_mailbox(self->base.cosim, 0);
  words[3] = (int16_t)h35k_cosim_mailbox(self->base.cosim, 2);
  words[4] = h35k_firmware_read_s16(self->base.cosim, 0x70CAu) != 0 ? 1 : 0;
  words[5] = (int16_t)h35k_cosim_synth_word(self->base.cosim, 0);
  words[6] = (int16_t)h35k_cosim_synth_word(self->base.cosim, 1);
  words[7] = self->base.dry[0];
  words[8] = self->base.wet[0];
  words[9] = self->base.dry[1];
  words[10] = self->base.wet[1];
  words[11] = self->feedback[0];
  words[12] = self->feedback[1];
  return 0;
}

static const unsigned char k_reverse_nrpn[H35K_REVERSESHIFT_KNOBS] = {0, 1, 2, 3, 4, 5, 6, 7, 11};
static const uint16_t k_reverse_address[H35K_REVERSESHIFT_KNOBS] = {
    0x706Eu, 0x7076u, 0x709Eu, 0x70A6u, 0x7046u, 0x70AEu, 0x704Eu, 0x70B6u, 0x70CAu};

static const shift_spec k_reverseshift_spec = {
    .effect = &h35k_effect_reverseshift,
    .boot_program = 104,
    .mode = H35K_SHIFT_CORE_MODE_REVERSE,
    .rest_pc1 = 0x0901u,
    .rest_pc2 = 0x0902u,
    .dsp3_start_pc = 0u,
    .dsp3_end_pc = 0u,
    .nrpn = k_reverse_nrpn,
    .address = k_reverse_address,
    .factory = h35k_factory_104,
    .factory_count = H35K_FACTORY_COUNT(104),
    .sustain_knob = H35K_REVERSESHIFT_SUSTAIN,
};

static void *reverseshift_open(void) { return shift_open(&k_reverseshift_spec); }

const h35k_firmware_ops h35k_firmware_reverseshift = {
    .effect = &h35k_effect_reverseshift,
    .open = reverseshift_open,
    .restart = shift_restart,
    .defaults = shift_defaults,
    .factory = shift_factory,
    .load_program = shift_load_program,
    .set_knob = shift_set_knob,
    .words = shift_words_reverse,
    .conversions = shift_conversions,
    .mix = shift_mix,
    .close = shift_close,
};

static int shift_words_diatonic(void *instance, int16_t *words) {
  shift_firmware *self = instance;
  /* Re-evaluate $1EB7 at clean rest (mailbox = 0) so Low/High Note mailbox
   * writes do not inject a synthetic input pitch into setup vectors. */
  h35k_cosim_set_mailbox(self->base.cosim, 0, 0u);
  h35k_cosim_set_mailbox(self->base.cosim, 2, 0u);
  if (h35k_cosim_nrpn(self->base.cosim, 4, h35k_firmware_read_s16(self->base.cosim, 0x7004u)) !=
          0 ||
      h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback[0], &self->feedback[1]) !=
          0) {
    return -1;
  }
  words[0] = h35k_firmware_read_s16(self->base.cosim, 0x70DCu);
  words[1] = h35k_firmware_read_s16(self->base.cosim, 0x713Eu);
  words[2] = (int16_t)h35k_cosim_synth_word(self->base.cosim, 0);
  words[3] = (int16_t)h35k_cosim_synth_word(self->base.cosim, 1);
  words[4] = h35k_firmware_read_s16(self->base.cosim, 0x7162u);
  const int16_t high = h35k_firmware_read_s16(self->base.cosim, 0x70C0u);
  for (unsigned i = 0u; i < 5u; i++) {
    words[5u + i] =
        high < 4 ? h35k_firmware_read_s16(self->base.cosim, (uint16_t)(0x7120u + 2u * i)) : 0;
  }
  words[10] = h35k_firmware_read_s16(self->base.cosim, 0x712Eu);
  words[11] = h35k_firmware_read_s16(self->base.cosim, 0x7130u);
  words[12] = h35k_firmware_read_s16(self->base.cosim, 0x7136u);
  words[13] = h35k_firmware_read_s16(self->base.cosim, 0x713Cu);
  words[14] = h35k_firmware_read_s16(self->base.cosim, 0x7004u);
  words[15] = h35k_firmware_read_s16(self->base.cosim, 0x7000u);
  words[16] = h35k_firmware_read_s16(self->base.cosim, 0x7002u);
  words[17] = h35k_firmware_read_s16(self->base.cosim, 0x70CCu) != 0 ? 1 : 0;
  for (unsigned i = 0u; i < 12u; i++) {
    words[18u + i] = h35k_firmware_read_s16(self->base.cosim, (uint16_t)(0x7016u + 2u * i));
    words[30u + i] = h35k_firmware_read_s16(self->base.cosim, (uint16_t)(0x702Eu + 2u * i));
  }
  words[42] = self->base.dry[0];
  words[43] = self->base.wet[0];
  words[44] = self->base.dry[1];
  words[45] = self->base.wet[1];
  words[46] = self->feedback[0];
  words[47] = self->feedback[1];
  return 0;
}

static const unsigned char k_diatonic_nrpn[H35K_DIATONICSHIFT_KNOBS] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17,
    18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35};
static const uint16_t k_diatonic_address[H35K_DIATONICSHIFT_KNOBS] = {
    0x706Eu, 0x7076u, 0x709Eu, 0x70A6u, 0x7004u, 0x7000u, 0x7002u, 0x705Eu, 0x70BEu,
    0x70C0u, 0x70C2u, 0x7016u, 0x7018u, 0x701Au, 0x701Cu, 0x701Eu, 0x7020u, 0x7022u,
    0x7024u, 0x7026u, 0x7028u, 0x702Au, 0x702Cu, 0x702Eu, 0x7030u, 0x7032u, 0x7034u,
    0x7036u, 0x7038u, 0x703Au, 0x703Cu, 0x703Eu, 0x7040u, 0x7042u, 0x7044u, 0x70CCu};

static const shift_spec k_diatonicshift_spec = {
    .effect = &h35k_effect_diatonicshift,
    .boot_program = 100,
    .mode = H35K_SHIFT_CORE_MODE_DIATONIC,
    .rest_pc1 = 0x09C4u,
    .rest_pc2 = 0x09C7u,
    .dsp3_start_pc = 0x0832u,
    .dsp3_end_pc = 0x082Eu,
    .nrpn = k_diatonic_nrpn,
    .address = k_diatonic_address,
    .factory = h35k_factory_100,
    .factory_count = H35K_FACTORY_COUNT(100),
    .sustain_knob = H35K_DIATONICSHIFT_QUANTIZE,
};

static void *diatonicshift_open(void) { return shift_open(&k_diatonicshift_spec); }

const h35k_firmware_ops h35k_firmware_diatonicshift = {
    .effect = &h35k_effect_diatonicshift,
    .open = diatonicshift_open,
    .restart = shift_restart,
    .defaults = shift_defaults,
    .factory = shift_factory,
    .load_program = shift_load_program,
    .set_knob = shift_set_knob,
    .words = shift_words_diatonic,
    .conversions = shift_conversions,
    .mix = shift_mix,
    .close = shift_close,
};
