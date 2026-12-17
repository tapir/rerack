/* Long Digiplex (109), Dual Digiplex (110), Swept Combs (105) and Swept Reverb
 * (106) as the firmware runs them, with atomic parameter delivery between audio
 * frames once at rest.
 */
#include "h35k_cosim.h"
#include "h35k_digiplex_design.h"
#include "h35k_dualdigiplex.h"
#include "h35k_factory.h"
#include "h35k_firmware.h"
#include "h35k_longdigiplex.h"
#include "h35k_sweptcombs.h"
#include "h35k_sweptreverb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DIGIPLEX_BOOT_FRAMES (44100 * 5)
#define DIGIPLEX_SETTLE_FRAMES (44100 * 5)
#define DIGIPLEX_STARTUP_FRAMES (44100 * 1)
#define DIGIPLEX_RESTART_FRAMES 8192
#define DIGIPLEX_ALIGN_PC 0x087Bu
#define DIGIPLEX_ALIGN_D5 (-3)
#define DIGIPLEX_TICK_FRAMES 64
#define DIGIPLEX_MAX_KNOBS 48u

typedef struct {
  uint8_t dsp;
  uint8_t addr;
} dsp_word_loc;

static const dsp_word_loc k_digiplex_words[50] = {
    {0u, 0x40u}, {0u, 0x41u}, {0u, 0x42u}, {0u, 0x43u}, {0u, 0x44u}, {0u, 0x45u}, {0u, 0x46u},
    {0u, 0x47u}, {0u, 0x48u}, {0u, 0x4Au}, {1u, 0x40u}, {1u, 0x41u}, {1u, 0x42u}, {1u, 0x43u},
    {1u, 0x44u}, {1u, 0x45u}, {1u, 0x46u}, {1u, 0x47u}, {1u, 0x48u}, {1u, 0x49u}, {1u, 0x4Au},
    {2u, 0x40u}, {2u, 0x41u}, {2u, 0x42u}, {2u, 0x43u}, {2u, 0x44u}, {2u, 0x45u}, {2u, 0x47u},
    {2u, 0x48u}, {2u, 0x49u}, {2u, 0x4Au}, {2u, 0x4Bu}, {2u, 0x4Cu}, {2u, 0x4Du}, {2u, 0x4Eu},
    {2u, 0x4Fu}, {2u, 0x50u}, {2u, 0x51u}, {2u, 0x52u}, {2u, 0x53u}, {2u, 0x54u}, {2u, 0x55u},
    {2u, 0x56u}, {2u, 0x57u}, {2u, 0x5Eu}, {2u, 0x5Fu}, {2u, 0x60u}, {2u, 0x61u}, {2u, 0x62u},
    {2u, 0x63u},
};

static const dsp_word_loc k_sweptreverb_words[38] = {
    {1u, 0x40u}, {1u, 0x41u}, {2u, 0x40u}, {2u, 0x41u}, {2u, 0x42u}, {2u, 0x43u}, {2u, 0x44u},
    {2u, 0x45u}, {2u, 0x46u}, {2u, 0x47u}, {2u, 0x48u}, {2u, 0x49u}, {2u, 0x4Au}, {2u, 0x4Bu},
    {2u, 0x4Cu}, {2u, 0x4Du}, {2u, 0x4Eu}, {2u, 0x4Fu}, {2u, 0x50u}, {2u, 0x51u}, {2u, 0x52u},
    {2u, 0x53u}, {2u, 0x54u}, {2u, 0x55u}, {2u, 0x56u}, {2u, 0x57u}, {2u, 0x58u}, {2u, 0x59u},
    {2u, 0x5Au}, {2u, 0x5Bu}, {2u, 0x5Cu}, {2u, 0x5Du}, {2u, 0x5Eu}, {2u, 0x5Fu}, {2u, 0x60u},
    {2u, 0x61u}, {2u, 0x62u}, {2u, 0x63u},
};

typedef struct digiplex_firmware digiplex_firmware;

static int digiplex_boot(digiplex_firmware *self);

typedef struct {
  int program;
  const unsigned char *nrpn;
  const int *factory;
  unsigned factory_count;
  unsigned glide_knob;
  const dsp_word_loc *words;
  unsigned word_count;
  int cold_restart;
  int sweeps;
  uint16_t rest_pc;
  int16_t rest_d5;
  int (*defaults)(const digiplex_firmware *self, int32_t *values);
  int (*applied)(const digiplex_firmware *self, unsigned knob, int value);
} digiplex_model;

