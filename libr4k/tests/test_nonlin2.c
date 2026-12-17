/* NonLin2's audio interrupt run from captured state: the eight-frame block the
 * algorithm's ISR computes, its four aperture streams, the ring cursors it
 * leaves and a hash of the low map and of the delay memory, against the
 * emulated dsp_nonlin2 image.
 *
 * The recorder patches the image the way a preset load does, seeds its low
 * banks with the setup's coefficients, the live gains on their targets and a
 * pattern in the history, starts both ring families a few words before their
 * wraps, and stores the words the image holds. The replay applies them to a
 * reset state, so the fixture carries the state it pins rather than a second
 * generator that could drift from the firmware. The delay memory is 0x38000
 * words and comes from one function of the address on both sides; the fixture
 * carries its hash.
 *
 * The two cases take the single rate diffuser and the double rate one: the
 * first walks its rings down over a wrap, the second enters the predelay
 * window from the top and wraps the decimator and interpolator cursors.
 */
#include "r4k_dsp_math.h"
#include "r4k_fixture_stream.h"
#include "r4k_nonlin2.h"
#include "r4k_nonlin2_internal.h"
#include "r4k_nonlin2_setup.h"
#include "r4k_preset_io.h"
#include "r4k_test_hash.h"

#include <stdlib.h>

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

struct r4k_dsp;

enum {
  BLOCKS = 12,
  CASES = 2,
  LOW_WORDS = 0x800,
  WORD_MASK = 0xffffff,
  APERTURE_WORDS = 4 * R4K_CHUNK_FRAMES,
  MAP_WORDS = 1740,
  ARENA_BASE = 0x180000,
  ARENA_WORDS = R4K_NONLIN2_LONG_WORDS + R4K_NONLIN2_RINGS * R4K_NONLIN2_RING_WORDS,
  CURSOR = 0x009,
  LIVE_GAINS = 0x500,
  GAIN_TARGETS = 0x510,
};

/* The host aperture the ISR reads its samples from. */
enum { APERTURE_INPUT = 0x5101 };

typedef struct {
  const char *description;
  unsigned rate;
  uint32_t cursor;
  uint32_t rings[R4K_NONLIN2_RINGS];
  uint32_t decimator;
  uint32_t interpolator[R4K_CHANNELS];
} kernel_case;

/* A few words before each wrap: the diffuser steps down once per engine call,
 * the allpass cursor up, and the predelay window is entered from the top. */
static const kernel_case k_cases[CASES] = {
    {"NonLin2 kernel: single rate diffuser from the far end of both rings",
     48000,
     0x180001,
     {0x1a0001, 0x1a8003, 0x1b7ffd},
     0x400 + 197,
     {0x400 + 97, 0x480 + 99}},
    {"NonLin2 kernel: double rate diffuser from the top of the predelay window",
     96000,
     0x19ff00,
     {0x1a7ffc, 0x1afffe, 0x1b0002},
     0x400 + 3,
     {0x400 + 1, 0x480 + 97}},
};

#ifdef R4K_LIVE_REFERENCE
static const r4k_nonlin2_setup_raw k_raw = {
    .attack = 30,
    .hold = 80,
    .release = 60,
    .pre_delay = 20,
    .style = 7,
    .diffuse = 60,
    .width = 75,
    .lo_cut = 30,
    .hi_cut = 180,
    .twist_type = 5,
    .twist_ratio = 30,
    .wet_level = 0,
    .dry_level = 0,
    .dry_enabled = true,
};
#endif

/* The words both sides keep: the port's map also holds the interrupt's saved
 * register at X:0x010, the DC filter's 32-bit accumulator at X:0x781 (the port
 * keeps that beside the map) and the image's scratch words in the head of the
 * Y bank. */
static bool low_compared(bool y, unsigned address) {
  if (r4k_nonlin2_low_offset(y, address) == SIZE_MAX) {
    return false;
  }
  if (!y) {
    return address != 0x010 && address != 0x781 && address != 0x782;
  }
  return address >= 0x00d || address == 0x005 || address == 0x00a || address == 0x00b;
}

