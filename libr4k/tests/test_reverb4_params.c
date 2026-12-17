/* The Reverb 4 setup reference: eleven factory presets and the fourteen H8
 * cases their loads were recorded at.
 *
 * reverse_engineering/record_reverb4_params.py runs each preset's real load in
 * the H8 simulator with the xemu DSP behind the write port, and the fixture
 * keeps, per case, the effect's staged words (the final word of every address
 * the bind, the two modulation banks and the three gate ramps reach) plus a
 * hash of every X/Y word the load leaves in the machine's 0x800-word window.
 * The boot words that must survive the apply are inside that hash, so a
 * clobbered boot word still fails even though no list names it.
 */
#include "r4k_dsp_math.h"
#include "r4k_params_fixture.h"
#include "r4k_reverb4_internal.h"
#include "r4k_reverb4_setup.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char fixture_magic[] = "R4KRM001";

/* The bind stages the same address map for every preset: the 157 staged group
 * words, the two modulation banks at X/Y:0x50e..0x521 and the three gate ramps.
 * A case is its preset word view, the rate and that map's final H8 words. */
enum {
  PRESET_BYTES = 24 + 2 * R4K_REVERB4_PRESET_WORDS,
  LOAD_WORDS = 209,
  CASE_BYTES = 4 + 4 + 8 + 6 * LOAD_WORDS,
  FACTORY_PRESETS = 11,
  FACTORY_CASES = 14,
};

static const unsigned k_rates[] = {44100, 48000, 88200, 96000};

static void setup_from_words(const uint16_t words[R4K_REVERB4_PRESET_WORDS],
                             r4k_reverb4_setup_raw *raw) {
  raw->decay = (int16_t)words[0];
  raw->pre_delay = (int16_t)words[1];
  raw->diffuse = (int16_t)words[2];
  raw->lo_color = (int16_t)words[3];
  raw->hi_color = (int16_t)words[4];
  raw->hi_factor = (int16_t)words[5];
  raw->tweak = (int16_t)words[6];
  raw->mod_type = (int16_t)words[7];
  raw->mod_rate = (int16_t)words[8];
  raw->mod_depth = (int16_t)words[9];
  raw->early_level = (int16_t)words[10];
  raw->reverb_level = (int16_t)words[11];
  raw->dry_level = -100;
  raw->reverb_type = (int16_t)words[13];
}

static void preset_words(const r4k_params_fixture *file, uint32_t index,
                         uint16_t words[R4K_REVERB4_PRESET_WORDS]) {
  const unsigned char *record = r4k_params_preset(file, index);
  for (unsigned i = 0; i < R4K_REVERB4_PRESET_WORDS; ++i) {
    words[i] = r4k_params_u16(record + 24 + 2 * i);
  }
}

static void preset_name(const r4k_params_fixture *file, uint32_t index, char name[25]) {
  memcpy(name, r4k_params_preset(file, index), 24);
  name[24] = '\0';
}

static int preset_find(const r4k_params_fixture *file, const char *name) {
  for (uint32_t i = 0; i < file->preset_count; ++i) {
    if (strncmp((const char *)r4k_params_preset(file, i), name, 24) == 0) {
      return (int)i;
    }
  }
  return -1;
}

static uint16_t load_address(const unsigned char *record, unsigned index) {
  return r4k_params_u16(record + 16 + 6 * index);
}

static int32_t load_word(const unsigned char *record, unsigned index) {
  return r4k_s24(r4k_params_u32(record + 18 + 6 * index));
}

/* The firmware's two windows, with the port's words over them: an address the
 * port keeps no word at reads as zero. The fixture's hash comes from the same
 * window of the H8 write log, so a word the port adds or loses fails here. */
static uint64_t state_hash(const r4k_reverb4_state *state) {
  uint64_t hash = 1469598103934665603ull;
  for (unsigned space = 0; space < 2; ++space) {
    for (unsigned i = 0; i < R4K_REVERB4_X_WORDS; ++i) {
      const uint16_t encoded = (uint16_t)((space << 15) | i);
      const int32_t word =
          r4k_reverb4_word_known(state, encoded) ? r4k_reverb4_word_get(state, encoded) : 0;
      hash = (hash ^ ((uint32_t)word & 0xffffffu)) * 1099511628211ull;
    }
  }
  return hash;
}

