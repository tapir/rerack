/* Multi-Shift as the firmware runs it: the main board runs real 6809 + DSP1 +
 * DSP2 with atomic parameter delivery and DSP3 frozen (eliminating hardware
 * delay-bus contention and 5 MHz cycle jitter). At each splice boundary where
 * Deglitch is enabled, a second board runs real DSP3 ($0B6F..$0B4B) in
 * isolation on the clean decimated delay stretch and writes real DSP3's
 * chosen splice length to the side's mailbox.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_multishift.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MULTISHIFT_BOOT_FRAMES (44100 * 5)
#define MULTISHIFT_REST_MAX 200000
#define MULTISHIFT_BIO_PHASE 90
#define MULTISHIFT_DSP_WORDS 26u
#define MULTISHIFT_DSP3_SPLICE_LIMIT 1920
/* Frames the isolated search may take; factory program 616 needs 1,267. */
#define MULTISHIFT_DSP3_FRAMES 10000

typedef struct {
  h35k_firmware_base base;
  h35k_cosim *dsp3;
  int dsp3_done;
  int dsp3_inited;
} multishift_firmware;

static const uint16_t k_address[H35K_MULTISHIFT_KNOBS] = {
    0x70A6u, 0x7010u, 0x7018u, 0x70AAu, 0x7014u, 0x701Cu, 0x7000u, 0x7038u, 0x703Eu,
    0x7096u, 0x7098u, 0x709Au, 0x709Cu, 0x7086u, 0x7088u, 0x708Au, 0x708Cu, 0x7042u,
    0x7046u, 0x7076u, 0x707Au, 0x704Au, 0x704Eu, 0x707Eu, 0x7082u, 0x7060u, 0x706Au,
    0x7072u, 0x7020u, 0x705Eu, 0x7062u, 0x706Eu, 0x7024u};

static const unsigned char k_nrpn[H35K_MULTISHIFT_KNOBS] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  13, 14, 15, 16, 17, 18, 19, 20,
    21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36};

static h35k_cosim *multishift_boot_one(void) {
  h35k_cosim *cosim = h35k_firmware_boot_one(MULTISHIFT_BOOT_FRAMES, 116, MULTISHIFT_BIO_PHASE, 64,
                                             MULTISHIFT_REST_MAX, 0x089Cu, 0x089Bu, 0);
  if (cosim != NULL) {
    h35k_cosim_set_atomic_host(cosim, 1);
  }
  return cosim;
}

static int multishift_knob_value(const multishift_firmware *self, unsigned knob) {
  return (int16_t)h35k_firmware_read_word(self->base.cosim, k_address[knob]);
}

/* cppcheck-suppress constParameterCallback */
static int multishift_defaults(void *instance, int32_t *values) {
  const multishift_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_MULTISHIFT_KNOBS; knob++) {
    values[knob] =
        h35k_knob_clamp(&h35k_effect_multishift.knob[knob], multishift_knob_value(self, knob));
  }
  return 0;
}

static int multishift_boot(multishift_firmware *self) {
  h35k_cosim_destroy(self->base.cosim);
  h35k_cosim_destroy(self->dsp3);
  self->base.cosim = multishift_boot_one();
  self->dsp3 = NULL;
  self->dsp3_inited = 0;
  self->base.mdac_scanned = 0u;
  if (self->base.cosim == NULL) {
    return -1;
  }
  return h35k_firmware_refresh_mdac(&self->base);
}

static int multishift_restart(void *instance) {
  multishift_firmware *self = instance;
  return multishift_boot(self);
}