static size_t low_mapped(void) {
  size_t count = 0;
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (unsigned address = 0; address < LOW_WORDS; ++address) {
      count += low_compared(bank != 0, address) ? 1u : 0u;
    }
  }
  return count;
}

static uint64_t hash_word(uint64_t hash, uint32_t word) {
  const uint8_t bytes[] = {(uint8_t)(word >> 16), (uint8_t)(word >> 8), (uint8_t)word};
  return r4k_test_hash_bytes(hash, bytes, sizeof bytes);
}

/* The history both sides start from: the delay memory is far too large to
 * store, so it is one function of the address, hashed instead of captured. */
static uint32_t arena_word(uint32_t address) {
  uint32_t word = (address + 0x9e3779b9u) * 2654435761u;
  word ^= word >> 15;
  word *= 2246822519u;
  word ^= word >> 13;
  return word & WORD_MASK;
}

#ifdef R4K_LIVE_REFERENCE
static uint32_t history_word(unsigned key) {
  uint32_t word = (uint32_t)key * 2654435761u + 0x5bd1e995u;
  word ^= word >> 15;
  word *= 2246822519u;
  word ^= word >> 13;
  return word & WORD_MASK;
}
#endif

/* The delay window as the kernel addresses it: the long ring, then the three
 * diffuser and allpass rings, one segment per record. */
static const int32_t *arena_segment(const r4k_nonlin2_state *state, unsigned segment) {
  return segment == 0 ? state->long_ring : state->ring[segment - 1];
}

static size_t arena_words(unsigned segment) {
  return segment == 0 ? R4K_NONLIN2_LONG_WORDS : R4K_NONLIN2_RING_WORDS;
}

static uint32_t arena_segment_base(unsigned segment) {
  return ARENA_BASE +
         (segment == 0 ? 0 : R4K_NONLIN2_LONG_WORDS + (segment - 1) * R4K_NONLIN2_RING_WORDS);
}

static uint64_t low_hash(const r4k_nonlin2_state *state) {
  uint64_t hash = R4K_TEST_HASH_SEED;
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (unsigned address = 0; address < LOW_WORDS; ++address) {
      if (!low_compared(bank != 0, address)) {
        continue;
      }
      hash = hash_word(hash, (uint32_t)r4k_nonlin2_read_low(state, bank != 0, address) & WORD_MASK);
    }
  }
  return hash;
}

static uint64_t arena_hash(const r4k_nonlin2_state *state) {
  uint64_t hash = R4K_TEST_HASH_SEED;
  for (unsigned segment = 0; segment < 1 + R4K_NONLIN2_RINGS; ++segment) {
    const int32_t *arena = arena_segment(state, segment);
    for (size_t i = 0; i < arena_words(segment); ++i) {
      hash = hash_word(hash, (uint32_t)arena[i] & WORD_MASK);
    }
  }
  return hash;
}

/* The cursors repeat what the hashes cover, so a wrap that lands on the wrong
 * slot names itself instead of a hash. */
static const struct {
  bool y;
  uint16_t address;
} k_cursors[] = {
    {false, CURSOR}, {true, 0x102},  {true, 0x106},  {true, 0x107},
    {false, 0x00b},  {false, 0x00c}, {false, 0x00d},
};

enum { CURSOR_WORDS = sizeof k_cursors / sizeof *k_cursors };