struct digiplex_firmware {
  h35k_firmware_base base;
  const digiplex_model *model;
  int32_t values[DIGIPLEX_MAX_KNOBS];
  size_t words_scanned;
  int16_t sent[3][0x90];
};

static void digiplex_refresh_sent(digiplex_firmware *self) {
  const size_t count = h35k_cosim_host_word_count(self->base.cosim);
  for (size_t i = self->words_scanned; i < count; i++) {
    int64_t frame = 0;
    uint16_t index = 0;
    uint16_t value = 0;
    if (h35k_cosim_host_word(self->base.cosim, i, &frame, &index, &value) != 0) {
      continue;
    }
    for (unsigned dsp = 0; dsp < 3u; dsp++) {
      if ((index & (0x100u << dsp)) != 0u && (index & 0xFFu) < 0x90u) {
        self->sent[dsp][index & 0xFFu] = (int16_t)value;
      }
    }
  }
  self->words_scanned = count;
}

static void digiplex_forget_sent(digiplex_firmware *self) {
  h35k_cosim_clear_host_words(self->base.cosim);
  self->words_scanned = 0;
  memset(self->sent, 0, sizeof self->sent);
}

static int longdigiplex_knob_applied(const digiplex_firmware *self, unsigned knob, int value) {
  switch (knob) {
  case H35K_LONGDIGIPLEX_DELAY:
    return h35k_firmware_read_word(self->base.cosim, 0x70C0u) == (unsigned)value;
  case H35K_LONGDIGIPLEX_FEEDBACK:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x70D8u) == (int16_t)value;
  case H35K_LONGDIGIPLEX_REPEAT:
    return (h35k_firmware_read_word(self->base.cosim, 0x7068u) != 0u) == (value != 0);
  case H35K_LONGDIGIPLEX_MIX:
    return h35k_firmware_read_word(self->base.cosim, 0x7004u) == (unsigned)value;
  case H35K_LONGDIGIPLEX_GLIDE_SPEED:
    return h35k_firmware_read_word(self->base.cosim, 0x703Cu) == (unsigned)(value * 100);
  case H35K_LONGDIGIPLEX_GLIDE_ENABLE:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7070u) == (int16_t)value;
  default:
    return 0;
  }
}

static int dualdigiplex_knob_applied(const digiplex_firmware *self, unsigned knob, int value) {
  switch (knob) {
  case H35K_DUALDIGIPLEX_LEFT_DELAY:
    return h35k_firmware_read_word(self->base.cosim, 0x70C8u) == (unsigned)value;
  case H35K_DUALDIGIPLEX_RIGHT_DELAY:
    return h35k_firmware_read_word(self->base.cosim, 0x70D0u) == (unsigned)value;
  case H35K_DUALDIGIPLEX_LEFT_FEEDBACK:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x70E0u) == (int16_t)value;
  case H35K_DUALDIGIPLEX_RIGHT_FEEDBACK:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x70E8u) == (int16_t)value;
  case H35K_DUALDIGIPLEX_LEFT_MIX:
    return h35k_firmware_read_word(self->base.cosim, 0x700Cu) == (unsigned)value;
  case H35K_DUALDIGIPLEX_RIGHT_MIX:
    return h35k_firmware_read_word(self->base.cosim, 0x7014u) == (unsigned)value;
  case H35K_DUALDIGIPLEX_REPEAT:
    return (h35k_firmware_read_word(self->base.cosim, 0x7068u) != 0u) == (value != 0);
  case H35K_DUALDIGIPLEX_GLIDE_SPEED:
    return h35k_firmware_read_word(self->base.cosim, 0x703Cu) == (unsigned)(value * 100);
  case H35K_DUALDIGIPLEX_GLIDE_ENABLE:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7070u) == (int16_t)value;
  case H35K_DUALDIGIPLEX_INPUT_MODE:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7072u) == (int16_t)value;
  default:
    return 0;
  }
}

