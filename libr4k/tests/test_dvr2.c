/* DVR-2 stage oracle: the front end and the mixer the audio ISR runs around
 * the wet tank. The emulator executes each stage as its own fragment at the
 * addresses the firmware's boot leaves in its pointers, and the tank is
 * replaced on both sides by an explicit pass-through of the wet belt into the
 * belt the mixer reads. The tank sections have their own fixtures, so this
 * file never depends on their history.
 */
#include "r4k_dvr2.h"
#include "r4k_dvr2_internal.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"

#include <stdlib.h>

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

static const char fixture_magic[] = "R4KDV204";

enum {
  WORD_MASK = 0xffffff,
  SETUP_WORDS = 11,
  BLOCKS = 64,
  TRIALS = 16,
  /* The firmware's live words: the boot's pointers and DC coefficient from
   * P:0x081a..P:0x0853, plus the gain, rotation and mixer words a preset load
   * writes. */
  WET_BLOCK = 0x740,
  MIX_BLOCK = 0x700,
  DRY_BLOCK = 0x409,
  INPUT_GAIN = 0x420,
  MIX_GAIN = 0x422,
  ROTATION = 0x428,
  OUTPUT_GAIN = 0x42a,
  WET_PEAK = 0x440,
  MIX_PEAK = 0x442,
  DC_COEFFICIENT = 0x005,
  DC_HISTORY = 0x781,
  AUDIO_WINDOW = 0x5101,
};

typedef struct {
  FILE *file;
#ifdef R4K_LIVE_REFERENCE
  struct r4k_dsp *dsp;
#endif
} reference;

#ifdef R4K_LIVE_REFERENCE
/* The stage words the setup list applies: the boot's DC coefficient and the
 * gain, rotation and mixer words a preset load writes. The recorder sets them
 * in the firmware and stores the words it reads back; the checker sets the same
 * words in a reset state. The wet and dry pairs differ so a swapped channel or
 * a swapped contribution changes the output. */
static const struct {
  int space;
  uint32_t address;
  uint32_t word;
} setup_words[SETUP_WORDS] = {
    {1, DC_COEFFICIENT, 0xfff76c}, {1, INPUT_GAIN, 0x7f0000},      {1, INPUT_GAIN + 1, 0x810000},
    {1, MIX_GAIN, 0x600000},       {1, MIX_GAIN + 1, 0x7ff000},    {1, MIX_GAIN + 2, 0x200000},
    {1, MIX_GAIN + 3, 0x400100},   {1, ROTATION, 0x080000},        {1, ROTATION + 1, 0x100000},
    {1, OUTPUT_GAIN, 0x040000},    {1, OUTPUT_GAIN + 1, 0x080000},
};
#endif

static uint32_t random_word(uint32_t *state) {
  *state = 1664525u * *state + 1013904223u;
  return *state >> 8;
}

static void make_input(unsigned block, uint32_t *seed, int32_t input[R4K_CHUNK_FRAMES * 2]) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    switch (block % 4) {
    case 0:
      input[2 * frame] = (int32_t)0x800000;
      input[2 * frame + 1] = 0x7fffff;
      break;
    case 1:
      input[2 * frame] = 0x7fffff;
      input[2 * frame + 1] = (int32_t)0x800000;
      break;
    case 2:
      input[2 * frame] = (int32_t)(random_word(seed) & WORD_MASK);
      input[2 * frame + 1] = (int32_t)(random_word(seed) & WORD_MASK);
      break;
    default:
      input[2 * frame] = 0;
      input[2 * frame + 1] = 0;
      break;
    }
  }
}

#ifdef R4K_LIVE_REFERENCE
/* The fragments only address these words while the boot leaves them here. */
static bool recorder_state(const struct r4k_dsp *dsp) {
  if (r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x1a) != AUDIO_WINDOW ||
      r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x1c) != WET_BLOCK ||
      r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x1d) != MIX_BLOCK ||
      r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x1e) != DRY_BLOCK ||
      r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, DC_COEFFICIENT) != 0xfff76c) {
    fputs("DVR2 boot pointers differ\n", stderr);
    return false;
  }
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      if (r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, WET_BLOCK + 8 * frame + channel) != 0 ||
          r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, MIX_BLOCK + 8 * frame + channel) != 0 ||
          r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, DRY_BLOCK + 2 * frame + channel) != 0) {
        fputs("DVR2 boot belts are not silent\n", stderr);
        return false;
      }
    }
  }
  for (unsigned i = 0; i < 4; ++i) {
    if (r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, WET_PEAK + i) != 0) {
      fputs("DVR2 boot peaks are not cleared\n", stderr);
      return false;
    }
  }
  for (uint32_t i = 0; i < 2; ++i) {
    if (r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, DC_HISTORY + i) != 0 ||
        r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, DC_HISTORY + i) != 0) {
      fputs("DVR2 boot filter history is not silent\n", stderr);
      return false;
    }
  }
  return true;
}
#endif