static bool check_hash(FILE *file, const char *stage, size_t index, uint64_t native,
                       uint64_t expected) {
#ifdef R4K_LIVE_REFERENCE
  (void)stage;
  (void)index;
  (void)native;
  return r4k_preset_write_word(file, (uint32_t)(expected & WORD_MASK)) &&
         r4k_preset_write_word(file, (uint32_t)((expected >> 24) & WORD_MASK)) &&
         r4k_preset_write_word(file, (uint32_t)(expected >> 48));
#else
  (void)expected;
  uint32_t low, middle, high;
  if (!r4k_preset_read_word(file, &low) || !r4k_preset_read_word(file, &middle) ||
      !r4k_preset_read_word(file, &high) || high > 0xffffu) {
    fprintf(stderr, "%s hash %zu: incomplete fixture\n", stage, index);
    return false;
  }
  const uint64_t value = (uint64_t)low | (uint64_t)middle << 24 | (uint64_t)high << 48;
  if (native != value) {
    fprintf(stderr, "%s hash %zu: C %016" PRIx64 " != DSP %016" PRIx64 "\n", stage, index, native,
            value);
    return false;
  }
  return true;
#endif
}

/* Firmware metadata: written by the recorder, checked by the replay. */
static bool meta_word(FILE *file, const char *what, uint32_t value) {
#ifdef R4K_LIVE_REFERENCE
  (void)what;
  return r4k_preset_write_word(file, value);
#else
  uint32_t word;
  if (!r4k_preset_read_word(file, &word) || word != value) {
    fprintf(stderr, "NonLin2 kernel: unexpected %s\n", what);
    return false;
  }
  return true;
#endif
}

#ifdef R4K_LIVE_REFERENCE
/* The low map words the seed takes from a pattern rather than the image's
 * cold state: the filter histories and the two aperture blocks. The DC
 * filter's accumulator at X:0x781 stays silent: the port keeps it beside the
 * map and starts it at zero. */
static bool history_address(bool y, unsigned address) {
  if (!y) {
    return (address >= 0x100 && address <= 0x11d) || (address >= 0x400 && address <= 0x4c7) ||
           (address >= 0x594 && address <= 0x5af) || (address >= 0x700 && address <= 0x780);
  }
  return (address >= 0x400 && address <= 0x4e3) || (address >= 0x524 && address <= 0x533);
}

static void put(struct r4k_dsp *dsp, bool y, unsigned address, uint32_t word) {
  r4k_dsp_write(dsp, y ? DSP56300_MEM_SPACE_Y : DSP56300_MEM_SPACE_X, address, word);
}

static uint32_t get(const struct r4k_dsp *dsp, bool y, unsigned address) {
  return r4k_dsp_read(dsp, y ? DSP56300_MEM_SPACE_Y : DSP56300_MEM_SPACE_X, address);
}

/* The words the kernel starts from beyond the image's cold state: the setup's
 * coefficients, the live gains settled on their targets, the case's cursors
 * and a pattern in the history the cold init leaves silent.
 *
 * The load also patches P:0x02fc, the `jmp` that closes the mid helper, to a
 * nop so the helper falls through into the engine. Without it the image runs a
 * mid-only diffuser with no delay window. X:0x05 is left clear: the handler it
 * gates copies a staged edit from X:0x0100, and nothing is staged here. */
