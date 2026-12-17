#include "r4k_dsp_io.h"
#include "r4k_fixture_stream.h"
#include "r4k_input_dc.h"
#include "r4k_job.h"
#include "r4k_mix.h"

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

static const char fixture_magic[] = "R4KSH002";

typedef struct {
  FILE *file;
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp *dsp;
#endif
} reference;

static uint32_t random_word(uint32_t *state) {
  *state = 1664525u * *state + 1013904223u;
  return *state >> 8;
}

static int check_input(reference *ref) {
  const uint32_t coefficient = 0xfff76c;
  const uint32_t dry_gains[] = {0x800000, 0x400000};
  const uint32_t input_trim[] = {0x100000, 0xc00000};
  const uint32_t output_trim[] = {0xe00000, 0x7fffff};
  const r4k_mix_config config = {.dry = {(int32_t)dry_gains[0], (int32_t)dry_gains[1]}};
#ifdef R4K_LIVE_REFERENCE
  if (r4k_dsp_read(ref->dsp, DSP56300_MEM_SPACE_Y, 5) != coefficient ||
      r4k_dsp_set_dry_gains(ref->dsp, dry_gains, input_trim, output_trim) != 0) {
    fprintf(stderr, "firmware input setup differs\n");
    return -1;
  }
#endif
  r4k_input_dc_state native = {0};
  r4k_dsp_input previous = {0};
  uint32_t seed = 0x12345678;
  for (int block = 0; block < 64; ++block) {
    r4k_dsp_input input = {0};
    r4k_dsp_input filtered = {0};
    r4k_dsp_output output = {0};
    for (int frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
      switch (block % 4) {
      case 0:
        input.samples[0][frame] = 0x800000;
        input.samples[1][frame] = 0x7fffff;
        break;
      case 1:
        input.samples[0][frame] = 0x7fffff;
        input.samples[1][frame] = 0x800000;
        break;
      case 2:
        input.samples[0][frame] = random_word(&seed);
        input.samples[1][frame] = random_word(&seed);
        break;
      default:
        break;
      }
    }
#ifdef R4K_LIVE_REFERENCE
    if (r4k_dsp_capture_input(ref->dsp, &input, &filtered, &output) != 0) {
      fprintf(stderr, "firmware did not finish block %d\n", block);
      return -1;
    }
#endif
    for (int frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
      int32_t in[2] = {(int32_t)input.samples[0][frame], (int32_t)input.samples[1][frame]};
      int32_t out[2];
      const int32_t silence[2] = {0};
      int32_t dry[2];
      r4k_input_dc_process(&native, (int32_t)coefficient, in, out);
      const int32_t trimmed[] = {r4k_mix_trim(out[0], (int32_t)input_trim[0]),
                                 r4k_mix_trim(out[1], (int32_t)input_trim[1])};
      r4k_mix_process(&config, silence, trimmed, dry);
      for (int channel = 0; channel < R4K_DSP_CHANNELS; ++channel) {
        const size_t index =
            ((size_t)block * R4K_DSP_FRAMES + (size_t)frame) * R4K_DSP_CHANNELS + (size_t)channel;
        if (!r4k_fixture_check_word(ref->file, "DC", index, (uint32_t)out[channel] & 0xffffffu,
                                    filtered.samples[channel][frame]) ||
            !r4k_fixture_check_word(ref->file, "dry", index, previous.samples[channel][frame],
                                    output.samples[channel][frame])) {
          return -1;
        }
        const int32_t sample = r4k_mix_trim(dry[channel], (int32_t)output_trim[channel]);
        previous.samples[channel][frame] = (uint32_t)sample & 0xffffffu;
      }
    }
  }
  return 0;
}

static int check_mix(reference *ref) {
  static const uint32_t edges[] = {0,        1,        0x7fffff, 0x800000,
                                   0xfffffe, 0xffffff, 0x400000, 0xc00000};
  uint32_t seed = 0x87654321;
  for (int block = 0; block < 64; ++block) {
    r4k_dsp_input wet;
    r4k_dsp_input dry;
    r4k_dsp_input mixed = {0};
    for (int frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
      for (int channel = 0; channel < R4K_DSP_CHANNELS; ++channel) {
        wet.samples[channel][frame] = block % 2 == 0 ? edges[frame] : random_word(&seed);
        dry.samples[channel][frame] = block % 2 != 0 ? edges[frame] : random_word(&seed);
      }
    }
    uint32_t gains[4] = {random_word(&seed), random_word(&seed), random_word(&seed),
                         random_word(&seed)};
    if (block % 4 == 0) {
      gains[0] = 0x800000;
      gains[1] = 0x800000;
      gains[2] = 0xc00000;
      gains[3] = 0x400000;
    }
#ifdef R4K_LIVE_REFERENCE
    if (r4k_dsp_capture_mix(ref->dsp, &wet, &dry, gains, &mixed) != 0) {
      fprintf(stderr, "firmware did not finish wet/dry mix\n");
      return -1;
    }
#endif
    r4k_mix_config config = {
        .wet = {(int32_t)gains[0], (int32_t)gains[2]},
        .dry = {(int32_t)gains[1], (int32_t)gains[3]},
    };
    for (int frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
      int32_t w[2] = {(int32_t)wet.samples[0][frame], (int32_t)wet.samples[1][frame]};
      int32_t d[2] = {(int32_t)dry.samples[0][frame], (int32_t)dry.samples[1][frame]};
      int32_t out[2];
      r4k_mix_process(&config, w, d, out);
      for (int channel = 0; channel < R4K_DSP_CHANNELS; ++channel) {
        const size_t index =
            ((size_t)block * R4K_DSP_FRAMES + (size_t)frame) * R4K_DSP_CHANNELS + (size_t)channel;
        if (!r4k_fixture_check_word(ref->file, "mix", index, (uint32_t)out[channel] & 0xffffffu,
                                    mixed.samples[channel][frame])) {
          return -1;
        }
      }
    }
  }
  return 0;
}

