/* Stutter's recorder uses atomic parameter delivery and a deterministic PRNG
 * seed. It bypasses the swapped softkey stubs at $04BD..$04FF and runs DSP3
 * searches ($0012/$7012) separately on clean delay audio at each splice prefix.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_stutter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STUTTER_BOOT_FRAMES (44100 * 5)
#define STUTTER_REST_MAX 200000
#define STUTTER_BIO_PHASE 90

typedef struct {
  h35k_firmware_base base;
  h35k_cosim *dsp3;
  int dsp3_done;
  int dsp3_failed;
  int audio_ready;
  int was_compute[2];
  int16_t feedback;
  int32_t trigger[4];
} stutter_firmware;

/* Each knob's NRPN, in effect order; the four analog Levels are 9..12. */
static unsigned stutter_nrpn(unsigned knob) { return knob < 9u ? knob : knob + 4u; }

/* Each knob's page word, in effect order; the triggers keep none. */
static const uint16_t k_address[H35K_STUTTER_KNOBS] = {
    0,       0,       0,       0,       0x70CEu, 0x70C8u, 0x7124u, 0x704Au, 0x7052u, 0x7004u,
    0x7014u, 0x700Cu, 0x701Cu, 0x70FCu, 0x70FEu, 0x7100u, 0x7102u, 0x7104u, 0x7106u, 0x7108u,
    0x710Au, 0x7026u, 0x7032u, 0x7036u, 0x7042u, 0x705Au, 0x7062u, 0x710Cu, 0x710Eu, 0x7110u,
    0x7112u, 0x7114u, 0x7116u, 0x7118u, 0x711Au, 0x711Cu, 0x711Eu, 0x707Eu, 0x7080u, 0x7082u};

static h35k_cosim *stutter_boot_one(int to_dsp_rest) {
  h35k_cosim *cosim =
      h35k_firmware_boot_one(STUTTER_BOOT_FRAMES, 112, STUTTER_BIO_PHASE, 64,
                             to_dsp_rest != 0 ? STUTTER_REST_MAX : 0, 0x083Au, 0x083Bu, 0);
  if (cosim == NULL) {
    return NULL;
  }
  /* Patch the seven NRPN softkey-refresh calls in ROM2 page 0x30000 to RTS so
   * MIDI edits execute only the front-panel knob handlers without the swapped
   * LCD softkey side effects (Trigger 1 toggling Auto, Speed firing Trigger 3,
   * Program firing Trigger 4). */
  static const size_t k_nrpn_stubs[7] = {0x04BDu, 0x04C8u, 0x04D3u, 0x04DEu,
                                         0x04E9u, 0x04F4u, 0x04FFu};
  for (size_t i = 0; i < 7u; i++) {
    if (h35k_cosim_patch_rom_byte(cosim, 1, 0x30000u + k_nrpn_stubs[i], 0x17u, 0x39u) != 0) {
      fprintf(stderr, "stutter: unexpected MIDI softkey refresh at $%04zX\n", k_nrpn_stubs[i]);
      h35k_cosim_destroy(cosim);
      return NULL;
    }
  }
  h35k_cosim_set_atomic_host(cosim, 1);
  return cosim;
}

static void stutter_dsp3_hook(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  if (dsp != 3) {
    return;
  }
  stutter_firmware *self = user;
  if (pc == 0x08A8u && (int16_t)h35k_cosim_dsp_data(self->dsp3, 3, 0x00) < 0) {
    h35k_cosim_set_dsp_pc(self->dsp3, 3, 0x08C7u);
  } else if (pc == 0x0872u) {
    self->dsp3_done = 1;
    h35k_cosim_set_dsp_freeze(self->dsp3, 7u);
  }
}

static void stutter_run_dsp3_deglitch(stutter_firmware *self, int side) {
  if (self->dsp3 == NULL) {
    return;
  }

  h35k_cosim_copy_delay(self->dsp3, self->base.cosim);
  const uint16_t write_ptr = h35k_cosim_dsp_data(self->base.cosim, 2, 0x11);
  const uint16_t offset =
      (uint16_t)h35k_firmware_read_s16(self->base.cosim, side == 0 ? 0x719Au : 0x719Cu);

  for (int addr = 0x0C08; addr < 0x1000; addr++) {
    h35k_cosim_set_dsp_program(self->dsp3, 3, addr, 0u);
  }
  for (unsigned i = 0u; i < 5u; i++) {
    h35k_cosim_set_dsp_data(
        self->dsp3, 3, (int)(0x28u + i),
        (uint16_t)h35k_firmware_read_s16(self->base.cosim, (uint16_t)(0x7184u + 2u * i)));
  }
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x0A, (uint16_t)(write_ptr + offset));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x21,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x7190u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x22,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x7192u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x23,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x7194u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x24,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x7196u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x26,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x71A2u));
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x2D,
                          (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x7084u));
  const int mailbox = side == 0 ? 0 : 2;
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x1E,
                          (uint16_t)h35k_cosim_mailbox(self->base.cosim, mailbox));

  self->dsp3_done = 0;
  h35k_cosim_set_dsp_pc(self->dsp3, 3, 0x0841u);
  h35k_cosim_set_dsp_freeze(self->dsp3, 3u);
  for (int f = 0; f < 10000 && !self->dsp3_done; f++) {
    if (h35k_firmware_run_silence(self->dsp3, 1) != 0) {
      break;
    }
  }
  if (!self->dsp3_done) {
    fprintf(stderr, "stutter: isolated DSP3 did not finish (side %d, PC $%04X)\n", side,
            h35k_cosim_dsp_pc(self->dsp3, 3));
    self->dsp3_failed = 1;
    return;
  }
  h35k_cosim_set_mailbox(self->base.cosim, mailbox, h35k_cosim_dsp_data(self->dsp3, 3, 0x1E));
}