static bool seed_state(struct r4k_dsp *dsp, const kernel_case *test,
                       const r4k_nonlin2_config *config) {
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_P, 0x2fc, 0);
  for (unsigned i = 0; i < R4K_NONLIN2_COEF_SPANS; ++i) {
    const r4k_nonlin2_coef_span *span = &r4k_nonlin2_coef_spans[i];
    for (unsigned word = 0; word < span->words; ++word) {
      put(dsp, span->y, span->address + word, (uint32_t)config->coef[span->index + word]);
    }
  }
  for (unsigned i = 0; i < R4K_NONLIN2_LIVE_GAIN_WORDS; ++i) {
    put(dsp, true, LIVE_GAINS + i, get(dsp, true, GAIN_TARGETS + i));
  }
  put(dsp, false, 0x00a, (uint32_t)config->coef[R4K_NONLIN2_HALF_RATE]);
  put(dsp, false, CURSOR, test->cursor);
  put(dsp, true, 0x102, test->rings[0]);
  put(dsp, true, 0x106, test->rings[1]);
  put(dsp, true, 0x107, test->rings[2]);
  put(dsp, false, 0x00b, test->decimator);
  put(dsp, false, 0x00c, test->interpolator[0]);
  put(dsp, false, 0x00d, test->interpolator[1]);
  /* The DC filter's accumulator starts silent: the port keeps it outside the
   * map, so nothing about it comes from the captured words. */
  put(dsp, false, 0x781, 0);
  put(dsp, false, 0x782, 0);
  put(dsp, true, 0x781, 0);
  put(dsp, true, 0x782, 0);
  /* The final allpass modulation constants and the cleared peak holds. */
  static const struct {
    unsigned address;
    uint32_t word;
  } fixed[] = {{0x520, 0},        {0x521, 0},        {0x522, 0},        {0x523, 0},
               {0x534, 0x0b2d9d}, {0x535, 0x361963}, {0x536, 0x001000}, {0x537, 0x002000}};
  for (unsigned i = 0; i < sizeof fixed / sizeof *fixed; ++i) {
    put(dsp, true, fixed[i].address, fixed[i].word);
  }
  for (unsigned bank = 0; bank < 2; ++bank) {
    const bool y = bank != 0;
    for (unsigned address = 0; address < LOW_WORDS; ++address) {
      if (!low_compared(y, address) || !history_address(y, address)) {
        continue;
      }
      put(dsp, y, address, history_word(y ? 0x10000u + address : address));
    }
  }
  for (unsigned segment = 0; segment < 1 + R4K_NONLIN2_RINGS; ++segment) {
    const uint32_t base = arena_segment_base(segment);
    for (size_t i = 0; i < arena_words(segment); ++i) {
      put(dsp, false, base + (uint32_t)i, arena_word(base + (uint32_t)i));
    }
  }
  return get(dsp, false, CURSOR) == test->cursor && get(dsp, true, 0x102) == test->rings[0] &&
         get(dsp, true, 0x106) == test->rings[1] && get(dsp, true, 0x107) == test->rings[2];
}
#endif

/* The captured words: the recorder stores what the image holds and applies the
 * same words to the port, the replay reads them back. Both sides then take the
 * delay memory from the shared pattern and resume every ring on its slot. */
static bool transfer_seed(FILE *file, r4k_nonlin2_state *native, const struct r4k_dsp *dsp) {
  for (unsigned bank = 0; bank < 2; ++bank) {
    const bool y = bank != 0;
    for (unsigned address = 0; address < LOW_WORDS; ++address) {
      if (!low_compared(y, address)) {
        continue;
      }
      uint32_t word;
#ifdef R4K_LIVE_REFERENCE
      word = get(dsp, y, address);
      if (!r4k_preset_write_word(file, word)) {
        return false;
      }
#else
      (void)dsp;
      if (!r4k_preset_read_word(file, &word)) {
        return false;
      }
#endif
      r4k_nonlin2_store_low(native, y, address, r4k_s24(word));
    }
  }
  for (unsigned segment = 0; segment < 1 + R4K_NONLIN2_RINGS; ++segment) {
    int32_t *arena = segment == 0 ? native->long_ring : native->ring[segment - 1];
    const uint32_t base = arena_segment_base(segment);
    for (size_t i = 0; i < arena_words(segment); ++i) {
      arena[i] = r4k_s24(arena_word(base + (uint32_t)i));
    }
  }
  /* The kernel keeps its delay cursors beside the map and writes the map copy:
   * the captured words name the slot each ring resumes from. */
  static const unsigned map_word[R4K_NONLIN2_RINGS] = {0x102, 0x106, 0x107};
  native->long_ptr = (uint32_t)r4k_nonlin2_read_low(native, false, CURSOR);
  for (unsigned ring = 0; ring < R4K_NONLIN2_RINGS; ++ring) {
    native->ring_ptr[ring] = (uint32_t)r4k_nonlin2_read_low(native, true, map_word[ring]);
  }
  return true;
}

