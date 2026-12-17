/* Fixture check for the NonLin2 host parameter translation.
 *
 * reverse_engineering/record_nonlin2_params.py records the fixture from the H8
 * firmware: the 26 factory payloads the WIZ stores and, for every payload at
 * every supported rate, the coefficient words the load sends and the words the
 * image settles on. This test decodes each payload, maps it onto the public
 * setup raw, and compares the words the public setup and state_init produce:
 * a hash over the whole coefficient map and the first and the last word of
 * every span, so a failure names the word that differs.
 */
#include "r4k_nonlin2.h"
#include "r4k_nonlin2_internal.h"
#include "r4k_nonlin2_setup.h"
#include "r4k_params_fixture.h"
#include "r4k_test_hash.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char fixture_magic[] = "R4KN2001";

enum {
  /* The WIZ holds 26 NonLin2 presets; the fixture must cover every one at
   * every rate, so a file that lost a record is refused. */
  PRESETS = 26,
  PRESET_PAYLOAD = R4K_PARAMS_NAME + 4,
  PRESET_BYTES = R4K_PARAMS_NAME + 4 + R4K_NONLIN2_PAYLOAD_BYTES,
  /* Preset index, rate, the map hash and the spot count, then one entry per
   * spot word: the first and the last word of every coefficient span, which is
   * 29 for the 15 spans. The record size is fixed, so the writer carries the
   * same count. */
  CASE_HEAD_BYTES = 20,
  SPOT_ENTRY_BYTES = 5,
  SPOT_WORDS = 29,
  CASE_BYTES = CASE_HEAD_BYTES + SPOT_WORDS * SPOT_ENTRY_BYTES,
  ADDRESS_MASK = 0x7ff,
  ADDRESS_BITS = 0x7800,
  SPACE_BIT = 15,
};

static const unsigned k_rates[] = {44100, 48000, 88200, 96000};

/* The knob set the rate, Wet and envelope guards vary one field at a time. */
static const r4k_nonlin2_setup_raw k_raw = {
    .hold = 90,
    .release = 91,
    .diffuse = 100,
    .width = 100,
    .hi_cut = 184,
    .twist_type = 7,
};

static r4k_params_fixture packed;

static uint64_t fnv_word(uint64_t hash, unsigned space, unsigned address, int32_t word) {
  const uint32_t bits = (uint32_t)word & 0xffffffu;
  const uint8_t bytes[6] = {(uint8_t)space,        (uint8_t)(address >> 8), (uint8_t)address,
                            (uint8_t)(bits >> 16), (uint8_t)(bits >> 8),    (uint8_t)bits};
  return r4k_test_hash_bytes(hash, bytes, sizeof(bytes));
}

/* Every word of the coefficient map, in the order the fixture records them. */
static uint64_t hash_state(const r4k_nonlin2_state *state) {
  uint64_t hash = R4K_TEST_HASH_SEED;
  for (unsigned i = 0; i < R4K_NONLIN2_COEF_SPANS; ++i) {
    const r4k_nonlin2_coef_span *span = &r4k_nonlin2_coef_spans[i];
    for (unsigned offset = 0; offset < span->words; ++offset) {
      const unsigned address = span->address + offset;
      hash = fnv_word(hash, span->y ? R4K_NONLIN2_Y_SPACE : R4K_NONLIN2_X_SPACE, address,
                      r4k_nonlin2_read_low(state, span->y, address));
    }
  }
  return hash;
}

static const char *preset_name(uint32_t index) {
  return (const char *)r4k_params_preset(&packed, index);
}

/* Boots one payload the way a host does: the record's fifteen words, the
 * public raw, then setup's config. */