static bool seed_setup(reference *ref, r4k_dvr2_state *state) {
  for (unsigned i = 0; i < SETUP_WORDS; ++i) {
    uint32_t space;
    uint32_t address;
    uint32_t word;
#ifdef R4K_LIVE_REFERENCE
    space = (uint32_t)setup_words[i].space;
    address = setup_words[i].address;
    r4k_dsp_write(ref->dsp, (Dsp56300MemSpace)space, address, setup_words[i].word);
    word = r4k_dsp_read(ref->dsp, (Dsp56300MemSpace)space, address);
    if (!r4k_preset_write_word(ref->file, space) || !r4k_preset_write_word(ref->file, address) ||
        !r4k_preset_write_word(ref->file, word)) {
      return false;
    }
#else
    if (!r4k_preset_read_word(ref->file, &space) || !r4k_preset_read_word(ref->file, &address) ||
        !r4k_preset_read_word(ref->file, &word)) {
      return false;
    }
#endif
    if (space > 1 || address >= R4K_DVR2_WORDS) {
      fprintf(stderr, "unexpected coefficient %u:%06x\n", space, address);
      return false;
    }
    r4k_dvr2_bank_write(state, (int)space, address, (int32_t)word);
  }
  return true;
}

static uint32_t reference_word(const reference *ref, int space, uint32_t address, uint32_t native) {
#ifdef R4K_LIVE_REFERENCE
  (void)native;
  return r4k_dsp_read(ref->dsp, (Dsp56300MemSpace)space, address);
#else
  (void)ref;
  (void)space;
  (void)address;
  return native;
#endif
}

static bool check_block(reference *ref, r4k_dvr2_state *state,
                        const int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS], size_t base) {
#ifdef R4K_LIVE_REFERENCE
  uint32_t aperture_dsp[R4K_CHANNELS][R4K_CHUNK_FRAMES] = {{0}};
  r4k_dsp_output published = {0};
  r4k_dsp_input dsp_input = {0};
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      dsp_input.samples[channel][frame] =
          (uint32_t)input[frame * R4K_CHANNELS + channel] & WORD_MASK;
    }
  }
  if (r4k_dsp_run_dvr2_front(ref->dsp, &dsp_input, &published) != 0) {
    fputs("firmware did not finish the DVR2 front end\n", stderr);
    return false;
  }
  memcpy(aperture_dsp, published.samples, sizeof aperture_dsp);
#endif
  int32_t aperture[R4K_CHANNELS * R4K_CHUNK_FRAMES] = {0};
  r4k_dvr2_input(state, input, aperture);
  /* The aperture streams are channel-major, the belts frame-major. */
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      const size_t index = base + (size_t)frame * R4K_CHANNELS + channel;
      uint32_t word = 0;
#ifdef R4K_LIVE_REFERENCE
      word = aperture_dsp[channel][frame];