/* Eight stereo frames of the coverage signal: an impulse, a full-scale square
 * and noise around the silence that lets the tail settle. */
static void make_input(unsigned block, uint32_t *seed,
                       int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS]) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      uint32_t word;
      switch (block % 4) {
      case 1:
        word = frame == 0 ? (channel == 0 ? 0x7fffff : 0x800000) : 0;
        break;
      case 2:
        word = (frame + channel) % 2 == 0 ? 0x7fffff : 0x800000;
        break;
      case 3:
        *seed = 1664525u * *seed + 1013904223u;
        word = *seed >> 8;
        break;
      default:
        word = 0;
        break;
      }
      input[frame * R4K_CHANNELS + channel] = r4k_s24(word);
    }
  }
}

static bool check_arena(FILE *file, const r4k_nonlin2_state *native, const struct r4k_dsp *dsp,
                        unsigned block) {
  uint64_t dsp_hash = 0;
#ifdef R4K_LIVE_REFERENCE
  dsp_hash = R4K_TEST_HASH_SEED;
  for (uint32_t address = ARENA_BASE; address < ARENA_BASE + ARENA_WORDS; ++address) {
    dsp_hash = hash_word(dsp_hash, get(dsp, false, address));
  }
#else
  (void)dsp;
#endif
  return check_hash(file, "NonLin2 delay memory", block, arena_hash(native), dsp_hash);
}

static bool check_block(FILE *file, r4k_nonlin2_state *native, struct r4k_dsp *dsp,
                        const int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS], unsigned block) {
  /* Read before the block: the aperture carries the previous block's wet pair
   * and the two status rings the final allpass leaves. */
  r4k_nonlin2_output pending;
  r4k_nonlin2_read(native, &pending);
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp_input aperture = {0};
  r4k_dsp_output expected = {0};
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      aperture.samples[channel][frame] =
          (uint32_t)input[frame * R4K_CHANNELS + channel] & WORD_MASK;
    }
  }
  if (r4k_dsp_block(dsp, &aperture, &expected) != 0) {
    fprintf(stderr, "block %u: the firmware did not finish the aperture\n", block);
    return false;
  }
#else
  (void)dsp;
#endif
  r4k_nonlin2_input frames;
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      frames.sample[channel][frame] = input[frame * R4K_CHANNELS + channel];
    }
  }
  r4k_nonlin2_audio_block(native, &frames);
  for (unsigned stream = 0; stream < 4; ++stream) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      const size_t index = (size_t)block * APERTURE_WORDS + stream * R4K_CHUNK_FRAMES + frame;
      uint32_t word = 0;
#ifdef R4K_LIVE_REFERENCE
      word = expected.samples[stream][frame];
#endif
      if (!r4k_fixture_check_word(file, "NonLin2 aperture", index,
                                  (uint32_t)pending.sample[stream][frame] & WORD_MASK, word)) {
        return false;
      }
    }
  }
  uint64_t dsp_low = 0;
  for (unsigned i = 0; i < CURSOR_WORDS; ++i) {
    uint32_t word = 0;
#ifdef R4K_LIVE_REFERENCE
    word = get(dsp, k_cursors[i].y, k_cursors[i].address);
#endif
    const uint32_t cursor =
        (uint32_t)r4k_nonlin2_read_low(native, k_cursors[i].y, k_cursors[i].address);
    if (!r4k_fixture_check_word(file, "NonLin2 cursor", (size_t)block * CURSOR_WORDS + i,
                                cursor & WORD_MASK, word)) {
      return false;
    }
  }
#ifdef R4K_LIVE_REFERENCE
  dsp_low = R4K_TEST_HASH_SEED;
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (unsigned address = 0; address < LOW_WORDS; ++address) {
      if (low_compared(bank != 0, address)) {
        dsp_low = hash_word(dsp_low, get(dsp, bank != 0, address));
      }
    }
  }