static int check_ramp(reference *ref) {
  uint32_t seed = 0xc13e23b0;
  uint32_t live[4] = {0, 0x800000, 0xffffff, 0x7fffff};
  static const uint32_t speeds[] = {0, 1, 0x00bac7, 0x400000, 0x7fffff};
  for (size_t i = 0; i < sizeof(speeds) / sizeof(*speeds); ++i) {
    const uint32_t target[4] = {0x800000, 0x7fffff, random_word(&seed), 0};
    const uint32_t threshold = i % 2 == 0 ? 0xAC0000 : 1;
    for (int step = 0; step < 32; ++step) {
      /* The capture replaces live with the firmware's words, so the native step runs first. */
      int32_t result[4];
      for (size_t gain = 0; gain < 4; ++gain) {
        result[gain] = r4k_job_smooth((int32_t)live[gain], (int32_t)target[gain],
                                      (int32_t)speeds[i], (int32_t)threshold);
      }
#ifdef R4K_LIVE_REFERENCE
      if (r4k_dsp_capture_ramp(ref->dsp, live, target, speeds[i], threshold) != 0) {
        fprintf(stderr, "firmware did not finish gain ramp\n");
        return -1;
      }
#endif
      for (size_t gain = 0; gain < 4; ++gain) {
        const uint32_t word = (uint32_t)result[gain] & 0xffffffu;
        if (!r4k_fixture_check_word(ref->file, "ramp", (i * 32 + (size_t)step) * 4 + gain, word,
                                    live[gain])) {
          return -1;
        }
        live[gain] = word;
      }
    }
  }
  return 0;
}

static bool check_bank(reference *ref) {
  enum { WORDS = R4K_JOB_GAIN_WORDS, PASSES = 16 };
  uint32_t seed = 0xfe1c7d90;
  const uint32_t speeds[] = {0x66666, 0x1e8480, 0x7fffff};
  for (size_t scenario = 0; scenario < sizeof(speeds) / sizeof(*speeds); ++scenario) {
    r4k_job_gains state = {.next = 15};
    int32_t target[WORDS];
    uint32_t dsp_live[WORDS];
    uint32_t dsp_target[WORDS];
    uint32_t next = state.next;
    for (unsigned i = 0; i < WORDS; ++i) {
      dsp_live[i] = random_word(&seed);
      dsp_target[i] = i % 4 == 0 ? (dsp_live[i] + 1) & 0xffffffu : random_word(&seed);
      state.live[i] = (int32_t)dsp_live[i];
      target[i] = (int32_t)dsp_target[i];
    }
    for (size_t pass = 0; pass < PASSES; ++pass) {
#ifdef R4K_LIVE_REFERENCE
      if (r4k_dsp_capture_gain_bank(ref->dsp, dsp_live, dsp_target, &next, speeds[scenario],
                                    0x15) != 0) {
        fputs("firmware did not finish rotating the gain bank; check the xemu modulo patch\n",
              stderr);
        return false;
      }
#endif
      r4k_job_gains_advance(&state, target, (int32_t)speeds[scenario], 0x15);
      const size_t index = scenario * PASSES + pass;
      if (!r4k_fixture_check_word(ref->file, "gain bank cursor", index, state.next, next)) {
        return false;
      }
      for (unsigned i = 0; i < WORDS; ++i) {
        const uint32_t word = (uint32_t)state.live[i] & 0xffffffu;
        if (!r4k_fixture_check_word(ref->file, "gain bank", index * WORDS + i, word, dsp_live[i])) {
          return false;
        }
      }
    }
  }
  return true;
}

static bool check_stages(reference *ref) {
  return check_input(ref) == 0 && check_mix(ref) == 0 && check_ramp(ref) == 0 && check_bank(ref);
}

#ifdef R4K_LIVE_REFERENCE
int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "usage: %s dsp_image output_fixture\n", argv[0]);
    return 1;
  }
  reference ref = {.dsp = r4k_dsp_create(argv[1])};
  bool ok = ref.dsp != NULL && r4k_dsp_boot(ref.dsp) == 0 && r4k_dsp_start(ref.dsp) == 0;
  if (ok) {
    ref.file = fopen(argv[2], "wb");
    ok = ref.file != NULL && r4k_fixture_header(ref.file, fixture_magic) && check_stages(&ref) &&
         r4k_fixture_end(ref.file);
    if (ref.file != NULL && fclose(ref.file) != 0) {
      ok = false;
    }
  }
  r4k_dsp_destroy(ref.dsp);
  if (!ok) {
    fprintf(stderr, "%s: fixture capture failed\n", argv[1]);
  }
  return ok ? 0 : 1;
}
#else
int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s fixture\n", argv[0]);
    return 1;
  }
  reference ref = {.file = fopen(argv[1], "rb")};
  if (ref.file == NULL) {
    perror(argv[1]);
    return 1;
  }
  bool ok = r4k_fixture_header(ref.file, fixture_magic);
  if (!ok) {
    fprintf(stderr, "%s: invalid shared DSP fixture header\n", argv[1]);
  } else {
    ok = check_stages(&ref) && r4k_fixture_end(ref.file);
  }
  if (fclose(ref.file) != 0) {
    ok = false;
  }
  if (ok) {
    puts("Shared DSP fixture: DC filter, dry output, mixer and gain ramp match");
  }
  return ok ? 0 : 1;
}
#endif
