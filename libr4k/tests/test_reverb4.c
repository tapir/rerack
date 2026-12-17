/* The Reverb 4 wet path's block fixtures: each case seeds a state's words and
 * feeds a block through the wet process, then compares the rings, peaks, DC
 * words and gain ramp it leaves. R4K_LIVE_REFERENCE records the same cases in
 * the emulator instead of reading them.
 */
#include "r4k_dsp_math.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_reverb4_internal.h"

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

#include <stdlib.h>

static const char fixture_magic[] = "R4KW001";

enum {
  BLOCKS = 64,
  STATE_WORDS = R4K_REVERB4_X_WORDS + R4K_REVERB4_Y_WORDS,
  WET_WORDS = R4K_CHANNELS * R4K_CHUNK_FRAMES,
  STATUS_WORDS = 2 + 2 * R4K_CHUNK_FRAMES,
  BLOCK_WORDS = 3 * WET_WORDS + 4 * R4K_CHANNELS + 16 + 1 + STATUS_WORDS,
};

static int32_t next_word(uint32_t *state) {
  *state = 1664525u * *state + 1013904223u;
  return r4k_s24(*state >> 8);
}

static uint16_t encoded_address(size_t index) {
  return (uint16_t)((index < R4K_REVERB4_X_WORDS ? 0u : 0x8000u) |
                    (index < R4K_REVERB4_X_WORDS ? index : index - R4K_REVERB4_X_WORDS));
}

#ifndef R4K_LIVE_REFERENCE
static void unpack_state(r4k_reverb4_state *state, const uint32_t *words) {
  for (size_t index = 0; index < STATE_WORDS; ++index) {
    r4k_reverb4_word_set(state, encoded_address(index), r4k_s24(words[index]));
  }
}
#endif

/* The status section's words, which the port keeps outside the word view: one
 * phase each, the feedback, the bias and the two modulation words, then the
 * two rings in the order the section fills them. */
static void seed_status(r4k_reverb4_state *state, const uint32_t *words) {
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    state->wet.status_phase[channel] = r4k_s24(words[0x401 + channel]);
    state->wet.status_modulation[channel] = r4k_s24(words[R4K_REVERB4_X_WORDS + 0x436 + channel]);
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      state->wet.status[channel][frame] =
          r4k_s24(words[R4K_REVERB4_X_WORDS + 0x424 + R4K_CHUNK_FRAMES * channel + frame]);
    }
  }
  state->wet.status_feedback = r4k_s24(words[R4K_REVERB4_X_WORDS + 0x434]);
  state->wet.status_bias = r4k_s24(words[R4K_REVERB4_X_WORDS + 0x435]);
}

/* Frame-major ring order for the two 8-frame rings, linear for the dry ring. */
static uint32_t block_word(const r4k_reverb4_state *state, size_t index) {
  if (index < WET_WORDS) {
    return (uint32_t)state->wet.wet[index / R4K_CHANNELS][index % R4K_CHANNELS] & 0xffffffu;
  }
  index -= WET_WORDS;
  if (index < WET_WORDS) {
    return (uint32_t)state->wet.input[index / R4K_CHANNELS][index % R4K_CHANNELS] & 0xffffffu;
  }
  index -= WET_WORDS;
  if (index < WET_WORDS) {
    return (uint32_t)state->wet.dry[index / R4K_CHANNELS][index % R4K_CHANNELS] & 0xffffffu;
  }
  index -= WET_WORDS;
  if (index < R4K_CHANNELS) {
    return (uint32_t)state->wet.peak_in[index] & 0xffffffu;
  }
  index -= R4K_CHANNELS;
  if (index < R4K_CHANNELS) {
    return (uint32_t)state->wet.peak_mix[index] & 0xffffffu;
  }
  index -= R4K_CHANNELS;
  if (index < R4K_CHANNELS) {
    return (uint32_t)state->wet.dc_hi[index] & 0xffffffu;
  }
  index -= R4K_CHANNELS;
  if (index < R4K_CHANNELS) {
    return (uint32_t)state->wet.dc_lo[index] & 0xffffffu;
  }
  index -= R4K_CHANNELS;
  if (index < R4K_REVERB4_GAIN_WORDS) {
    return (uint32_t)state->wet.gain_live[index] & 0xffffffu;
  }
  index -= R4K_REVERB4_GAIN_WORDS;
  if (index == 0) {
    /* The ramp's cursor word is the live ring's address plus its slot. */
    return (uint32_t)(0x400 + state->wet.gain_cursor) & 0xffffffu;
  }
  /* The status section's two phases, then the two rings it fills. */
  if (index < 3) {
    return (uint32_t)state->wet.status_phase[index - 1] & 0xffffffu;
  }
  index -= 3;
  return (uint32_t)state->wet.status[index / R4K_CHUNK_FRAMES][index % R4K_CHUNK_FRAMES] &
         0xffffffu;
}