#endif
  return check_hash(file, "NonLin2 low state", block, low_hash(native), dsp_low) &&
         check_arena(file, native, dsp, block);
}

/* The captured words must resume every ring and cursor where the case put it:
 * a fixture recorded from another seed fails here before the kernel runs. */
static bool case_seeded(const r4k_nonlin2_state *native, const kernel_case *test) {
  static const unsigned ring_word[R4K_NONLIN2_RINGS] = {0x102, 0x106, 0x107};
  bool ok = native->long_ptr == test->cursor &&
            (uint32_t)r4k_nonlin2_read_low(native, false, 0x00b) == test->decimator &&
            (uint32_t)r4k_nonlin2_read_low(native, false, 0x00c) == test->interpolator[0] &&
            (uint32_t)r4k_nonlin2_read_low(native, false, 0x00d) == test->interpolator[1];
  for (unsigned ring = 0; ok && ring < R4K_NONLIN2_RINGS; ++ring) {
    ok = native->ring_ptr[ring] == test->rings[ring] &&
         (uint32_t)r4k_nonlin2_read_low(native, true, ring_word[ring]) == test->rings[ring];
  }
  if (!ok) {
    fprintf(stderr, "%u Hz: the captured state is not this case's seed\n", test->rate);
  }
  return ok;
}

static bool run_case(FILE *file, struct r4k_dsp *dsp, const kernel_case *test) {
  static r4k_nonlin2_state native;
  r4k_nonlin2_reset(&native);
  bool ok = true;
#ifdef R4K_LIVE_REFERENCE
  r4k_context context;
  r4k_nonlin2_config config;
  if (r4k_context_init(&context, test->rate) != 0 ||
      r4k_nonlin2_setup_config(&context, &k_raw, &config) != 0) {
    fprintf(stderr, "%u Hz: the setup refused the kernel config\n", test->rate);
    return false;
  }
  ok = seed_state(dsp, test, &config);
#else
  (void)dsp;
#endif
  ok = ok && transfer_seed(file, &native, dsp) && case_seeded(&native, test);
  uint32_t seed = 0x12345678u;
  for (unsigned block = 0; ok && block < BLOCKS; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    make_input(block, &seed, input);
    ok = check_block(file, &native, dsp, input, block);
  }
  if (ok) {
    puts(test->description);
  }
  return ok;
}

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  if (argc != 3) {
    fprintf(stderr, "usage: %s dsp_nonlin2.be24.bin fixture.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  r4k_dsp *dsp = r4k_dsp_create(argv[1]);
  if (dsp == NULL || r4k_dsp_boot(dsp) != 0 || r4k_dsp_start(dsp) != 0) {
    r4k_dsp_destroy(dsp);
    fputs("dsp_nonlin2 image did not boot\n", stderr);
    return EXIT_FAILURE;
  }
  FILE *file = fopen(argv[2], "wb");
#else
  if (argc != 2) {
    fprintf(stderr, "usage: %s nonlin2-kernel.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  struct r4k_dsp *dsp = NULL;
  FILE *file = fopen(argv[1], "rb");
#endif
  if (file == NULL) {
    perror(argv[argc - 1]);
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_destroy(dsp);
#endif
    return EXIT_FAILURE;
  }
  bool ok = low_mapped() == MAP_WORDS && r4k_fixture_header(file, "R4KNL2K1") &&
            meta_word(file, "case count", CASES) && meta_word(file, "block count", BLOCKS) &&
            meta_word(file, "mapped words", MAP_WORDS);
  for (unsigned i = 0; ok && i < CASES; ++i) {
    ok = meta_word(file, "case rate", k_cases[i].rate) && run_case(file, dsp, &k_cases[i]);
  }
  ok = ok && r4k_fixture_end(file);
  if (fclose(file) != 0) {
    ok = false;
  }
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp_destroy(dsp);
#endif
  if (!ok) {
    fprintf(stderr, "%s: NonLin2 kernel fixture failed\n", argv[argc - 1]);
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