static void *multishift_open(void) {
  multishift_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (multishift_boot(self) != 0) {
    fprintf(stderr, "multishift: the firmware did not reach program 116's rest state\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  return self;
}

static int multishift_set_knob(void *instance, unsigned knob, int value) {
  multishift_firmware *self = instance;
  if (h35k_cosim_nrpn(self->base.cosim, (int)k_nrpn[knob], value) != 0) {
    return -1;
  }
  return multishift_knob_value(self, knob) == value ? h35k_firmware_refresh_mdac(&self->base) : -1;
}

static int multishift_words(void *instance, int16_t *words) {
  multishift_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  for (unsigned i = 0; i < MULTISHIFT_DSP_WORDS; i++) {
    words[i] = (int16_t)h35k_cosim_dsp_data(self->base.cosim, 1, (int)(0x50u + i));
  }
  words[MULTISHIFT_DSP_WORDS] = self->base.dry[0];
  words[MULTISHIFT_DSP_WORDS + 1u] = self->base.wet[0];
  words[MULTISHIFT_DSP_WORDS + 2u] = self->base.dry[1];
  words[MULTISHIFT_DSP_WORDS + 3u] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned multishift_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(116);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_116[i];
  }
  return count;
}

static int multishift_load_program(void *instance, int program, int32_t *values) {
  multishift_firmware *self = instance;
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  (void)multishift_defaults(self, values);
  return multishift_restart(self);
}

static void multishift_dsp3_hook(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  if (dsp == 3 && pc == 0x08C3u) {
    multishift_firmware *self = user;
    self->dsp3_done = 1;
  }
}

static int multishift_ensure_audio_mode(multishift_firmware *self) {
  if (self->dsp3_inited != 0) {
    return 0;
  }
  self->dsp3 = multishift_boot_one();
  if (self->dsp3 == NULL) {
    return -1;
  }
  h35k_cosim_set_dsp_freeze(self->base.cosim, 4u); /* freeze DSP3 on main synthesis board */
  h35k_cosim_set_dsp_freeze(self->dsp3, 3u);  /* freeze DSP1+DSP2 on isolated deglitch board */
  h35k_cosim_set_dsp_hook(self->dsp3, multishift_dsp3_hook, self);
  self->dsp3_inited = 1;
  return 0;
}

/* Runs real TMS32010 DSP3 ($08B9..$08C3: $0A99 collection + $0B6F..$0B4B
 * correlation) on a snapshot of the main board's delay memory. */
static int multishift_run_real_dsp3_deglitch(multishift_firmware *self, uint16_t write_pos,
                                             uint16_t low, uint16_t high, int hit_low,
                                             int16_t splice, int16_t shortest, uint16_t *best) {
  const int16_t span = (int16_t)(((splice >> 2) & ~0x1F) + 0x20);
  const unsigned total = (uint16_t)((uint32_t)((int32_t)splice + span) >> 2);

  h35k_cosim_copy_delay(self->dsp3, self->base.cosim);
  for (unsigned addr = 0x0D80u; addr <= 0x0FFFu; addr++) {
    h35k_cosim_set_dsp_program(self->dsp3, 3, (int)addr, 0u);
  }

  uint16_t anchor;
  uint16_t target;
  if (hit_low != 0 && low >= (uint16_t)span) {
    anchor = (uint16_t)(low - span);
    target = 0xFFFFu;
  } else if (hit_low == 0) {
    anchor = high;
    target = 0u;
  } else {
    anchor = (uint16_t)(total * 4u);
    target = 0u;
  }

  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x5D, write_pos);
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x5F, anchor);
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x61, target);
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x65, (uint16_t)span);
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x6B, (uint16_t)shortest);
  h35k_cosim_set_dsp_data(self->dsp3, 3, 0x6C, (uint16_t)splice);
  h35k_cosim_set_dsp_pc(self->dsp3, 3, 0x08B9u);

  self->dsp3_done = 0;
  for (int guard = 0; guard < MULTISHIFT_DSP3_FRAMES && self->dsp3_done == 0; guard++) {
    if (h35k_firmware_run_silence(self->dsp3, 1) != 0) {
      return -1;
    }
  }
  if (self->dsp3_done == 0) {
    fprintf(stderr, "multishift: isolated DSP3 did not finish ($%04X)\n",
            h35k_cosim_dsp_pc(self->dsp3, 3));
    return -1;
  }
  *best = h35k_cosim_dsp_data(self->dsp3, 3, 0x72);
  return 0;
}

static int multishift_prepare_side_splice(multishift_firmware *self, unsigned side) {
  const int dsp = (int)side + 1;
  const int mailbox = side == 0u ? 0 : 2;
  const int16_t splice =
      (int16_t)h35k_firmware_read_word(self->base.cosim, side == 0u ? 0x70B6u : 0x70BAu);
  const int16_t shortest =
      (int16_t)h35k_firmware_read_word(self->base.cosim, side == 0u ? 0x70BEu : 0x70C0u);
  const int16_t deglitch =
      (int16_t)h35k_firmware_read_word(self->base.cosim, side == 0u ? 0x713Eu : 0x7142u);

  if (deglitch == 0 || splice > MULTISHIFT_DSP3_SPLICE_LIMIT) {
    h35k_cosim_set_mailbox(self->base.cosim, mailbox, (uint16_t)splice);
    return 0;
  }

  const uint16_t pc = h35k_cosim_dsp_pc(self->base.cosim, dsp);
  if (pc == (side == 0u ? 0x089Cu : 0x089Bu)) {
    return 0;
  }
  const int16_t dist = (int16_t)h35k_cosim_dsp_data(self->base.cosim, dsp, 0x1C);
  const uint16_t frac = h35k_cosim_dsp_data(self->base.cosim, dsp, 0x1B);
  const int16_t rate = (int16_t)h35k_cosim_dsp_data(self->base.cosim, dsp, (int)(0x50u + side));
  const uint16_t low = h35k_cosim_dsp_data(self->base.cosim, dsp, (int)(0x52u + side));
  const uint16_t high = h35k_cosim_dsp_data(self->base.cosim, dsp, (int)(0x54u + side));
  const int32_t tap_acc = (int32_t)dist * 32768 + (int32_t)rate * 16 + frac;
  const uint16_t next_dist = (uint16_t)((uint32_t)tap_acc >> 15);
  if (next_dist <= low || next_dist >= high) {
    const uint16_t prev_write =
        h35k_cosim_dsp_data(self->base.cosim, dsp, side == 0u ? 0x1D : 0x12);
    uint16_t best;
    if (multishift_run_real_dsp3_deglitch(self, prev_write, low, high, next_dist <= low, splice,
                                          shortest, &best) != 0) {
      return -1;
    }
    h35k_cosim_set_mailbox(self->base.cosim, mailbox, best);
  }
  return 0;
}

static int multishift_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                            int16_t *out_right) {
  multishift_firmware *self = instance;
  if (multishift_ensure_audio_mode(self) != 0 || multishift_prepare_side_splice(self, 0u) != 0 ||
      multishift_prepare_side_splice(self, 1u) != 0) {
    return -1;
  }
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void multishift_close(void *instance) {
  multishift_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->dsp3);
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_multishift = {
    .effect = &h35k_effect_multishift,
    .open = multishift_open,
    .restart = multishift_restart,
    .defaults = multishift_defaults,
    .factory = multishift_factory,
    .load_program = multishift_load_program,
    .set_knob = multishift_set_knob,
    .words = multishift_words,
    .frame = multishift_frame,
    .close = multishift_close,
};