#ifdef R4K_LIVE_REFERENCE
static uint32_t dsp_block_word(const r4k_dsp *dsp, size_t index) {
  if (index < WET_WORDS) {
    const unsigned frame = (unsigned)index / R4K_CHANNELS;
    const unsigned channel = (unsigned)index % R4K_CHANNELS;
    return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x700 + 8 * frame + channel);
  }
  index -= WET_WORDS;
  if (index < WET_WORDS) {
    const unsigned frame = (unsigned)index / R4K_CHANNELS;
    const unsigned channel = (unsigned)index % R4K_CHANNELS;
    return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x740 + 8 * frame + channel);
  }
  index -= WET_WORDS;
  if (index < WET_WORDS) {
    return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x403 + (uint32_t)index);
  }
  index -= WET_WORDS;
  if (index < R4K_CHANNELS) {
    return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, 0x420 + (uint32_t)index);
  }
  index -= R4K_CHANNELS;
  if (index < R4K_CHANNELS) {
    return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, 0x422 + (uint32_t)index);
  }
  index -= R4K_CHANNELS;
  if (index < R4K_CHANNELS) {
    return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x781 + (uint32_t)index);
  }
  index -= R4K_CHANNELS;
  if (index < R4K_CHANNELS) {
    return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, 0x781 + (uint32_t)index);
  }
  index -= R4K_CHANNELS;
  if (index < 16) {
    return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, 0x400 + (uint32_t)index);
  }
  index -= 16;
  if (index == 0) {
    return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x19);
  }
  index -= 1;
  return r4k_dsp_read(dsp, index < 2 ? DSP56300_MEM_SPACE_X : DSP56300_MEM_SPACE_Y,
                      index < 2 ? 0x401 + (uint32_t)index : 0x424 + (uint32_t)(index - 2));
}
#endif

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  if (argc != 3) {
    fprintf(stderr, "usage: %s image fixture\n", argv[0]);
    return EXIT_FAILURE;
  }
  const char *fixture_path = argv[2];
#else
  if (argc != 2) {
    fprintf(stderr, "usage: %s fixture\n", argv[0]);
    return EXIT_FAILURE;
  }
  const char *fixture_path = argv[1];
#endif
#ifdef R4K_LIVE_REFERENCE
  FILE *file = fopen(fixture_path, "wb");
#else
  FILE *file = fopen(fixture_path, "rb");