/* The panel windows the accessor table at H8 0x210ea6 gives every word. */
static const int k_panel_window[14][2] = {
    {1, 290}, {0, 150},  {-50, 50}, {-50, 50}, {-50, 50}, {-25, 25}, {-25, 25},
    {0, 2},   {-25, 25}, {-25, 25}, {-100, 0}, {-100, 0}, {-100, 0}, {0, 13},
};

/* The window the effect bind at H8 0x380dc takes from the table at 0xca462:
 * Decay, Pre Delay and the modulation Type, per RevType. */
static const r4k_reverb4_window k_bind_window[14] = {
    {20, 150, 0, 100, 1, 1},  {20, 150, 0, 100, 1, 1}, {100, 190, 0, 150, 1, 1},
    {100, 170, 0, 150, 1, 1}, {5, 107, 0, 25, 1, 1},   {5, 102, 0, 35, 1, 1},
    {5, 102, 0, 25, 1, 1},    {5, 102, 0, 25, 1, 1},   {10, 100, 0, 100, 1, 1},
    {10, 190, 0, 100, 0, 2},  {10, 120, 0, 100, 0, 1}, {10, 120, 0, 100, 0, 1},
    {10, 130, 0, 100, 0, 1},  {10, 210, 0, 100, 1, 1},
};

static bool inside(int value, int lo, int hi) { return value >= lo && value <= hi; }

/* The fixture is one table, not a smaller truth: every preset has a case, every
 * rate has a case, no case repeats a pair, and no load list names an address
 * twice or leaves the word window. */
static int check_cases(const r4k_params_fixture *file) {
  int failures = 0;
  bool preset_seen[FACTORY_PRESETS] = {false};
  bool rate_seen[sizeof k_rates / sizeof *k_rates] = {false};
  for (uint32_t i = 0; i < file->preset_count; ++i) {
    if (memchr(r4k_params_preset(file, i), '\0', 24) == NULL) {
      fprintf(stderr, "preset %u: the name is not terminated\n", i);
      ++failures;
    }
  }
  for (uint32_t c = 0; c < file->case_count; ++c) {
    const unsigned char *record = r4k_params_case(file, c);
    const uint32_t preset = r4k_params_u32(record);
    const unsigned hz = r4k_params_u32(record + 4);
    bool known = false;
    for (size_t k = 0; k < sizeof k_rates / sizeof *k_rates; ++k) {
      if (hz == k_rates[k]) {
        known = true;
        rate_seen[k] = true;
      }
    }
    if (!known || preset >= FACTORY_PRESETS) {
      fprintf(stderr, "case %u: preset %u at %u Hz\n", c, preset, hz);
      ++failures;
      continue;
    }
    preset_seen[preset] = true;
    for (uint32_t other = 0; other < c; ++other) {
      const unsigned char *earlier = r4k_params_case(file, other);
      if (r4k_params_u32(earlier) == preset && r4k_params_u32(earlier + 4) == hz) {
        fprintf(stderr, "case %u repeats preset %u at %u Hz\n", c, preset, hz);
        ++failures;
      }
    }
    for (unsigned i = 0; i < LOAD_WORDS; ++i) {
      const uint16_t address = load_address(record, i);
      if ((address & 0x7fffu) >= R4K_REVERB4_X_WORDS) {
        fprintf(stderr, "case %u: load word %u leaves the window\n", c, i);
        ++failures;
        break;
      }
      bool repeated = false;
      for (unsigned j = 0; j < i; ++j) {
        repeated = repeated || load_address(record, j) == address;
      }
      if (repeated) {
        fprintf(stderr, "case %u: load word %u repeats %c:%03x\n", c, i, address >> 15 ? 'Y' : 'X',
                address & 0x7fffu);
        ++failures;
        break;
      }
    }
  }
  for (uint32_t i = 0; i < FACTORY_PRESETS; ++i) {
    if (!preset_seen[i]) {
      fprintf(stderr, "preset %u has no case\n", i);
      ++failures;
    }
  }
  for (size_t k = 0; k < sizeof k_rates / sizeof *k_rates; ++k) {
    if (!rate_seen[k]) {
      fprintf(stderr, "%u Hz has no case\n", k_rates[k]);
      ++failures;
    }
  }
  return failures;
}