static void stutter_cosim_dsp_hook(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  stutter_firmware *self = user;
  if (dsp == 1) {
    if (pc == 0x08CDu) {
      self->was_compute[1] = 1;
    } else if (pc == 0x083Du || pc == 0x093Eu) {
      self->was_compute[1] = 0;
    } else if (pc == 0x0834u && self->was_compute[1]) {
      self->was_compute[1] = 0;
      stutter_run_dsp3_deglitch(self, 1);
    }
  } else if (dsp == 2) {
    if (pc == 0x08C8u) {
      self->was_compute[0] = 1;
    } else if (pc == 0x083Cu || pc == 0x0949u) {
      self->was_compute[0] = 0;
    } else if (pc == 0x0833u && self->was_compute[0]) {
      self->was_compute[0] = 0;
      stutter_run_dsp3_deglitch(self, 0);
    }
  }
}

static int stutter_boot(stutter_firmware *self) {
  h35k_cosim_destroy(self->base.cosim);
  h35k_cosim_destroy(self->dsp3);
  self->base.cosim = stutter_boot_one(0);
  self->dsp3 = NULL;
  self->audio_ready = 0;
  self->dsp3_failed = 0;
  memset(self->was_compute, 0, sizeof self->was_compute);
  self->base.mdac_scanned = 0;
  memset(self->trigger, 0, sizeof self->trigger);
  if (self->base.cosim == NULL) {
    return -1;
  }
  return h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback, NULL);
}

static int stutter_ensure_audio_mode(stutter_firmware *self) {
  if (self->audio_ready != 0) {
    return 0;
  }
  h35k_cosim_destroy(self->base.cosim);
  h35k_cosim_destroy(self->dsp3);
  self->base.cosim = stutter_boot_one(1);
  self->dsp3 = stutter_boot_one(1);
  self->base.mdac_scanned = 0;
  memset(self->trigger, 0, sizeof self->trigger);
  if (self->base.cosim == NULL || self->dsp3 == NULL) {
    return -1;
  }
  h35k_cosim_set_dsp_freeze(self->dsp3, 7u);
  for (int addr = 0x3B; addr <= 0x3E; ++addr) {
    h35k_cosim_set_dsp_data(self->dsp3, 3, addr, 0u);
  }
  h35k_cosim_set_dsp_hook(self->dsp3, stutter_dsp3_hook, self);

  h35k_cosim_set_dsp_freeze(self->base.cosim, 4u);
  h35k_cosim_reset_da_phase(self->base.cosim);
  /* Clear boot-PROM leftover words in D_OUT0/D_OUT1 and align both channels'
   * initial splice length cleanly to $71B2. */
  const uint16_t init_splice = (uint16_t)h35k_firmware_read_s16(self->base.cosim, 0x71B2u);
  h35k_cosim_set_dsp_data(self->base.cosim, 1, 0, 0u);
  h35k_cosim_set_dsp_data(self->base.cosim, 1, 1, 0u);
  h35k_cosim_set_dsp_data(self->base.cosim, 2, 0, 0u);
  h35k_cosim_set_dsp_data(self->base.cosim, 2, 1, 0u);
  h35k_cosim_set_dsp_data(self->base.cosim, 1, 0x10, init_splice);
  h35k_cosim_set_dsp_data(self->base.cosim, 2, 0x10, init_splice);
  h35k_cosim_set_mailbox(self->base.cosim, 0, init_splice);
  h35k_cosim_set_mailbox(self->base.cosim, 2, init_splice);
  /* Reset sequencer to index 0 with a full period and set clean PRNG seed. */
  if (h35k_cosim_nrpn(self->base.cosim, 4, 0) != 0) {
    return -1;
  }
  h35k_cosim_set_lfsr(self->base.cosim, 0x01u, 0x00u, 0x00u);
  h35k_cosim_set_dsp_hook(self->base.cosim, stutter_cosim_dsp_hook, self);
  h35k_cosim_clear_conversions(self->base.cosim);
  self->audio_ready = 1;
  return h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback, NULL);
}