static bool apply_preset(uint32_t index, unsigned hz, r4k_nonlin2_config *config) {
  const unsigned char *payload = r4k_params_preset(&packed, index) + PRESET_PAYLOAD;
  uint8_t record[R4K_NONLIN2_RECORD_BYTES];
  memset(record, 0, sizeof record);
  memcpy(record + R4K_NONLIN2_RECORD_VALUES, payload, R4K_NONLIN2_PAYLOAD_BYTES);
  r4k_nonlin2_preset decoded;
  r4k_nonlin2_params_record(&decoded, record);
  for (unsigned i = 0; i < R4K_NONLIN2_PARAM_WORDS; ++i) {
    const uint16_t word = r4k_params_u16(payload + 2 * i);
    if (decoded.word[i] != word) {
      fprintf(stderr, "NonLin2 %s: parameter word %u extracted as %04x\n", preset_name(index), i,
              decoded.word[i]);
      return false;
    }
  }
  r4k_nonlin2_setup_raw raw;
  r4k_nonlin2_params_raw(&decoded, &raw);
  r4k_context context;
  if (r4k_context_init(&context, hz) != 0 ||
      r4k_nonlin2_setup_config(&context, &raw, config) != 0) {
    fprintf(stderr, "NonLin2 %s at %u Hz: setup rejected the preset\n", preset_name(index), hz);
    return false;
  }
  return true;
}

/* Compares the words one preset produces at one rate with the words the H8
 * run of the same payload left. */
static bool check_case(const unsigned char *record) {
  const uint32_t index = r4k_params_u32(record);
  const unsigned hz = (unsigned)r4k_params_u32(record + 4);
  const uint64_t expected = r4k_params_u64(record + 8);
  const uint32_t count = r4k_params_u32(record + 16);
  if (count != SPOT_WORDS) {
    fprintf(stderr, "NonLin2 %s at %u Hz: case holds %" PRIu32 " spot words\n", preset_name(index),
            hz, count);
    return false;
  }
  r4k_nonlin2_config config;
  static r4k_nonlin2_state state;
  if (!apply_preset(index, hz, &config)) {
    return false;
  }
  r4k_nonlin2_state_init(&state, &config);
  const uint64_t actual = hash_state(&state);
  if (actual != expected) {
    fprintf(stderr,
            "NonLin2 %s at %u Hz: configuration %016" PRIx64
            " does not match the H8 capture %016" PRIx64 "\n",
            preset_name(index), hz, actual, expected);
    return false;
  }
  if (state.long_ptr != 0x180000 || state.ring_ptr[0] != 0x1a0000 ||
      state.ring_ptr[1] != 0x1a8000 || state.ring_ptr[2] != 0x1b0000) {
    fprintf(stderr, "NonLin2 %s at %u Hz: ring pointers are wrong\n", preset_name(index), hz);
    return false;
  }
  uint32_t previous = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const unsigned char *entry = record + CASE_HEAD_BYTES + (size_t)i * SPOT_ENTRY_BYTES;
    const uint32_t key = r4k_params_u16(entry);
    const unsigned space = key >> SPACE_BIT;
    const unsigned address = key & ADDRESS_MASK;
    const uint32_t bits = (uint32_t)entry[2] << 16 | (uint32_t)entry[3] << 8 | entry[4];
    if (space > R4K_NONLIN2_Y_SPACE || (key & ADDRESS_BITS) != 0 || (i != 0 && key <= previous)) {
      fprintf(stderr, "NonLin2 %s at %u Hz: spot entry %" PRIu32 " is not a sorted X or Y word\n",
              preset_name(index), hz, i);
      return false;
    }
    previous = key;
    const int32_t word = r4k_nonlin2_read_low(&state, space == R4K_NONLIN2_Y_SPACE, address);
    if (((uint32_t)word & 0xffffffu) != bits) {
      fprintf(stderr, "NonLin2 %s at %u Hz: %c:%03x is %06" PRIx32 ", H8 has %06" PRIx32 "\n",
              preset_name(index), hz, space == R4K_NONLIN2_Y_SPACE ? 'Y' : 'X', address,
              (uint32_t)word & 0xffffffu, bits);
      return false;
    }
  }
  return true;
}