#endif
      if (!r4k_fixture_check_word(
              ref->file, "aperture", index,
              (uint32_t)aperture[channel * R4K_CHUNK_FRAMES + frame] & WORD_MASK, word)) {
        return false;
      }
    }
  }
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const size_t index = base + (size_t)frame * R4K_CHANNELS + channel;
      const uint32_t address = WET_BLOCK + 8 * frame + channel;
      const uint32_t native = (uint32_t)r4k_dvr2_bank_read(state, 0, address) & WORD_MASK;
      if (!r4k_fixture_check_word(ref->file, "wet", index, native,
                                  reference_word(ref, 0, address, native))) {
        return false;
      }
    }
  }
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const size_t index = base + (size_t)frame * R4K_CHANNELS + channel;
      const uint32_t address = DRY_BLOCK + 2 * frame + channel;
      const uint32_t native = (uint32_t)r4k_dvr2_bank_read(state, 0, address) & WORD_MASK;
      if (!r4k_fixture_check_word(ref->file, "dry", index, native,
                                  reference_word(ref, 0, address, native))) {
        return false;
      }
    }
  }
  /* The tank is a pass-through here: both sides hand the front end's wet belt
   * to the mixer at the address the tank would use. */
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const uint32_t source = WET_BLOCK + 8 * frame + channel;
      const uint32_t target = MIX_BLOCK + 8 * frame + channel;
      r4k_dvr2_bank_write(state, 0, target, r4k_dvr2_bank_read(state, 0, source));
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(ref->dsp, DSP56300_MEM_SPACE_X, target,
                    r4k_dsp_read(ref->dsp, DSP56300_MEM_SPACE_X, source));
#endif
    }
  }
#ifdef R4K_LIVE_REFERENCE
  if (r4k_dsp_run_dvr2_tail(ref->dsp) != 0) {
    fputs("firmware did not finish the DVR2 mixer\n", stderr);
    return false;
  }
#endif
  r4k_dvr2_output(state);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const size_t index = base + (size_t)frame * R4K_CHANNELS + channel;
      const uint32_t address = MIX_BLOCK + 8 * frame + channel;
      const uint32_t native = (uint32_t)r4k_dvr2_bank_read(state, 0, address) & WORD_MASK;
      if (!r4k_fixture_check_word(ref->file, "mix", index, native,
                                  reference_word(ref, 0, address, native))) {
        return false;
      }
    }
  }
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    const uint32_t native = (uint32_t)r4k_dvr2_bank_read(state, 1, WET_PEAK + channel) & WORD_MASK;
    if (!r4k_fixture_check_word(ref->file, "wet peak", base + channel, native,
                                reference_word(ref, 1, WET_PEAK + channel, native))) {
      return false;
    }
  }
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    const uint32_t native = (uint32_t)r4k_dvr2_bank_read(state, 1, MIX_PEAK + channel) & WORD_MASK;
    if (!r4k_fixture_check_word(ref->file, "mix peak", base + channel, native,
                                reference_word(ref, 1, MIX_PEAK + channel, native))) {
      return false;
    }
  }
  return true;
}

static bool check_mix_trial(reference *ref, r4k_dvr2_state *state, size_t trial) {
  const unsigned base[] = {MIX_BLOCK, DRY_BLOCK};
  const unsigned stride[] = {8, 2};
#ifdef R4K_LIVE_REFERENCE
  static const uint32_t edge[R4K_CHUNK_FRAMES] = {0,        1,        0x7fffff, 0x800000,
                                                  0xfffffe, 0xffffff, 0x400000, 0xc00000};
  static const uint32_t edge_gains[4] = {0x800000, 0x400000, 0xc00000, 0x200000};
  uint32_t seed = 0x9e3779b9u + (uint32_t)trial;
#endif
  for (unsigned signal = 0; signal < 2; signal++) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; frame++) {
      for (unsigned channel = 0; channel < R4K_CHANNELS; channel++) {
        const uint32_t address = (uint32_t)(base[signal] + stride[signal] * frame + channel);
        uint32_t word;
#ifdef R4K_LIVE_REFERENCE
        if ((signal == 0) == (trial % 2 == 0)) {
          word = edge[frame];
        } else {
          word = random_word(&seed) & WORD_MASK;
        }
        r4k_dsp_write(ref->dsp, DSP56300_MEM_SPACE_X, address, word);
        if (!r4k_preset_write_word(ref->file, word)) {
          return false;
        }
#else
        if (!r4k_preset_read_word(ref->file, &word)) {
          return false;
        }
#endif
        r4k_dvr2_bank_write(state, 0, address, (int32_t)word);
      }
    }
  }
  for (unsigned i = 0; i < 4; i++) {
    uint32_t word;
#ifdef R4K_LIVE_REFERENCE
    word = trial % 4 == 0 ? edge_gains[i] : random_word(&seed) & WORD_MASK;
    r4k_dsp_write(ref->dsp, DSP56300_MEM_SPACE_Y, MIX_GAIN + i, word);
    if (!r4k_preset_write_word(ref->file, word)) {
      return false;
    }
#else
    if (!r4k_preset_read_word(ref->file, &word)) {
      return false;
    }
#endif
    r4k_dvr2_bank_write(state, 1, MIX_GAIN + i, (int32_t)word);
  }
  r4k_dvr2_bank_write(state, 1, MIX_PEAK, 0);
  r4k_dvr2_bank_write(state, 1, MIX_PEAK + 1, 0);
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp_write(ref->dsp, DSP56300_MEM_SPACE_Y, MIX_PEAK, 0);
  r4k_dsp_write(ref->dsp, DSP56300_MEM_SPACE_Y, MIX_PEAK + 1, 0);
  if (r4k_dsp_run_dvr2_tail(ref->dsp) != 0) {
    fprintf(stderr, "firmware did not finish mix trial %zu\n", trial);
    return false;
  }
