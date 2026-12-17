/* The co-simulation steps every firmware adapter needs: host RAM reads, silence,
 * settling, MDAC tracking, NRPN scaling and retries, and a board boot to rest. */
#include "h35k_firmware.h"

#include <string.h>

unsigned h35k_firmware_read_word(const h35k_cosim *cosim, uint16_t address) {
  return ((unsigned)h35k_cosim_host_ram(cosim, address) << 8) |
         h35k_cosim_host_ram(cosim, (uint16_t)(address + 1u));
}

int16_t h35k_firmware_read_s16(const h35k_cosim *cosim, uint16_t address) {
  return (int16_t)h35k_firmware_read_word(cosim, address);
}

int h35k_firmware_run_silence(h35k_cosim *cosim, int frames) {
  int16_t scratch[256];
  memset(scratch, 0, sizeof scratch);
  while (frames > 0) {
    const int chunk = frames > (int)(sizeof scratch / sizeof scratch[0])
                          ? (int)(sizeof scratch / sizeof scratch[0])
                          : frames;
    if (h35k_cosim_run(cosim, scratch, scratch, scratch, scratch, (size_t)chunk) != 0) {
      return -1;
    }
    frames -= chunk;
  }
  return 0;
}

int h35k_firmware_settle(h35k_cosim *cosim, int frames) {
  return h35k_cosim_settle(cosim, frames) < 0 ? -1 : 0;
}

static int refresh_mdac(h35k_firmware_base *base, int16_t *feedback_left, int16_t *feedback_right) {
  const size_t count = h35k_cosim_mdac_count(base->cosim);
  for (size_t i = base->mdac_scanned; i < count; i++) {
    int64_t frame = 0;
    int at = 0;
    uint8_t code = 0;
    if (h35k_cosim_mdac(base->cosim, i, &frame, &at, &code) != 0) {
      return -1;
    }
    switch (at) {
    case H35K_MDAC_MIX_A:
      base->dry[0] = (int16_t)code;
      break;
    case H35K_MDAC_MIX_B:
      base->dry[1] = (int16_t)code;
      break;
    case H35K_MDAC_L_OUTPUT:
      base->wet[0] = (int16_t)code;
      break;
    case H35K_MDAC_R_OUTPUT:
      base->wet[1] = (int16_t)code;
      break;
    case H35K_MDAC_L_FEEDBACK:
      if (feedback_left != NULL) {
        *feedback_left = (int16_t)code;
      }
      break;
    case H35K_MDAC_R_FEEDBACK:
      if (feedback_right != NULL) {
        *feedback_right = (int16_t)code;
      }
      break;
    default:
      break;
    }
  }
  base->mdac_scanned = count;
  return 0;
}

int h35k_firmware_refresh_mdac(h35k_firmware_base *base) { return refresh_mdac(base, NULL, NULL); }

int h35k_firmware_refresh_mdac_feedback(h35k_firmware_base *base, int16_t *left, int16_t *right) {
  return refresh_mdac(base, left, right);
}

int h35k_firmware_nrpn_data(const h35k_knob *knob, int value) {
  if (knob->max <= 8191) {
    return value;
  }
  return value / 2 > 8191 ? value / 2 - 16384 : value / 2;
}

int h35k_firmware_nrpn_retry(h35k_cosim *cosim, int parameter, int value, uint16_t address,
                             int expected) {
  for (unsigned attempt = 0; attempt < 4u; attempt++) {
    if (h35k_cosim_nrpn(cosim, parameter, value) != 0) {
      return -1;
    }
    if ((int16_t)h35k_firmware_read_word(cosim, address) == (int16_t)expected) {
      return 0;
    }
  }
  return -1;
}

int h35k_firmware_run_to_rest(h35k_cosim *cosim, int max_frames, uint16_t pc1, uint16_t pc2,
                              uint16_t pc3) {
  for (int frame = 0; frame < max_frames; frame++) {
    if (h35k_cosim_dsp_pc(cosim, 1) == pc1 && h35k_cosim_dsp_pc(cosim, 2) == pc2 &&
        (pc3 == 0u || h35k_cosim_dsp_pc(cosim, 3) == pc3)) {
      return 0;
    }
    if (h35k_firmware_run_silence(cosim, 1) != 0) {
      return -1;
    }
  }
  return -1;
}

h35k_cosim *h35k_firmware_boot_one(int boot_frames, int boot_program, int bio_phase, int nmi_period,
                                   int rest_frames, uint16_t pc1, uint16_t pc2, uint16_t pc3) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  config.bio_phase = bio_phase;
  config.nmi_period_samples = nmi_period;
  config.boot_program = boot_program;
  h35k_cosim *cosim = h35k_cosim_create(&config);
  if (cosim == NULL || h35k_cosim_boot(cosim, boot_frames) != 0 ||
      (rest_frames != 0 && h35k_firmware_run_to_rest(cosim, rest_frames, pc1, pc2, pc3) != 0)) {
    h35k_cosim_destroy(cosim);
    return NULL;
  }
  return cosim;
}