static bool check_rates(void) {
  static const unsigned refused[] = {32000, 64000};
  r4k_nonlin2_setup_raw raw = k_raw;
  r4k_context context;
  r4k_nonlin2_config config;
  for (unsigned i = 0; i < sizeof k_rates / sizeof(*k_rates); ++i) {
    if (r4k_context_init(&context, k_rates[i]) != 0 ||
        r4k_nonlin2_setup_config(&context, &raw, &config) != 0) {
      fprintf(stderr, "NonLin2 setup refused %u Hz\n", k_rates[i]);
      return false;
    }
  }
  if (r4k_context_init(&context, 44101) == 0) {
    fputs("the context accepted an unsupported rate\n", stderr);
    return false;
  }
  for (unsigned i = 0; i < sizeof(refused) / sizeof(*refused); ++i) {
    r4k_context refused_context;
    r4k_nonlin2_config untouched;
    r4k_nonlin2_config expected;
    memset(&expected, 0xa5, sizeof(expected));
    untouched = expected;
    if (r4k_context_init(&refused_context, refused[i]) != -1 ||
        r4k_nonlin2_setup_config(&refused_context, &raw, &untouched) == 0 ||
        memcmp(&untouched, &expected, sizeof(expected)) != 0) {
      fprintf(stderr, "NonLin2 setup mishandled %u Hz\n", refused[i]);
      return false;
    }
  }
  return true;
}

static bool check_wet_levels(void) {
  static r4k_nonlin2_state state;
  r4k_nonlin2_setup_raw raw = k_raw;
  r4k_context context;
  if (r4k_context_init(&context, 48000u) != 0) {
    return false;
  }
  uint64_t hash = R4K_TEST_HASH_SEED;
  for (int level = -101; level <= 1; level++) {
    raw.wet_level = level;
    r4k_nonlin2_config config;
    if (r4k_nonlin2_setup_config(&context, &raw, &config) != 0) {
      fprintf(stderr, "NonLin2 setup rejected Wet %d\n", level);
      return false;
    }
    r4k_nonlin2_state_init(&state, &config);
    if (level >= -100 && level <= 0) {
      hash = fnv_word(hash, 1, 0x512, r4k_nonlin2_read_low(&state, true, 0x512));
      hash = fnv_word(hash, 1, 0x514, r4k_nonlin2_read_low(&state, true, 0x514));
    } else {
      const int32_t expected = level < -100 ? 0 : -0x800000;
      if (r4k_nonlin2_read_low(&state, true, 0x512) != expected ||
          r4k_nonlin2_read_low(&state, true, 0x514) != expected) {
        fputs("NonLin2 Wet did not clamp\n", stderr);
        return false;
      }
    }
  }
  if (hash != UINT64_C(0xb54026e902c5b6ff)) {
    fputs("NonLin2 Wet does not match the H8 gain sweep\n", stderr);
    return false;
  }
  return true;
}

/* The panel bounds Attack, Hold and Release by the 500 ms they share (the
 * accessor at 0x43236) while the preset recall only enforces the per-knob
 * windows and the 10 ms Hold floor (0x434b0). A setup call is the panel a host
 * does not have, so a raw triple outside the budget has to build the same
 * config as the triple the H8 accessor left. Each wanted triple is that
 * result, recorded from the firmware. */
typedef struct {
  int attack;
  int hold;
  int release;
  int want_attack;
  int want_hold;
  int want_release;
} budget_case;