static int sweptcombs_knob_applied(const digiplex_firmware *self, unsigned knob, int value) {
  static const int16_t base_address[6] = {0x7080, 0x7074, 0x708C, 0x70B0, 0x7098, 0x70A4};
  static const unsigned first[6] = {H35K_SWEPTCOMBS_RATE1,  H35K_SWEPTCOMBS_DEPTH1,
                                    H35K_SWEPTCOMBS_DELAY1, H35K_SWEPTCOMBS_FDBACK1,
                                    H35K_SWEPTCOMBS_PAN1,   H35K_SWEPTCOMBS_LEVEL1};

  switch (knob) {
  case H35K_SWEPTCOMBS_M_DELAY:
    return h35k_firmware_read_word(self->base.cosim, 0x7054u) == (unsigned)value;
  case H35K_SWEPTCOMBS_M_RATE:
    return h35k_firmware_read_word(self->base.cosim, 0x704Cu) == (unsigned)value;
  case H35K_SWEPTCOMBS_M_DEPTH:
    return h35k_firmware_read_word(self->base.cosim, 0x7044u) == (unsigned)value;
  case H35K_SWEPTCOMBS_M_FDBACK:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x705Cu) == (int16_t)value;
  case H35K_SWEPTCOMBS_IMAGE:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7064u) == (int16_t)value;
  case H35K_SWEPTCOMBS_REPEAT:
    return (h35k_firmware_read_word(self->base.cosim, 0x7068u) != 0u) == (value != 0);
  case H35K_SWEPTCOMBS_MIX:
    return h35k_firmware_read_word(self->base.cosim, 0x7004u) == (unsigned)value;
  case H35K_SWEPTCOMBS_GLIDE_SPEED:
    return h35k_firmware_read_word(self->base.cosim, 0x703Cu) == (unsigned)(value * 100);
  case H35K_SWEPTCOMBS_GLIDE_ENABLE:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7070u) == (int16_t)value;
  case H35K_SWEPTCOMBS_STEREO:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7072u) == (int16_t)value;
  default:
    break;
  }
  for (unsigned group = 0u; group < 6u; group++) {
    for (unsigned line = 0u; line < 6u; line++) {
      if (knob == first[group] + line) {
        const unsigned at = (unsigned)base_address[group] + 2u * line;
        return (int16_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)at) == (int16_t)value;
      }
    }
  }
  return 0;
}

static int sweptcombs_defaults(const digiplex_firmware *self, int32_t *values) {
  values[H35K_SWEPTCOMBS_M_DELAY] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x7054u);
  values[H35K_SWEPTCOMBS_M_RATE] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x704Cu);
  values[H35K_SWEPTCOMBS_M_DEPTH] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x7044u);
  values[H35K_SWEPTCOMBS_M_FDBACK] = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x705Cu);
  values[H35K_SWEPTCOMBS_IMAGE] = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7064u);
  values[H35K_SWEPTCOMBS_REPEAT] = h35k_firmware_read_word(self->base.cosim, 0x7068u) != 0u ? 1 : 0;
  values[H35K_SWEPTCOMBS_MIX] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x7004u);
  values[H35K_SWEPTCOMBS_GLIDE_SPEED] =
      (int32_t)(h35k_firmware_read_word(self->base.cosim, 0x703Cu) / 100u);
  values[H35K_SWEPTCOMBS_GLIDE_ENABLE] =
      h35k_firmware_read_word(self->base.cosim, 0x7070u) != 0u ? 1 : 0;
  values[H35K_SWEPTCOMBS_STEREO] = h35k_firmware_read_word(self->base.cosim, 0x7072u) != 0u ? 1 : 0;
  for (unsigned line = 0u; line < 6u; line++) {
    values[H35K_SWEPTCOMBS_RATE1 + line] =
        (int32_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x7080u + 2u * line));
    values[H35K_SWEPTCOMBS_DEPTH1 + line] =
        (int32_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x7074u + 2u * line));
    values[H35K_SWEPTCOMBS_DELAY1 + line] =
        (int32_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x708Cu + 2u * line));
    values[H35K_SWEPTCOMBS_FDBACK1 + line] =
        (int16_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x70B0u + 2u * line));
    values[H35K_SWEPTCOMBS_PAN1 + line] =
        (int16_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x7098u + 2u * line));
    values[H35K_SWEPTCOMBS_LEVEL1 + line] =
        (int32_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x70A4u + 2u * line));
  }
  return 0;
}