#endif
  r4k_dvr2_output(state);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const size_t index =
          trial * R4K_CHUNK_FRAMES * R4K_CHANNELS + (size_t)frame * R4K_CHANNELS + channel;
      const uint32_t address = MIX_BLOCK + 8 * frame + channel;
      const uint32_t native = (uint32_t)r4k_dvr2_bank_read(state, 0, address) & WORD_MASK;
      if (!r4k_fixture_check_word(ref->file, "fragment mix", index, native,
                                  reference_word(ref, 0, address, native))) {
        return false;
      }
    }
  }
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    const size_t index = trial * R4K_CHANNELS + channel;
    const uint32_t native = (uint32_t)r4k_dvr2_bank_read(state, 1, MIX_PEAK + channel) & WORD_MASK;
    if (!r4k_fixture_check_word(ref->file, "fragment peak", index, native,
                                reference_word(ref, 1, MIX_PEAK + channel, native))) {
      return false;
    }
  }
  return true;
}

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  if (argc != 3) {
    fprintf(stderr, "usage: %s dsp_dvr2.be24.bin fixture.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  struct r4k_dsp *dsp = r4k_dsp_create(argv[1]);
  if (dsp == NULL || r4k_dsp_boot(dsp) != 0 || r4k_dsp_start(dsp) != 0 || !recorder_state(dsp)) {
    r4k_dsp_destroy(dsp);
    return EXIT_FAILURE;
  }
  FILE *file = fopen(argv[2], "wb");
#else
  if (argc != 2) {
    fprintf(stderr, "usage: %s fixture.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  FILE *file = fopen(argv[1], "rb");
#endif
  if (file == NULL) {
    perror(argv[argc - 1]);
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_destroy(dsp);
#endif
    return EXIT_FAILURE;
  }
  reference ref = {.file = file};
#ifdef R4K_LIVE_REFERENCE
  ref.dsp = dsp;
#endif
  static r4k_dvr2_state state;
  r4k_dvr2_reset(&state);
  bool ok = r4k_fixture_header(file, fixture_magic);
#ifdef R4K_LIVE_REFERENCE
  ok = ok && r4k_preset_write_word(file, SETUP_WORDS) && r4k_preset_write_word(file, BLOCKS) &&
       r4k_preset_write_word(file, TRIALS);
  ok = ok && seed_setup(&ref, &state);
#else
  uint32_t setup_count = 0, block_count = 0, trial_count = 0;
  ok = ok && r4k_preset_read_word(file, &setup_count) && r4k_preset_read_word(file, &block_count) &&
       r4k_preset_read_word(file, &trial_count);
  if (ok && (setup_count != SETUP_WORDS || block_count != BLOCKS || trial_count != TRIALS)) {
    fputs("unexpected DVR2 fixture counts\n", stderr);
    ok = false;
  }
  ok = ok && seed_setup(&ref, &state);
#endif
  uint32_t seed = 0x12345678;
  for (uint32_t block = 0; ok && block < BLOCKS; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    make_input(block, &seed, input);
    ok = check_block(&ref, &state, input, (size_t)block * R4K_CHUNK_FRAMES * R4K_CHANNELS);
  }
  for (uint32_t trial = 0; ok && trial < TRIALS; ++trial) {
    ok = check_mix_trial(&ref, &state, trial);
  }
  ok = ok && r4k_fixture_end(file);
  if (fclose(file) != 0) {
    ok = false;
  }
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp_destroy(dsp);
#endif
  if (ok) {
    puts("DVR2 fixture: front end, mixer and output stages match");
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
