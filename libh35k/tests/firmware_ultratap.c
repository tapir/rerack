/* Ultra-Tap as the firmware runs it: program change 108 loads the $011x DSP
 * set, and every knob turn goes through the OS's own NRPN path and the page
 * conversions. Parameter writes land atomically between audio frames once at
 * rest, and the idle-loop LFSR step is frozen so random Quicksets draw cleanly.
 */
#include "h35k_cosim.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_ultratap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ULTRATAP_BOOT_FRAMES (44100 * 30)
#define ULTRATAP_ALIGN_SETTLED 16
#define ULTRATAP_ALIGN_MAX 200000
#define ULTRATAP_BIO_PHASE 90
#define ULTRATAP_DSP_WORDS 57u

typedef struct {
  h35k_firmware_base base;
  int32_t values[H35K_ULTRATAP_KNOBS];
} ultratap_firmware;

static const struct {
  uint8_t dsp;
  uint8_t addr;
} k_dsp_words[ULTRATAP_DSP_WORDS] = {
    {1u, 0x1Eu}, {1u, 0x1Fu}, {1u, 0x20u}, {1u, 0x21u}, {1u, 0x22u}, {1u, 0x23u}, {1u, 0x24u},
    {1u, 0x25u}, {1u, 0x26u}, {1u, 0x27u}, {1u, 0x28u}, {1u, 0x29u}, {1u, 0x32u}, {1u, 0x33u},
    {1u, 0x34u}, {1u, 0x35u}, {1u, 0x36u}, {1u, 0x37u}, {1u, 0x38u}, {1u, 0x39u}, {1u, 0x3Au},
    {1u, 0x3Bu}, {1u, 0x3Cu}, {1u, 0x3Du}, {1u, 0x40u}, {2u, 0x12u}, {2u, 0x13u}, {2u, 0x14u},
    {2u, 0x15u}, {2u, 0x16u}, {2u, 0x17u}, {2u, 0x18u}, {2u, 0x19u}, {2u, 0x1Au}, {2u, 0x1Bu},
    {2u, 0x1Cu}, {2u, 0x1Du}, {2u, 0x40u}, {2u, 0x41u}, {2u, 0x42u}, {3u, 0x1Eu}, {3u, 0x1Fu},
    {3u, 0x20u}, {3u, 0x21u}, {3u, 0x22u}, {3u, 0x23u}, {3u, 0x24u}, {3u, 0x25u}, {3u, 0x26u},
    {3u, 0x27u}, {3u, 0x28u}, {3u, 0x29u}, {3u, 0x3Cu}, {3u, 0x3Du}, {3u, 0x3Eu}, {3u, 0x3Fu},
    {3u, 0x40u},
};

static int ultratap_align_loop_heads(ultratap_firmware *self) {
  int settled = 0;

  for (int frame = 0; frame < ULTRATAP_ALIGN_MAX; frame++) {
    if (h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
      return -1;
    }
    if (h35k_cosim_dsp_pc(self->base.cosim, 1) == 0x088E &&
        h35k_cosim_dsp_pc(self->base.cosim, 2) == 0x088D &&
        h35k_cosim_dsp_pc(self->base.cosim, 3) == 0x0878) {
      if (++settled >= ULTRATAP_ALIGN_SETTLED) {
        return 0;
      }
    } else {
      settled = 0;
    }
  }
  return -1;
}

static uint16_t ultratap_knob_address(unsigned knob) {
  if (knob == H35K_ULTRATAP_LEFT_MIX) {
    return 0x7030u;
  }
  if (knob == H35K_ULTRATAP_RIGHT_MIX) {
    return 0x7038u;
  }
  if (knob == H35K_ULTRATAP_LENGTH) {
    return 0x706Cu;
  }
  if (knob == H35K_ULTRATAP_DIFFUSOR) {
    return 0x7058u;
  }
  if (knob == H35K_ULTRATAP_WIDTH) {
    return 0x7074u;
  }
  if (knob == H35K_ULTRATAP_STEREO) {
    return 0x7066u;
  }
  if (knob == H35K_ULTRATAP_SPACING) {
    return 0x7060u;
  }
  if (knob == H35K_ULTRATAP_WEIGHTS) {
    return 0x7062u;
  }
  if (knob == H35K_ULTRATAP_PANS) {
    return 0x7064u;
  }
  if (knob >= H35K_ULTRATAP_TAP_DELAY1 && knob <= H35K_ULTRATAP_TAP_DELAY12) {
    return (uint16_t)(0x7094u + 2u * (knob - H35K_ULTRATAP_TAP_DELAY1));
  }
  if (knob >= H35K_ULTRATAP_TAP_LEVEL1 && knob <= H35K_ULTRATAP_TAP_LEVEL12) {
    return (uint16_t)(0x70ACu + 2u * (knob - H35K_ULTRATAP_TAP_LEVEL1));
  }
  if (knob >= H35K_ULTRATAP_PAN1 && knob <= H35K_ULTRATAP_PAN12) {
    return (uint16_t)(0x707Cu + 2u * (knob - H35K_ULTRATAP_PAN1));
  }
  if (knob >= H35K_ULTRATAP_ALLPASS1 && knob <= H35K_ULTRATAP_ALLPASS4) {
    return (uint16_t)(0x70C4u + 2u * (knob - H35K_ULTRATAP_ALLPASS1));
  }
  if (knob == H35K_ULTRATAP_FEEDBACK) {
    return 0x70CCu;
  }
  return 0x70D4u;
}