static int sweptreverb_knob_applied(const digiplex_firmware *self, unsigned knob, int value) {
  static const int16_t base_address[3] = {0x7080, 0x7074, 0x708C};
  static const unsigned first[3] = {H35K_SWEPTREVERB_RATE1, H35K_SWEPTREVERB_DEPTH1,
                                    H35K_SWEPTREVERB_DELAY1};

  switch (knob) {
  case H35K_SWEPTREVERB_M_DELAY:
    return h35k_firmware_read_word(self->base.cosim, 0x7054u) == (unsigned)value;
  case H35K_SWEPTREVERB_M_RATE:
    return h35k_firmware_read_word(self->base.cosim, 0x704Cu) == (unsigned)value;
  case H35K_SWEPTREVERB_M_DEPTH:
    return h35k_firmware_read_word(self->base.cosim, 0x7044u) == (unsigned)value;
  case H35K_SWEPTREVERB_M_FDBACK:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7034u) == (int16_t)value;
  case H35K_SWEPTREVERB_MIX:
    return h35k_firmware_read_word(self->base.cosim, 0x7004u) == (unsigned)value;
  case H35K_SWEPTREVERB_REPEAT:
    return (h35k_firmware_read_word(self->base.cosim, 0x7068u) != 0u) == (value != 0);
  case H35K_SWEPTREVERB_GLIDE_SPEED:
    return h35k_firmware_read_word(self->base.cosim, 0x703Cu) == (unsigned)(value * 100);
  case H35K_SWEPTREVERB_GLIDE_ENABLE:
    return (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7070u) == (int16_t)value;
  default:
    break;
  }
  for (unsigned group = 0u; group < 3u; group++) {
    for (unsigned line = 0u; line < 6u; line++) {
      if (knob == first[group] + line) {
        const unsigned at = (unsigned)base_address[group] + 2u * line;
        return (int16_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)at) == (int16_t)value;
      }
    }
  }
  return 0;
}

static int sweptreverb_defaults(const digiplex_firmware *self, int32_t *values) {
  values[H35K_SWEPTREVERB_M_DELAY] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x7054u);
  values[H35K_SWEPTREVERB_M_RATE] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x704Cu);
  values[H35K_SWEPTREVERB_M_DEPTH] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x7044u);
  values[H35K_SWEPTREVERB_M_FDBACK] = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x7034u);
  values[H35K_SWEPTREVERB_MIX] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x7004u);
  values[H35K_SWEPTREVERB_REPEAT] =
      h35k_firmware_read_word(self->base.cosim, 0x7068u) != 0u ? 1 : 0;
  values[H35K_SWEPTREVERB_GLIDE_SPEED] =
      (int32_t)(h35k_firmware_read_word(self->base.cosim, 0x703Cu) / 100u);
  values[H35K_SWEPTREVERB_GLIDE_ENABLE] =
      h35k_firmware_read_word(self->base.cosim, 0x7070u) != 0u ? 1 : 0;
  for (unsigned line = 0u; line < 6u; line++) {
    values[H35K_SWEPTREVERB_RATE1 + line] =
        (int32_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x7080u + 2u * line));
    values[H35K_SWEPTREVERB_DEPTH1 + line] =
        (int32_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x7074u + 2u * line));
    values[H35K_SWEPTREVERB_DELAY1 + line] =
        (int32_t)h35k_firmware_read_word(self->base.cosim, (uint16_t)(0x708Cu + 2u * line));
  }
  return 0;
}

static int digiplex_send_knob(digiplex_firmware *self, unsigned knob, int value) {
  const unsigned parameter = self->model->nrpn[knob];
  const int nrpn_value = knob == self->model->glide_knob ? value * 50 : value;

  for (unsigned attempt = 0; attempt < 4u; attempt++) {
    if (h35k_cosim_nrpn(self->base.cosim, (int)parameter, nrpn_value) != 0) {
      return -1;
    }
    if (self->model->applied(self, knob, value)) {
      return 0;
    }
  }
  return -1;
}

static int digiplex_run_to_first_rest(digiplex_firmware *self) {
  for (long frame = 1; frame < 65536; frame++) {
    if (h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
      return -1;
    }
    if (h35k_cosim_dsp_pc(self->base.cosim, 3) == self->model->rest_pc &&
        (int16_t)h35k_cosim_dsp_data(self->base.cosim, 3, 5) == self->model->rest_d5) {
      return 0;
    }
  }
  return -1;
}