#endif
  if (file == NULL) {
    perror(fixture_path);
    return EXIT_FAILURE;
  }
  static r4k_reverb4_state state;
  bool ok = r4k_fixture_header(file, fixture_magic);
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp *dsp = r4k_dsp_create(argv[1]);
  ok = ok && dsp != NULL && r4k_dsp_boot(dsp) == 0 && r4k_dsp_start(dsp) == 0;
  /* P:0x310/0x311 is the dispatch gate. `jmp $02d8` + nop clears memory for
   * 256 gate calls; after the clear DSP code writes nop to P:0x310 and, with
   * the host's nop at P:0x311, execution falls through into the wet engine at
   * P:0x312. Keep the half-scale stub (nop + rts) so this test compares the
   * wet path without the engine. The recorder must link the patched xemu
   * build used by the factory harness: the older library mishandles the
   * (Rn)-Nn update, so the ISR gain ramp walks the wrong words. */
  if (ok) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_P, 0x310, 0x000000);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_P, 0x311, 0x00000c);
  }
  /* The words the boot leaves at zero would hide the status section's own
   * path: its scale at Y:0x40c, the two words at Y:0x436/0x437 that carry each
   * ring's step and the phases at X:0x401/0x402. The scale takes 0x800000, the
   * value a host run leaves, whose own negation is itself. */
  const uint32_t overrides[][2] = {
      {0x400, 0x7ae148}, {0x401, 0x7ae148}, {0x402, 0x400000}, {0x403, 0x300000},
      {0x404, 0x400000}, {0x405, 0x300000}, {0x408, 0x0f0000}, {0x409, 0x0e0000},
      {0x448, 0x100000}, {0x40c, 0x800000}, {0x436, 0x300000}, {0x437, 0xe00000},
  };
  for (size_t i = 0; ok && i < sizeof(overrides) / sizeof(*overrides); ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, overrides[i][0], overrides[i][1]);
  }
  if (ok) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x401, 0x246715);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x402, 0x0f1ac3);
  }
  uint32_t seed_words[STATE_WORDS] = {0};
  for (size_t i = 0; ok && i < STATE_WORDS; ++i) {
    const uint16_t encoded = encoded_address(i);
    seed_words[i] = r4k_dsp_read(dsp, (encoded >> 15) ? DSP56300_MEM_SPACE_Y : DSP56300_MEM_SPACE_X,
                                 encoded & 0x7fffu);
    r4k_reverb4_word_set(&state, encoded, r4k_s24(seed_words[i]));
    ok = r4k_preset_write_word(file, seed_words[i]);
  }
  seed_status(&state, seed_words);
#else
  uint32_t seed_words[STATE_WORDS] = {0};
  for (size_t i = 0; ok && i < STATE_WORDS; ++i) {
    if (!r4k_preset_read_word(file, &seed_words[i])) {
      fputs("incomplete Reverb4 seed\n", stderr);
      ok = false;
      break;
    }
  }
  unpack_state(&state, seed_words);
  seed_status(&state, seed_words);
#endif
  uint32_t seed = 0x9e3779b9u;
  for (int block = 0; ok && block < BLOCKS; ++block) {
    r4k_reverb4_signal input;
    r4k_reverb4_signal wet;
    r4k_reverb4_signal mixed;
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
        input.sample[channel][frame] = next_word(&seed);
      }
    }
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_input live_input;
    r4k_dsp_output live_output;
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
        live_input.samples[channel][frame] = (uint32_t)input.sample[channel][frame] & 0xffffffu;
      }
    }
    ok = r4k_dsp_block(dsp, &live_input, &live_output) == 0;
#endif
    /* The interrupt produces status before gliding the live gains. */
    const int32_t status_scale = state.wet.gain_live[R4K_REVERB4_GAIN_STATUS];
    r4k_reverb4_wet_process(&state, NULL, &input, &wet, &mixed);
    r4k_reverb4_status_process(&state, status_scale);
    for (size_t i = 0; ok && i < BLOCK_WORDS; ++i) {
      const uint32_t native = block_word(&state, i);
#ifdef R4K_LIVE_REFERENCE
      ok = r4k_fixture_check_word(file, "Reverb4 wet", (size_t)block * BLOCK_WORDS + i, native,
                                  dsp_block_word(dsp, i));
#else
      ok = r4k_fixture_check_word(file, "Reverb4 wet", (size_t)block * BLOCK_WORDS + i, native, 0);
#endif
    }
  }
  ok = ok && r4k_fixture_end(file);
  if (fclose(file) != 0) {
    ok = false;
  }
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp_destroy(dsp);
#endif
  if (!ok) {
    return EXIT_FAILURE;
  }
  puts("reverb4 wet path matches the DSP");
  return EXIT_SUCCESS;
}