static int ultratap_knob_applied(const ultratap_firmware *self, unsigned knob, int value) {
  const int firmware = knob == H35K_ULTRATAP_STEREO ? (value != 0 ? -1 : 0) : value;
  return (int16_t)h35k_firmware_read_word(self->base.cosim, ultratap_knob_address(knob)) ==
         (int16_t)firmware;
}

/* cppcheck-suppress constParameterCallback */
static int ultratap_defaults(void *instance, int32_t *values) {
  const ultratap_firmware *self = instance;
  for (unsigned knob = 0; knob < H35K_ULTRATAP_KNOBS; knob++) {
    const int16_t firmware =
        (int16_t)h35k_firmware_read_word(self->base.cosim, ultratap_knob_address(knob));
    values[knob] = knob == H35K_ULTRATAP_STEREO ? (firmware != 0 ? 1 : 0) : firmware;
  }
  return 0;
}

static int ultratap_boot(ultratap_firmware *self) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  config.instant_host_frame_io = 1;
  config.bio_phase = ULTRATAP_BIO_PHASE;
  h35k_cosim_destroy(self->base.cosim);
  self->base.cosim = h35k_cosim_create(&config);
  self->base.mdac_scanned = 0;
  if (self->base.cosim == NULL || h35k_cosim_boot(self->base.cosim, ULTRATAP_BOOT_FRAMES) != 0 ||
      h35k_cosim_load_program(self->base.cosim, 108) < 0 || ultratap_align_loop_heads(self) != 0) {
    return -1;
  }
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  h35k_cosim_set_lfsr(self->base.cosim, 0x6Bu, 0xF7u, 0xA3u);
  return h35k_firmware_refresh_mdac(&self->base);
}

static int ultratap_restart(void *instance) {
  ultratap_firmware *self = instance;
  if (h35k_cosim_program_change(self->base.cosim, 109) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0 ||
      h35k_cosim_program_change(self->base.cosim, 108) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  h35k_cosim_set_lfsr(self->base.cosim, 0x6Bu, 0xF7u, 0xA3u);
  return h35k_firmware_refresh_mdac(&self->base);
}

static void *ultratap_open(void) {
  ultratap_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  if (ultratap_boot(self) != 0) {
    fprintf(stderr, "ultratap: the firmware did not load program 108\n");
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  (void)ultratap_defaults(self, self->values);
  return self;
}

static int ultratap_send_knob(ultratap_firmware *self, unsigned knob, int value) {
  const int nrpn = knob == H35K_ULTRATAP_STEREO ? (value != 0 ? -1 : 0) : value;

  if (h35k_firmware_nrpn_retry(self->base.cosim, (int)knob, nrpn, ultratap_knob_address(knob),
                               nrpn) != 0) {
    return -1;
  }
  return ultratap_knob_applied(self, knob, value) ? 0 : -1;
}

static int ultratap_set_knob(void *instance, unsigned knob, int value) {
  ultratap_firmware *self = instance;
  if (ultratap_send_knob(self, knob, value) != 0) {
    return -1;
  }
  self->values[knob] = value;
  return h35k_firmware_refresh_mdac(&self->base);
}

static int ultratap_words(void *instance, int16_t *words) {
  ultratap_firmware *self = instance;
  if (h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  for (unsigned i = 0; i < ULTRATAP_DSP_WORDS; i++) {
    words[i] =
        (int16_t)h35k_cosim_dsp_data(self->base.cosim, k_dsp_words[i].dsp, k_dsp_words[i].addr);
  }
  words[ULTRATAP_DSP_WORDS] = self->base.dry[0];
  words[ULTRATAP_DSP_WORDS + 1u] = self->base.wet[0];
  words[ULTRATAP_DSP_WORDS + 2u] = self->base.dry[1];
  words[ULTRATAP_DSP_WORDS + 3u] = self->base.wet[1];
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static unsigned ultratap_factory(void *instance, int *programs, unsigned capacity) {
  (void)instance;
  const unsigned count = H35K_FACTORY_COUNT(108);
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = h35k_factory_108[i];
  }
  return count;
}

static int ultratap_load_program(void *instance, int program, int32_t *values) {
  ultratap_firmware *self = instance;
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  (void)ultratap_defaults(self, values);
  return ultratap_restart(self);
}

static int ultratap_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                          int16_t *out_right) {
  ultratap_firmware *self = instance;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void ultratap_close(void *instance) {
  ultratap_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

const h35k_firmware_ops h35k_firmware_ultratap = {
    .effect = &h35k_effect_ultratap,
    .open = ultratap_open,
    .restart = ultratap_restart,
    .defaults = ultratap_defaults,
    .factory = ultratap_factory,
    .load_program = ultratap_load_program,
    .set_knob = ultratap_set_knob,
    .words = ultratap_words,
    .frame = ultratap_frame,
    .close = ultratap_close,
};