static int digiplex_align_dsp3_pc(digiplex_firmware *self) {
  for (unsigned frame = 0; frame < 64u; frame++) {
    if (h35k_cosim_dsp_pc(self->base.cosim, 3) == self->model->rest_pc) {
      return 0;
    }
    if (h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
      return -1;
    }
  }
  return -1;
}

static int longdigiplex_defaults(const digiplex_firmware *self, int32_t *values) {
  values[H35K_LONGDIGIPLEX_DELAY] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x70C0u);
  values[H35K_LONGDIGIPLEX_FEEDBACK] = (int16_t)h35k_firmware_read_word(self->base.cosim, 0x70D8u);
  values[H35K_LONGDIGIPLEX_REPEAT] =
      h35k_firmware_read_word(self->base.cosim, 0x7068u) != 0u ? 1 : 0;
  values[H35K_LONGDIGIPLEX_MIX] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x7004u);
  values[H35K_LONGDIGIPLEX_GLIDE_SPEED] =
      (int32_t)(h35k_firmware_read_word(self->base.cosim, 0x703Cu) / 100u);
  values[H35K_LONGDIGIPLEX_GLIDE_ENABLE] =
      h35k_firmware_read_word(self->base.cosim, 0x7070u) != 0u ? 1 : 0;
  return 0;
}

static int dualdigiplex_defaults(const digiplex_firmware *self, int32_t *values) {
  values[H35K_DUALDIGIPLEX_LEFT_DELAY] =
      (int32_t)h35k_firmware_read_word(self->base.cosim, 0x70C8u);
  values[H35K_DUALDIGIPLEX_RIGHT_DELAY] =
      (int32_t)h35k_firmware_read_word(self->base.cosim, 0x70D0u);
  values[H35K_DUALDIGIPLEX_LEFT_FEEDBACK] =
      (int16_t)h35k_firmware_read_word(self->base.cosim, 0x70E0u);
  values[H35K_DUALDIGIPLEX_RIGHT_FEEDBACK] =
      (int16_t)h35k_firmware_read_word(self->base.cosim, 0x70E8u);
  values[H35K_DUALDIGIPLEX_LEFT_MIX] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x700Cu);
  values[H35K_DUALDIGIPLEX_RIGHT_MIX] = (int32_t)h35k_firmware_read_word(self->base.cosim, 0x7014u);
  values[H35K_DUALDIGIPLEX_REPEAT] =
      h35k_firmware_read_word(self->base.cosim, 0x7068u) != 0u ? 1 : 0;
  values[H35K_DUALDIGIPLEX_GLIDE_SPEED] =
      (int32_t)(h35k_firmware_read_word(self->base.cosim, 0x703Cu) / 100u);
  values[H35K_DUALDIGIPLEX_GLIDE_ENABLE] =
      h35k_firmware_read_word(self->base.cosim, 0x7070u) != 0u ? 1 : 0;
  values[H35K_DUALDIGIPLEX_INPUT_MODE] =
      h35k_firmware_read_word(self->base.cosim, 0x7072u) != 0u ? 1 : 0;
  return 0;
}

/* cppcheck-suppress constParameterCallback */
static int digiplex_defaults(void *instance, int32_t *values) {
  const digiplex_firmware *self = instance;
  return self->model->defaults(self, values);
}