/* The windows and the effect bind's clamp, checked against the firmware table
 * and every factory word this file records. Cozy Corner stores RevType 7 with
 * modulation Type 0, outside its window, and the recorded state proves the
 * load keeps the stored word. */
static int check_ranges(const r4k_context *context, const r4k_params_fixture *file,
                        const uint16_t *soft_hall) {
  int failures = 0;
  r4k_reverb4_window window;
  for (int type = 0; type < 14; ++type) {
    if (!r4k_reverb4_setup_window(type, &window) ||
        memcmp(&window, &k_bind_window[type], sizeof window) != 0) {
      fprintf(stderr, "RevType %d: window does not match the firmware bind\n", type);
      ++failures;
    }
  }
  if (r4k_reverb4_setup_window(-1, &window) || r4k_reverb4_setup_window(14, &window) ||
      r4k_reverb4_setup_window(0, NULL) || r4k_reverb4_setup_type_clamp(NULL) != -1) {
    fputs("window query or clamp accepted an out-of-range argument\n", stderr);
    ++failures;
  }

  const int cozy = preset_find(file, "Cozy Corner");
  uint16_t cozy_words[R4K_REVERB4_PRESET_WORDS];
  if (cozy >= 0) {
    preset_words(file, (uint32_t)cozy, cozy_words);
  }
  for (uint32_t f = 0; f < file->preset_count; ++f) {
    uint16_t words[R4K_REVERB4_PRESET_WORDS];
    char name[25];
    preset_words(file, f, words);
    preset_name(file, f, name);
    for (int i = 0; i < 14; ++i) {
      if (!inside((int)(int16_t)words[i], k_panel_window[i][0], k_panel_window[i][1])) {
        fprintf(stderr, "%s: word %d = %d outside the panel window\n", name, i,
                (int)(int16_t)words[i]);
        ++failures;
      }
    }
    const int type = (int)(int16_t)words[13];
    if (!inside(type, 0, 13)) {
      fprintf(stderr, "%s: RevType %d is outside the table\n", name, type);
      ++failures;
      continue;
    }
    const r4k_reverb4_window *limits = &k_bind_window[type];
    if (!inside((int)(int16_t)words[0], limits->decay_min, limits->decay_max) ||
        !inside((int)(int16_t)words[1], limits->pre_delay_min, limits->pre_delay_max)) {
      fprintf(stderr, "%s: a type-window word is outside the type window\n", name);
      ++failures;
    }
    r4k_reverb4_setup_raw raw;
    setup_from_words(words, &raw);
    r4k_reverb4_setup_raw bound = raw;
    const bool outside = !inside(raw.mod_type, limits->mod_type_min, limits->mod_type_max);
    if (r4k_reverb4_setup_type_clamp(&bound) != 0) {
      fprintf(stderr, "%s: the bind clamp refused the words\n", name);
      ++failures;
      continue;
    }
    if (!outside && memcmp(&raw, &bound, sizeof raw) != 0) {
      fprintf(stderr, "%s: the bind clamp moved a word inside the window\n", name);
      ++failures;
    }
    if (outside &&
        (f != (uint32_t)cozy || raw.mod_type != 0 || bound.mod_type != limits->mod_type_max)) {
      fprintf(stderr, "%s: the bind clamp did not take the type window\n", name);
      ++failures;
    }
  }
  if (cozy < 0) {
    fputs("Cozy Corner is missing from the factory fixtures\n", stderr);
    ++failures;
  } else {
    r4k_reverb4_setup_raw stored;
    r4k_reverb4_setup_raw bound;
    setup_from_words(cozy_words, &stored);
    bound = stored;
    if (r4k_reverb4_setup_type_clamp(&bound) != 0 || bound.mod_type != 1) {
      fputs("Cozy Corner: the bind clamp did not take its Type 7 window\n", stderr);
      ++failures;
    }
    r4k_reverb4_config stored_config;
    r4k_reverb4_config bound_config;
    if (r4k_reverb4_setup_config(context, &stored, &stored_config) != 0) {
      fputs("Cozy Corner: setup refused the stored words\n", stderr);
      ++failures;
    } else {
      if (r4k_reverb4_setup_config(context, &bound, &bound_config) != 0 ||
          memcmp(&stored_config, &bound_config, sizeof stored_config) == 0) {
        fputs("Cozy Corner: raw playback did not keep modulation Type 0\n", stderr);
        ++failures;
      }
    }
  }

  if (soft_hall == NULL) {
    return failures;
  }

  /* Panel endpoints reach the design: 290 is the last accepted Decay, and the
   * clamp floor is 1. */
  r4k_reverb4_setup_raw raw;
  setup_from_words(soft_hall, &raw);
  r4k_reverb4_config last;
  r4k_reverb4_config prev;
  r4k_reverb4_config next;
  r4k_reverb4_config floor;
  r4k_reverb4_config below;
  raw.decay = 290;
  const bool at_max = r4k_reverb4_setup_config(context, &raw, &last) == 0;
  raw.decay = 289;
  const bool under_max = r4k_reverb4_setup_config(context, &raw, &prev) == 0;
  raw.decay = 291;
  const bool over_max = r4k_reverb4_setup_config(context, &raw, &next) == 0;
  raw.decay = 1;
  const bool at_min = r4k_reverb4_setup_config(context, &raw, &floor) == 0;
  raw.decay = 0;
  const bool under_min = r4k_reverb4_setup_config(context, &raw, &below) == 0;
  if (!at_max || !under_max || !over_max || !at_min || !under_min ||
      memcmp(&last, &prev, sizeof last) == 0 || memcmp(&last, &next, sizeof last) != 0 ||
      memcmp(&floor, &below, sizeof floor) != 0) {
    fputs("Decay panel window 1..290 does not clamp where it should\n", stderr);
    ++failures;
  }

  raw.reverb_type = 13;
  raw.decay = 3;
  if (r4k_reverb4_setup_config(context, &raw, &floor) != 0 || floor.ring[12] != 0x400000 ||
      floor.ring[13] != 0x400000 || floor.ring[14] != 0x400000 || floor.ring[15] != 0x400000) {
    fputs("Reverb 4: a short ring split must match the H8 underflow result\n", stderr);
    ++failures;
  }

  /* The bind clamp at every window boundary, including the type itself. */
  for (int type = 0; type < 14; ++type) {
    const r4k_reverb4_window *limits = &k_bind_window[type];
    r4k_reverb4_setup_raw probe = {
        .decay = -5, .pre_delay = 500, .mod_type = 9, .reverb_type = type};
    if (r4k_reverb4_setup_type_clamp(&probe) != 0 || probe.decay != limits->decay_min ||
        probe.pre_delay != limits->pre_delay_max || probe.mod_type != limits->mod_type_max) {
      fprintf(stderr, "RevType %d: the bind clamp missed a bound\n", type);
      ++failures;
    }
    probe =
        (r4k_reverb4_setup_raw){.decay = 1000, .pre_delay = -1, .mod_type = 0, .reverb_type = type};
    if (r4k_reverb4_setup_type_clamp(&probe) != 0 || probe.decay != limits->decay_max ||
        probe.pre_delay != limits->pre_delay_min || probe.mod_type != limits->mod_type_min) {
      fprintf(stderr, "RevType %d: the bind clamp missed a minimum\n", type);
      ++failures;
    }
  }
  r4k_reverb4_setup_raw out = {.reverb_type = 20};
  if (r4k_reverb4_setup_type_clamp(&out) != 0 || out.reverb_type != 13) {
    fputs("the bind clamp did not resolve an out-of-range RevType\n", stderr);
    ++failures;
  }
  return failures;
}