static int stutter_knob_value(const stutter_firmware *self, unsigned knob) {
  if (knob < 4u) {
    return (int)self->trigger[knob];
  }
  return knob < H35K_STUTTER_KNOBS ? h35k_firmware_read_s16(self->base.cosim, k_address[knob]) : 0;
}

/* cppcheck-suppress constParameterCallback */
static int stutter_defaults(void *instance, int32_t *values) {
  const stutter_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_STUTTER_KNOBS; knob++) {
    const h35k_knob *record = &h35k_effect_stutter.knob[knob];
    values[knob] = h35k_knob_snap(record, h35k_knob_clamp(record, stutter_knob_value(self, knob)));
  }
  return 0;
}

static int stutter_restart(void *instance) { return stutter_boot(instance); }

static void *stutter_open(void) {
  stutter_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (stutter_boot(self) != 0) {
    fprintf(stderr, "stutter: the firmware did not reach program 112's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int stutter_set_knob(void *instance, unsigned knob, int value) {
  stutter_firmware *self = instance;
  if (h35k_cosim_nrpn(self->base.cosim, (int)stutter_nrpn(knob), value) != 0) {
    return -1;
  }
  if (knob < 4u) {
    self->trigger[knob] = value;
  }
  return stutter_knob_value(self, knob) == value
             ? h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback, NULL)
             : -1;
}

static int stutter_words(void *instance, int16_t *words) {
  stutter_firmware *self = instance;
  if (h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback, NULL) != 0) {
    return -1;
  }
  words[0] = h35k_firmware_read_s16(self->base.cosim, 0x7094u);
  words[1] = h35k_firmware_read_s16(self->base.cosim, 0x7090u);
  words[2] = h35k_firmware_read_s16(self->base.cosim, 0x708Eu);
  words[3] = h35k_firmware_read_s16(self->base.cosim, 0x7024u);
  words[4] = (int16_t)h35k_cosim_synth_word(self->base.cosim, 0);
  words[5] = (int16_t)h35k_cosim_synth_word(self->base.cosim, 1);
  words[6] = h35k_firmware_read_s16(self->base.cosim, 0x71B2u);
  const int16_t high = h35k_firmware_read_s16(self->base.cosim, 0x7080u);
  for (unsigned i = 0u; i < 5u; i++) {
    words[7u + i] =
        high < 4 ? h35k_firmware_read_s16(self->base.cosim, (uint16_t)(0x7184u + 2u * i)) : 0;
  }
  words[12] = h35k_firmware_read_s16(self->base.cosim, 0x7190u);
  words[13] = h35k_firmware_read_s16(self->base.cosim, 0x7192u);
  words[14] = h35k_firmware_read_s16(self->base.cosim, 0x7194u);
  words[15] = h35k_firmware_read_s16(self->base.cosim, 0x71A2u);
  words[16] = self->base.dry[0];
  words[17] = self->base.wet[0];
  words[18] = self->base.dry[1];
  words[19] = self->base.wet[1];
  words[20] = self->feedback;
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned stutter_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(112);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_112[i];
  }
  return count;
}

static int stutter_load_program(void *instance, int program, int32_t *values) {
  stutter_firmware *self = instance;
  memset(self->trigger, 0, sizeof self->trigger);
  h35k_cosim_set_dsp_hook(self->base.cosim, NULL, NULL);
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  (void)stutter_defaults(self, values);
  return stutter_boot(self);
}

static int stutter_conversions(void *instance, int16_t left, int16_t right,
                               h35k_da_conversion *conversions, size_t capacity, size_t *count) {
  stutter_firmware *self = instance;
  if (stutter_ensure_audio_mode(self) != 0) {
    return -1;
  }
  const int64_t start = (int64_t)h35k_cosim_sample_index(self->base.cosim) * 832;
  int16_t out[2];
  if (h35k_cosim_run(self->base.cosim, &left, &right, &out[0], &out[1], 1) != 0 ||
      self->dsp3_failed != 0) {
    return -1;
  }
  const size_t total = h35k_cosim_conversion_count(self->base.cosim);
  if (total > capacity) {
    return -1;
  }
  for (size_t i = 0; i < total; i++) {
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

static int stutter_mix(void *instance, int16_t wet[2], int16_t dry[2]) {
  stutter_firmware *self = instance;
  if (h35k_firmware_refresh_mdac_feedback(&self->base, &self->feedback, NULL) != 0) {
    return -1;
  }
  memcpy(wet, self->base.wet, sizeof self->base.wet);
  memcpy(dry, self->base.dry, sizeof self->base.dry);
  return 0;
}

static void stutter_close(void *instance) {
  stutter_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->dsp3);
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_stutter = {
    .effect = &h35k_effect_stutter,
    .open = stutter_open,
    .restart = stutter_restart,
    .defaults = stutter_defaults,
    .factory = stutter_factory,
    .load_program = stutter_load_program,
    .set_knob = stutter_set_knob,
    .words = stutter_words,
    .conversions = stutter_conversions,
    .mix = stutter_mix,
    .close = stutter_close,
};