static int digiplex_boot(digiplex_firmware *self) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  config.instant_host_frame_io = self->model->program != 106;
  config.bio_phase = 90;
  if (self->model->sweeps) {
    config.nmi_period_samples = DIGIPLEX_TICK_FRAMES;
  }
  h35k_cosim_destroy(self->base.cosim);
  self->base.cosim = h35k_cosim_create(&config);
  self->base.mdac_scanned = 0;
  if (self->base.cosim == NULL || h35k_cosim_reset(self->base.cosim) != 0 ||
      h35k_cosim_boot(self->base.cosim, DIGIPLEX_BOOT_FRAMES) != 0) {
    return -1;
  }
  /* Glide Enable's NRPN handler $14E2 stores 1 for off where the front panel and a
   * program load store -1, and the line routine $1B80 jumps only on -1. Make it jump
   * on any nonzero word (CMPD #0, LBNE), so MIDI turns Glide off as the panel does.
   * Segment $6902 lives in ROM2 (0x24000) and ROM4 (0x04000). */
  static const size_t k_rom_page[2][2] = {{1u, 0x24000u}, {3u, 0x04000u}};
  for (unsigned i = 0u; i < 2u; i++) {
    const int rom = (int)k_rom_page[i][0];
    const size_t at = k_rom_page[i][1] + 0x1BA8u;
    if (h35k_cosim_patch_rom_byte(self->base.cosim, rom, at, 0xFFu, 0x00u) != 0 ||
        h35k_cosim_patch_rom_byte(self->base.cosim, rom, at + 1u, 0xFFu, 0x00u) != 0 ||
        h35k_cosim_patch_rom_byte(self->base.cosim, rom, at + 3u, 0x27u, 0x26u) != 0) {
      fprintf(stderr, "digiplex: unexpected Glide Enable test at $1BA6\n");
      return -1;
    }
  }
  return 0;
}