static const budget_case k_budget[] = {
    {0, 0, 0, 0, 10, 0},
    {0, 5, 0, 0, 10, 0},
    {0, 10, 0, 0, 10, 0},
    {-1, 5, -7, 0, 10, 0},
    {500, 10, 0, 490, 10, 0},
    {0, 10, 491, -1, 10, 491},
    {0, 10, 500, -10, 10, 500},
    {250, 250, 250, 0, 250, 250},
    {400, 400, 400, -300, 400, 400},
    {600, 600, 600, -500, 500, 500},
    {1000, 10, 1000, -10, 10, 500},
    {32767, 0, 0, 490, 10, 0},
};

static bool check_envelope_budget(void) {
  for (unsigned i = 0; i < sizeof k_budget / sizeof(*k_budget); ++i) {
    r4k_nonlin2_setup_raw raw = k_raw;
    raw.attack = k_budget[i].attack;
    raw.hold = k_budget[i].hold;
    raw.release = k_budget[i].release;
    r4k_nonlin2_setup_raw want = raw;
    want.attack = k_budget[i].want_attack;
    want.hold = k_budget[i].want_hold;
    want.release = k_budget[i].want_release;
    for (unsigned r = 0; r < sizeof k_rates / sizeof(*k_rates); ++r) {
      r4k_context context;
      r4k_nonlin2_config actual;
      r4k_nonlin2_config expected;
      if (r4k_context_init(&context, k_rates[r]) != 0 ||
          r4k_nonlin2_setup_config(&context, &raw, &actual) != 0 ||
          r4k_nonlin2_setup_config(&context, &want, &expected) != 0 ||
          memcmp(&actual, &expected, sizeof actual) != 0) {
        fprintf(stderr, "NonLin2 envelope %d/%d/%d at %u Hz is not %d/%d/%d\n", k_budget[i].attack,
                k_budget[i].hold, k_budget[i].release, k_rates[r], k_budget[i].want_attack,
                k_budget[i].want_hold, k_budget[i].want_release);
        return false;
      }
    }
  }
  return true;
}

static bool check_boot_words(void) {
  /* X:0x590..0x593 (ramp and LFO seed) and X:0x0f belong to the boot state;
   * the preset setup must leave them exactly as r4k_nonlin2_reset has them. */
  static const unsigned addresses[5] = {0x590, 0x591, 0x592, 0x593, 0x0f};
  static r4k_nonlin2_state boot;
  static r4k_nonlin2_state applied;
  r4k_nonlin2_config config;
  r4k_nonlin2_reset(&boot);
  if (!apply_preset(0, 48000, &config)) {
    return false;
  }
  r4k_nonlin2_state_init(&applied, &config);
  for (unsigned i = 0; i < 5; ++i) {
    if (r4k_nonlin2_read_low(&boot, false, addresses[i]) !=
        r4k_nonlin2_read_low(&applied, false, addresses[i])) {
      fprintf(stderr, "NonLin2 preset overwrote boot word X:%03x\n", addresses[i]);
      return false;
    }
  }
  return true;
}

static bool open_fixture(void) {
  if (!r4k_params_fixture_open(&packed, "nonlin2-params.bin", fixture_magic, PRESET_BYTES,
                               CASE_BYTES)) {
    return false;
  }
  if (!r4k_params_fixture_covers(&packed, PRESETS, k_rates, sizeof k_rates / sizeof *k_rates)) {
    r4k_params_fixture_close(&packed);
    return false;
  }
  return true;
}

int main(void) {
  if (!open_fixture()) {
    return 1;
  }
  bool ok = check_rates() && check_wet_levels() && check_envelope_budget() && check_boot_words();
  for (uint32_t i = 0; ok && i < packed.case_count; ++i) {
    ok = check_case(r4k_params_case(&packed, i));
  }
  const uint32_t cases = packed.case_count;
  r4k_params_fixture_close(&packed);
  if (!ok) {
    return 1;
  }
  printf("NonLin2 host parameters: %d factory presets at four rates, %" PRIu32
         " cases and %u envelope budget cases match H8\n",
         PRESETS, cases, (unsigned)(sizeof k_budget / sizeof(*k_budget)));
  return 0;
}