/* The device's bind clears the six live gain words at Y:0x400..0x405 when the
 * type changes and leaves a knob edit alone, so a new type silences the wet
 * path until the ramp brings each Mix pair back. The reference state holds its
 * config, so anything the change leaves behind shows up against it. */
static int check_live_change(const r4k_context *context,
                             const uint16_t words[R4K_REVERB4_PRESET_WORDS]) {
  enum { BLOCKS = 324, CHANGE = 320 };
  int failures = 0;
  r4k_reverb4_setup_raw raw_a;
  r4k_reverb4_setup_raw raw_b;
  r4k_reverb4_setup_raw raw_knob;
  setup_from_words(words, &raw_a);
  raw_b = raw_a;
  raw_b.reverb_type = 3; /* Soft Hall uses type 1; both share a modulation bank. */
  raw_knob = raw_a;
  raw_knob.decay = 200;
  r4k_reverb4_config config_a;
  r4k_reverb4_config config_b;
  r4k_reverb4_config config_knob;
  if (r4k_reverb4_setup_config(context, &raw_a, &config_a) != 0 ||
      r4k_reverb4_setup_config(context, &raw_b, &config_b) != 0 ||
      r4k_reverb4_setup_config(context, &raw_knob, &config_knob) != 0) {
    fputs("live change: setup refused a config\n", stderr);
    return 1;
  }
  if (config_a.reverb_type != 1 || config_b.reverb_type != 3 ||
      memcmp(config_a.modulation, config_b.modulation, sizeof config_a.modulation) != 0) {
    fputs("live change: a config does not name the type it was resolved for\n", stderr);
    ++failures;
  }
  if (memcmp(&config_a, &config_knob, sizeof config_a) == 0) {
    fputs("live change: the decay edit resolved to the same config\n", stderr);
    ++failures;
  }
  static r4k_reverb4_state mode;
  static r4k_reverb4_state knob;
  static r4k_reverb4_state hold;
  r4k_reverb4_state_init(&mode, &config_a);
  r4k_reverb4_state_init(&knob, &config_a);
  r4k_reverb4_state_init(&hold, &config_a);
  uint32_t seed = 0x13579bdf;
  for (unsigned block = 0; block < BLOCKS; ++block) {
    int32_t left[R4K_CHUNK_FRAMES];
    int32_t right[R4K_CHUNK_FRAMES];
    int32_t knob_left[R4K_CHUNK_FRAMES];
    int32_t knob_right[R4K_CHUNK_FRAMES];
    int32_t hold_left[R4K_CHUNK_FRAMES];
    int32_t hold_right[R4K_CHUNK_FRAMES];
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES; ++i) {
      seed = 1664525u * seed + 1013904223u;
      const int32_t sample = (int32_t)(seed >> 8) - 0x800000;
      left[i] = knob_left[i] = hold_left[i] = sample;
      right[i] = knob_right[i] = hold_right[i] = -sample;
    }
    r4k_reverb4_process_split(&mode, block < CHANGE ? &config_a : &config_b, left, right, left,
                              right, R4K_CHUNK_FRAMES);
    r4k_reverb4_process_split(&knob, block < CHANGE ? &config_a : &config_knob, knob_left,
                              knob_right, knob_left, knob_right, R4K_CHUNK_FRAMES);
    r4k_reverb4_process_split(&hold, &config_a, hold_left, hold_right, hold_left, hold_right,
                              R4K_CHUNK_FRAMES);
    if (block < CHANGE && (memcmp(left, hold_left, sizeof left) != 0 ||
                           memcmp(right, hold_right, sizeof right) != 0)) {
      fprintf(stderr, "live change: block %u diverged before the change\n", block);
      ++failures;
      break;
    }
    if (block < CHANGE) {
      continue;
    }
    /* The aperture returns the previous block, so the mute lands one block late. */
    if (block == CHANGE && (left[0] == 0 || right[0] == 0)) {
      fputs("live change: the state was silent before the type change\n", stderr);
      ++failures;
    }
    const bool mode_silent = left[0] == 0 && right[0] == 0;
    const bool knob_unchanged =
        memcmp(knob.wet.gain_live, hold.wet.gain_live, sizeof hold.wet.gain_live) == 0;
    if (!knob_unchanged) {
      fprintf(stderr, "live change: a decay edit at block %u muted or moved the gains\n", block);
      ++failures;
    }
    if (block == CHANGE + 1 && !mode_silent) {
      fputs("live change: the block after a type change still carried audio\n", stderr);
      ++failures;
    }
    if (block == CHANGE + 2 && (right[0] != 0 || left[0] == 0)) {
      fputs("live change: the first Mix pair did not return alone\n", stderr);
      ++failures;
    }
    if (block == CHANGE + 3 && (left[0] == 0 || right[0] == 0)) {
      fputs("live change: the second Mix pair did not return\n", stderr);
      ++failures;
    }
    if (block == CHANGE + 3 &&
        memcmp(mode.wet.gain_live, hold.wet.gain_live, sizeof hold.wet.gain_live) != 0) {
      fputs("live change: the ramp did not settle on the live targets\n", stderr);
      ++failures;
    }
  }
  /* The apply stages coefficients only, so a running state keeps its delay
   * memory: a copy that stages the new type is word for word the same tail. */
  static r4k_reverb4_state copy;
  copy = mode;
  r4k_reverb4_config_apply(&copy, &config_b);
  if (memcmp(copy.tank.delay, mode.tank.delay, sizeof mode.tank.delay) != 0 ||
      memcmp(copy.wet.decimate, mode.wet.decimate, sizeof mode.wet.decimate) != 0) {
    fputs("live change: staging a type cleared the delay memory or a filter history\n", stderr);
    ++failures;
  }
  return failures;
}