static int digiplex_load_restart(digiplex_firmware *self) {
  digiplex_forget_sent(self);
  if (h35k_cosim_program_change(self->base.cosim, self->model->program) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0 ||
      h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  digiplex_refresh_sent(self);
  (void)self->model->defaults(self, self->values);
  return 0;
}

static int digiplex_cold_restart(void *instance) {
  digiplex_firmware *self = instance;
  if (digiplex_boot(self) != 0) {
    return -1;
  }
  digiplex_forget_sent(self);
  if (h35k_cosim_load_program(self->base.cosim, self->model->program) < 0 ||
      h35k_firmware_run_silence(self->base.cosim, DIGIPLEX_RESTART_FRAMES) != 0 ||
      h35k_firmware_settle(self->base.cosim, DIGIPLEX_SETTLE_FRAMES) != 0 ||
      h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  digiplex_refresh_sent(self);
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  (void)self->model->defaults(self, self->values);
  return 0;
}

static int digiplex_restart(void *instance) {
  digiplex_firmware *self = instance;
  if (self->model->cold_restart) {
    return digiplex_cold_restart(self);
  }
  return digiplex_load_restart(self);
}

static void *digiplex_open(const digiplex_model *model) {
  digiplex_firmware *self = calloc(1, sizeof *self);
  if (self == NULL) {
    return NULL;
  }
  self->model = model;
  int failed;
  if (model->sweeps) {
    failed = digiplex_boot(self) != 0 ||
             h35k_cosim_program_change(self->base.cosim, model->program) != 0 ||
             digiplex_run_to_first_rest(self) != 0;
  } else {
    failed = digiplex_boot(self) != 0 ||
             h35k_cosim_load_program(self->base.cosim, model->program) < 0 ||
             h35k_firmware_run_silence(self->base.cosim, DIGIPLEX_STARTUP_FRAMES) != 0 ||
             h35k_firmware_settle(self->base.cosim, DIGIPLEX_SETTLE_FRAMES) != 0 ||
             digiplex_align_dsp3_pc(self) != 0;
  }
  if (failed || h35k_firmware_refresh_mdac(&self->base) != 0) {
    fprintf(stderr, "digiplex: the firmware did not reach the aligned rest state of program %d\n",
            model->program);
    h35k_cosim_destroy(self->base.cosim);
    free(self);
    return NULL;
  }
  digiplex_refresh_sent(self);
  h35k_cosim_set_atomic_host(self->base.cosim, 1);
  (void)model->defaults(self, self->values);
  return self;
}

/* cppcheck-suppress constParameterCallback */
static unsigned digiplex_factory(void *instance, int *programs, unsigned capacity) {
  const digiplex_firmware *self = instance;
  const unsigned count = self->model->factory_count;
  for (unsigned i = 0; i < count && i < capacity; i++) {
    programs[i] = self->model->factory[i];
  }
  return count;
}

static int digiplex_load_program(void *instance, int program, int32_t *values) {
  digiplex_firmware *self = instance;
  if (h35k_cosim_program_change(self->base.cosim, program) != 0 ||
      h35k_firmware_run_silence(self->base.cosim, 1) != 0) {
    return -1;
  }
  (void)self->model->defaults(self, values);
  return digiplex_cold_restart(self);
}

static int digiplex_set_knob(void *instance, unsigned knob, int value) {
  digiplex_firmware *self = instance;
  if (digiplex_send_knob(self, knob, value) != 0) {
    return -1;
  }
  self->values[knob] = value;
  return h35k_firmware_refresh_mdac(&self->base);
}

static int digiplex_run_until_idle(digiplex_firmware *self) {
  unsigned ticks = 0u;
  h35k_cosim_set_dsp_freeze(self->base.cosim, 7u);
  while (h35k_cosim_host_ram(self->base.cosim, 0x61D6u) != 0u &&
         ticks < H35K_DIGIPLEX_DESIGN_SETTLE_TICKS) {
    if (h35k_firmware_run_silence(self->base.cosim, DIGIPLEX_TICK_FRAMES) != 0) {
      h35k_cosim_set_dsp_freeze(self->base.cosim, 0u);
      return -1;
    }
    ticks++;
  }
  h35k_cosim_set_dsp_freeze(self->base.cosim, 0u);
  return 0;
}

static int digiplex_words(void *instance, int16_t *words) {
  digiplex_firmware *self = instance;
  if ((self->model->sweeps && digiplex_run_until_idle(self) != 0) ||
      h35k_firmware_refresh_mdac(&self->base) != 0) {
    return -1;
  }
  digiplex_refresh_sent(self);
  const unsigned count = self->model->word_count;
  for (unsigned i = 0; i < count; i++) {
    const unsigned dsp = self->model->words[i].dsp;
    const unsigned addr = self->model->words[i].addr;
    words[i] = self->model->sweeps
                   ? self->sent[dsp][addr]
                   : (int16_t)h35k_cosim_dsp_data(self->base.cosim, (int)dsp + 1, (int)addr);
  }
  words[count] = self->base.dry[0];
  words[count + 1u] = self->base.wet[0];
  words[count + 2u] = self->base.dry[1];
  words[count + 3u] = self->base.wet[1];
  return 0;
}

static int digiplex_frame(void *instance, int16_t left, int16_t right, int16_t *out_left,
                          int16_t *out_right) {
  digiplex_firmware *self = instance;
  int16_t wet_left = 0;
  int16_t wet_right = 0;
  if (h35k_cosim_run(self->base.cosim, &left, &right, &wet_left, &wet_right, 1) != 0) {
    return -1;
  }
  *out_left = h35k_firmware_mix(&self->base, 0u, wet_left, left);
  *out_right = h35k_firmware_mix(&self->base, 1u, wet_right, right);
  return 0;
}

static void digiplex_close(void *instance) {
  digiplex_firmware *self = instance;
  if (self != NULL) {
    h35k_cosim_destroy(self->base.cosim);
    free(self);
  }
}

static const unsigned char k_long_nrpn[H35K_LONGDIGIPLEX_KNOBS] = {2, 3, 7, 0, 4, 5};
static const unsigned char k_dual_nrpn[H35K_DUALDIGIPLEX_KNOBS] = {2, 8, 3, 9, 0, 1, 7, 4, 5, 6};
static const unsigned char k_sweptcombs_nrpn[H35K_SWEPTCOMBS_KNOBS] = {
    2,  3,  8,  9,  10, 7,  0,  4,  5,  6,  23, 24, 25, 26, 27, 28, 17, 18, 19, 20, 21, 22, 11,
    12, 13, 14, 15, 16, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 29, 30, 31, 32, 33, 34};
static const unsigned char k_sweptreverb_nrpn[H35K_SWEPTREVERB_KNOBS] = {
    2, 3, 8, 1, 0, 7, 4, 5, 23, 24, 25, 26, 27, 28, 17, 18, 19, 20, 21, 22, 11, 12, 13, 14, 15, 16};

static const digiplex_model k_long_model = {
    .program = 109,
    .nrpn = k_long_nrpn,
    .factory = h35k_factory_109,
    .factory_count = H35K_FACTORY_COUNT(109),
    .glide_knob = H35K_LONGDIGIPLEX_GLIDE_SPEED,
    .words = k_digiplex_words,
    .word_count = 50u,
    .cold_restart = 0,
    .rest_pc = DIGIPLEX_ALIGN_PC,
    .rest_d5 = DIGIPLEX_ALIGN_D5,
    .defaults = longdigiplex_defaults,
    .applied = longdigiplex_knob_applied,
};

static const digiplex_model k_sweptcombs_model = {
    .program = 105,
    .nrpn = k_sweptcombs_nrpn,
    .factory = h35k_factory_105,
    .factory_count = H35K_FACTORY_COUNT(105),
    .glide_knob = H35K_SWEPTCOMBS_GLIDE_SPEED,
    .words = k_digiplex_words,
    .word_count = 50u,
    .cold_restart = 0,
    .sweeps = 1,
    .rest_pc = DIGIPLEX_ALIGN_PC,
    .rest_d5 = DIGIPLEX_ALIGN_D5,
    .defaults = sweptcombs_defaults,
    .applied = sweptcombs_knob_applied,
};

static const digiplex_model k_dual_model = {
    .program = 110,
    .nrpn = k_dual_nrpn,
    .factory = h35k_factory_110,
    .factory_count = H35K_FACTORY_COUNT(110),
    .glide_knob = H35K_DUALDIGIPLEX_GLIDE_SPEED,
    .words = k_digiplex_words,
    .word_count = 50u,
    .cold_restart = 1,
    .rest_pc = DIGIPLEX_ALIGN_PC,
    .rest_d5 = DIGIPLEX_ALIGN_D5,
    .defaults = dualdigiplex_defaults,
    .applied = dualdigiplex_knob_applied,
};

static const digiplex_model k_sweptreverb_model = {
    .program = 106,
    .nrpn = k_sweptreverb_nrpn,
    .factory = h35k_factory_106,
    .factory_count = H35K_FACTORY_COUNT(106),
    .glide_knob = H35K_SWEPTREVERB_GLIDE_SPEED,
    .words = k_sweptreverb_words,
    .word_count = 38u,
    .cold_restart = 0,
    .sweeps = 1,
    .rest_pc = 0x087Au,
    .rest_d5 = 0,
    .defaults = sweptreverb_defaults,
    .applied = sweptreverb_knob_applied,
};

static void *dualdigiplex_open(void) { return digiplex_open(&k_dual_model); }

static void *sweptcombs_open(void) { return digiplex_open(&k_sweptcombs_model); }

static void *sweptreverb_open(void) { return digiplex_open(&k_sweptreverb_model); }

static void *longdigiplex_open(void) { return digiplex_open(&k_long_model); }

const h35k_firmware_ops h35k_firmware_longdigiplex = {
    .effect = &h35k_effect_longdigiplex,
    .open = longdigiplex_open,
    .restart = digiplex_restart,
    .defaults = digiplex_defaults,
    .factory = digiplex_factory,
    .load_program = digiplex_load_program,
    .set_knob = digiplex_set_knob,
    .words = digiplex_words,
    .frame = digiplex_frame,
    .close = digiplex_close,
};

const h35k_firmware_ops h35k_firmware_sweptcombs = {
    .effect = &h35k_effect_sweptcombs,
    .open = sweptcombs_open,
    .restart = digiplex_restart,
    .defaults = digiplex_defaults,
    .factory = digiplex_factory,
    .load_program = digiplex_load_program,
    .set_knob = digiplex_set_knob,
    .words = digiplex_words,
    .frame = digiplex_frame,
    .close = digiplex_close,
};

const h35k_firmware_ops h35k_firmware_sweptreverb = {
    .effect = &h35k_effect_sweptreverb,
    .open = sweptreverb_open,
    .restart = digiplex_restart,
    .defaults = digiplex_defaults,
    .factory = digiplex_factory,
    .load_program = digiplex_load_program,
    .set_knob = digiplex_set_knob,
    .words = digiplex_words,
    .frame = digiplex_frame,
    .close = digiplex_close,
};

const h35k_firmware_ops h35k_firmware_dualdigiplex = {
    .effect = &h35k_effect_dualdigiplex,
    .open = dualdigiplex_open,
    .restart = digiplex_restart,
    .defaults = digiplex_defaults,
    .factory = digiplex_factory,
    .load_program = digiplex_load_program,
    .set_knob = digiplex_set_knob,
    .words = digiplex_words,
    .frame = digiplex_frame,
    .close = digiplex_close,
};