int main(void) {
  r4k_params_fixture file;
  if (!r4k_params_fixture_open(&file, "reverb4-params.bin", fixture_magic, PRESET_BYTES,
                               CASE_BYTES)) {
    return 2;
  }
  if (file.preset_count != FACTORY_PRESETS || file.case_count != FACTORY_CASES) {
    fprintf(stderr, "%u presets and %u cases, expected %u and %u\n", file.preset_count,
            file.case_count, (unsigned)FACTORY_PRESETS, (unsigned)FACTORY_CASES);
    r4k_params_fixture_close(&file);
    return 2;
  }
  int failures = check_cases(&file);
  r4k_context context;
  if (r4k_context_init(&context, 48000) != 0) {
    fputs("reverb4 params: cannot start a 48 kHz context\n", stderr);
    r4k_params_fixture_close(&file);
    return 1;
  }
  const int soft = preset_find(&file, "Soft Hall");
  uint16_t soft_hall[R4K_REVERB4_PRESET_WORDS];
  if (soft < 0) {
    fputs("Soft Hall is missing from the factory fixtures\n", stderr);
    ++failures;
  } else {
    preset_words(&file, (uint32_t)soft, soft_hall);
  }
  failures += check_ranges(&context, &file, soft >= 0 ? soft_hall : NULL);
  if (soft >= 0) {
    failures += check_live_change(&context, soft_hall);
  }
  static r4k_reverb4_state state;
  for (uint32_t c = 0; c < file.case_count; ++c) {
    const unsigned char *record = r4k_params_case(&file, c);
    const uint32_t preset = r4k_params_u32(record);
    const unsigned hz = r4k_params_u32(record + 4);
    const uint64_t expected_hash = r4k_params_u64(record + 8);
    char name[25];
    uint16_t words[R4K_REVERB4_PRESET_WORDS];
    r4k_reverb4_setup_raw raw;
    r4k_reverb4_config config;
    preset_words(&file, preset, words);
    preset_name(&file, preset, name);
    setup_from_words(words, &raw);
    if (r4k_context_init(&context, hz) != 0 ||
        r4k_reverb4_setup_config(&context, &raw, &config) != 0) {
      fprintf(stderr, "%s at %u Hz: public setup refused the fixture\n", name, hz);
      ++failures;
      continue;
    }
    memset(&state, 0, sizeof state);
    r4k_reverb4_state_load(&state, &config);
    for (unsigned i = 0; i < LOAD_WORDS; ++i) {
      const uint16_t encoded = load_address(record, i);
      const int32_t actual = r4k_reverb4_word_get(&state, encoded);
      const int32_t wanted = load_word(record, i);
      if (actual != wanted) {
        fprintf(stderr, "%s at %u Hz: %c:%03x = %06x, expected %06x\n", name, hz,
                encoded >> 15 ? 'Y' : 'X', encoded & 0x7fffu, (unsigned)actual & 0xffffffu,
                (unsigned)wanted & 0xffffffu);
        ++failures;
      }
    }
    const uint64_t hash = state_hash(&state);
    if (hash != expected_hash) {
      fprintf(stderr, "%s at %u Hz: state hash %016llx, expected %016llx\n", name, hz,
              (unsigned long long)hash, (unsigned long long)expected_hash);
      ++failures;
    }
  }
  r4k_params_fixture_close(&file);
  if (failures != 0) {
    fprintf(stderr, "%d parameter word mismatches\n", failures);
    return 1;
  }
  printf("reverb4 params: %u presets over %u H8 cases match; type windows and clamps match the "
         "bind; a live type change mutes and ramps the way the bind does\n",
         (unsigned)FACTORY_PRESETS, (unsigned)FACTORY_CASES);
  return 0;
}
