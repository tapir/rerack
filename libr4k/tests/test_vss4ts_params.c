/* Fixture check for the VSS-4 TS host coefficient translation.
 *
 * reverse_engineering/verify_vss4ts_params.py records the fixture from the H8
 * firmware: the four factory payloads the WIZ stores and, for every payload at
 * every rate, each X and Y word the load touches with the value the image
 * settles on. The map is the whole expectation, so this test keeps no
 * coefficient word of its own.
 *
 *   test_vss4ts_params                        replay tests/fixtures/vss4ts-params.bin
 *   test_vss4ts_params <capture-prefix>        compare a recorded run instead
 */
#include "r4k_fixture_stream.h"
#include "r4k_params_fixture.h"
#include "r4k_preset_io.h"
#include "r4k_vss4ts_internal.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char fixture_magic[] = "R4KTM001";

enum {
  PRESETS = 4,
  /* Name, the WIZ record offset the capture names carry, then the payload. */
  PRESET_BYTES = R4K_PARAMS_NAME + 4 + R4K_VSS4TS_PAYLOAD_BYTES,
  PRESET_WIZ = R4K_PARAMS_NAME,
  PRESET_PAYLOAD = R4K_PARAMS_NAME + 4,
  /* Preset index, rate and word count, then one entry per touched word. The
   * record size is fixed, so the writer carries the same count. */
  CASE_HEAD_BYTES = 12,
  MAP_ENTRY_BYTES = 5,
  MAP_WORDS = 608,
  CASE_BYTES = CASE_HEAD_BYTES + MAP_WORDS * MAP_ENTRY_BYTES,
  ADDRESS_MASK = 0x7ff,
  ADDRESS_BITS = 0x7800,
  BANK_BIT = 15,
};

static const unsigned k_rates[] = {44100, 48000, 88200, 96000};
static const char *const k_rate_tag[] = {"44.1", "48", "88.2", "96"};

static r4k_params_fixture packed;

static const unsigned char *preset_record(uint32_t index) {
  return r4k_params_preset(&packed, index);
}

static const char *preset_name(uint32_t index) { return (const char *)preset_record(index); }

static void preset_load(r4k_vss4ts_preset *preset, uint32_t index) {
  r4k_vss4ts_preset_decode(preset, preset_record(index) + PRESET_PAYLOAD);
}

static const char *rate_tag(unsigned hz) {
  for (size_t i = 0; i < sizeof k_rates / sizeof *k_rates; ++i) {
    if (k_rates[i] == hz) {
      return k_rate_tag[i];
    }
  }
  return NULL;
}

/* Boots one preset the way a host does: setup's words, then state_init. */
static bool apply(uint32_t index, unsigned hz, r4k_vss4ts_state *state) {
  static r4k_vss4ts_config config;
  r4k_vss4ts_preset preset;
  preset_load(&preset, index);
  if (r4k_vss4ts_config_build(&config, &preset, hz) != R4K_VSS4_OK) {
    return false;
  }
  r4k_vss4ts_state_init(state, &config);
  return true;
}

static int32_t core_x(r4k_vss4ts_state *state, unsigned address) {
  return r4k_vss4_load(r4k_vss4_core_x_bank(&state->core), address);
}

static int32_t core_y(r4k_vss4ts_state *state, unsigned address) {
  return r4k_vss4_load(r4k_vss4_core_y_bank(&state->core), address);
}

static int32_t sign24(int32_t value) {
  value &= 0xffffff;
  return value >= 0x800000 ? value - 0x1000000 : value;
}

typedef struct {
  uint32_t key; /* bank bit and address, the fixture's own packing */
  int32_t word;
} map_word;

/* An entry is a big-endian u16 key, bit 15 the bank and bits 0 to 10 the
 * address, then the word the image settles on. */
static map_word map_word_at(const unsigned char *record, uint32_t index) {
  const unsigned char *entry = record + CASE_HEAD_BYTES + (size_t)index * MAP_ENTRY_BYTES;
  const uint32_t value = (uint32_t)entry[2] << 16 | (uint32_t)entry[3] << 8 | (uint32_t)entry[4];
  return (map_word){
      .key = r4k_params_u16(entry),
      .word = sign24((int32_t)value),
  };
}

/* Compares every word the fixture holds for one preset at one rate. */
static int check_case(const unsigned char *record) {
  const uint32_t index = r4k_params_u32(record);
  const unsigned hz = (unsigned)r4k_params_u32(record + 4);
  const uint32_t count = r4k_params_u32(record + 8);
  const char *tag = rate_tag(hz);
  if (tag == NULL || count != MAP_WORDS) {
    fprintf(stderr, "%s: case holds %u words at %u Hz\n", preset_name(index), count, hz);
    return -1;
  }
  static r4k_vss4ts_state state;
  if (!apply(index, hz, &state)) {
    fprintf(stderr, "%s %s: rate rejected\n", preset_name(index), tag);
    return -1;
  }
  int diffs = 0;
  uint32_t previous = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const map_word want = map_word_at(record, i);
    const unsigned space = want.key >> BANK_BIT;
    const unsigned address = want.key & ADDRESS_MASK;
    if (space > 1 || (want.key & ADDRESS_BITS) != 0 || (i != 0 && want.key <= previous)) {
      fprintf(stderr, "%s %s: entry %u is not a sorted X or Y word\n", preset_name(index), tag, i);
      return -1;
    }
    previous = want.key;
    const int32_t got = space == 0 ? core_x(&state, address) : core_y(&state, address);
    if (got != want.word) {
      printf("%s %s %c%03x got %06x want %06x\n", preset_name(index), tag, space == 0 ? 'X' : 'Y',
             address, (unsigned)(got & 0xffffff), (unsigned)(want.word & 0xffffff));
      ++diffs;
    }
  }
  printf("%s %s: %u words, %d mismatches\n", preset_name(index), tag, count, diffs);
  return diffs;
}

/* Spot checks of the translated formulas on the first factory preset. */
static int self_check(void) {
  int failures = 0;
  r4k_vss4ts_preset preset;
  preset_load(&preset, 0);
  uint8_t payload[R4K_VSS4TS_PAYLOAD_BYTES];
  for (unsigned i = 0; i < R4K_VSS4TS_PRESET_WORDS; ++i) {
    payload[2 * i] = (uint8_t)(preset.word[i] >> 8);
    payload[2 * i + 1] = (uint8_t)preset.word[i];
  }
  r4k_vss4ts_preset decoded;
  r4k_vss4ts_preset_decode(&decoded, payload);
  for (unsigned i = 0; i < R4K_VSS4TS_PRESET_WORDS; ++i) {
    if (decoded.word[i] != preset.word[i]) {
      puts("payload decode mismatch");
      ++failures;
      break;
    }
  }

  static r4k_vss4ts_state single;
  static r4k_vss4ts_state dual;
  if (!apply(0, 48000, &single) || !apply(0, 96000, &dual)) {
    puts("rate rejected");
    return failures + 1;
  }
  /* 72 ms and 77 ms of predelay at the 48 kHz family. */
  if (core_y(&single, 0x43) != 3456 || core_y(&single, 0x44) != 3696) {
    printf("predelay %d %d\n", core_y(&single, 0x43), core_y(&single, 0x44));
    ++failures;
  }
  /* The table length and its first coefficient. */
  if (core_y(&single, 0x372) != 0x6e || core_x(&single, 0x5c8) != 0x37) {
    puts("coefficient table header");
    ++failures;
  }
  /* Dual-rate flag, the interpolator's pointer pair, and the staging word the
   * load ends on (a boot of the image, not a knob). */
  if (core_x(&single, 0x13) != 0 || core_x(&dual, 0x13) != 1 || core_x(&single, 0x05) != 0 ||
      core_x(&single, 0x04) != 0x161 || core_x(&dual, 0x04) != 0x161) {
    puts("rate words");
    ++failures;
  }
  /* Muted gain pair at the end of the host sequence. */
  if (core_y(&single, 0x590) != -0x800000 || core_y(&single, 0x591) != -0x800000 ||
      core_y(&single, 0x592) != -0x401370 || core_y(&single, 0x594) != -0x401370) {
    puts("muted gains");
    ++failures;
  }
  /* A line base from the selected row: G2[0] for the 48 kHz table. */
  if (core_y(&single, 0x164) != 0x335) {
    printf("delay base %06x\n", (unsigned)(core_y(&single, 0x164) & 0xffffff));
    ++failures;
  }
  return failures;
}

static int run_fixtures(void) {
  int failures = self_check();
  for (uint32_t i = 0; i < packed.case_count; ++i) {
    const int result = check_case(r4k_params_case(&packed, i));
    failures += result < 0 ? 1 : result;
  }
  printf("%u cases, %d failures\n", packed.case_count, failures);
  return failures == 0 ? 0 : 1;
}

/* One recorded run: the last value the host writes to every address it touches
 * and the words the same addresses hold after the DSP settles. */
typedef struct {
  int32_t x[R4K_VSS4_X_WORDS];
  int32_t y[R4K_VSS4_Y_WORDS];
  bool seen_x[R4K_VSS4_X_WORDS];
  bool seen_y[R4K_VSS4_Y_WORDS];
  unsigned rows;
} write_map;

static bool capture_row(void *context, const r4k_params_write *write) {
  write_map *map = context;
  const uint32_t address = write->address;
  if (address >= R4K_VSS4_X_WORDS) {
    fprintf(stderr, "%u,%06x: address outside the banks\n", write->space, address);
    return false;
  }
  if (write->space == 0) {
    map->x[address] = sign24((int32_t)write->word);
    map->seen_x[address] = true;
  } else if (write->space == 1) {
    map->y[address] = sign24((int32_t)write->word);
    map->seen_y[address] = true;
  } else {
    fprintf(stderr, "%u,%06x: the VSS-4 TS load writes only X and Y\n", write->space, address);
    return false;
  }
  ++map->rows;
  return true;
}

static bool read_snapshot(const char *path, int32_t x[R4K_VSS4_X_WORDS],
                          int32_t y[R4K_VSS4_Y_WORDS]) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  bool ok = r4k_fixture_header(file, "R4KXY001");
  for (unsigned bank = 0; ok && bank < 2; ++bank) {
    for (unsigned i = 0; ok && i < 0x800; ++i) {
      uint32_t word;
      if (!r4k_preset_read_word(file, &word)) {
        ok = false;
        break;
      }
      const int32_t value = sign24((int32_t)word);
      if (bank == 0) {
        x[i] = value;
      } else {
        y[i] = value;
      }
    }
  }
  if (fclose(file) != 0) {
    ok = false;
  }
  return ok;
}

/* X:0x05 stages the coefficient copy and the image clears it, so the host's
 * last write is not the word that stays there. */
static int compare_case(const char *prefix, uint32_t preset, unsigned hz) {
  const char *tag = rate_tag(hz);
  if (tag == NULL) {
    fprintf(stderr, "%s: unrecorded rate %u\n", preset_name(preset), hz);
    return -1;
  }
  const uint32_t offset = r4k_params_u32(preset_record(preset) + PRESET_WIZ);
  char path[512];
  snprintf(path, sizeof path, "%s-0x%x-%s-writes.csv", prefix, offset, tag);
  static write_map map;
  memset(&map, 0, sizeof map);
  if (!r4k_params_capture_read(path, false, capture_row, &map)) {
    return -1;
  }

  static r4k_vss4ts_state state;
  if (!apply(preset, hz, &state)) {
    fprintf(stderr, "%s %s: rate rejected\n", preset_name(preset), tag);
    return -1;
  }

  int diffs = 0;
  for (unsigned address = 0; address < R4K_VSS4_X_WORDS; ++address) {
    if (map.seen_x[address] && address != 0x05 && core_x(&state, address) != map.x[address]) {
      printf("%s %s X%03x got %06x want %06x\n", preset_name(preset), tag, address,
             (unsigned)(core_x(&state, address) & 0xffffff), (unsigned)(map.x[address] & 0xffffff));
      ++diffs;
    }
    if (map.seen_y[address] && core_y(&state, address) != map.y[address]) {
      printf("%s %s Y%03x got %06x want %06x\n", preset_name(preset), tag, address,
             (unsigned)(core_y(&state, address) & 0xffffff), (unsigned)(map.y[address] & 0xffffff));
      ++diffs;
    }
  }

  snprintf(path, sizeof path, "%s-0x%x-%s-state.u24be", prefix, offset, tag);
  int32_t snap_x[R4K_VSS4_X_WORDS];
  int32_t snap_y[R4K_VSS4_Y_WORDS];
  if (!read_snapshot(path, snap_x, snap_y)) {
    return -1;
  }
  for (unsigned address = 0; address < R4K_VSS4_X_WORDS; ++address) {
    if (map.seen_x[address] && core_x(&state, address) != snap_x[address]) {
      printf("%s %s X%03x settled %06x got %06x\n", preset_name(preset), tag, address,
             (unsigned)(snap_x[address] & 0xffffff),
             (unsigned)(core_x(&state, address) & 0xffffff));
      ++diffs;
    }
    if (map.seen_y[address] && core_y(&state, address) != snap_y[address]) {
      printf("%s %s Y%03x settled %06x got %06x\n", preset_name(preset), tag, address,
             (unsigned)(snap_y[address] & 0xffffff),
             (unsigned)(core_y(&state, address) & 0xffffff));
      ++diffs;
    }
  }

  printf("%s %s: %u writes, %d mismatches\n", preset_name(preset), tag, map.rows, diffs);
  return diffs;
}

static int compare_captures(const char *prefix) {
  int failures = 0;
  for (uint32_t i = 0; i < packed.case_count; ++i) {
    const unsigned char *record = r4k_params_case(&packed, i);
    const int result =
        compare_case(prefix, r4k_params_u32(record), (unsigned)r4k_params_u32(record + 4));
    failures += result < 0 ? 1 : result;
  }
  return failures == 0 ? 0 : 1;
}

static bool fixture_open(void) {
  if (!r4k_params_fixture_open(&packed, "vss4ts-params.bin", fixture_magic, PRESET_BYTES,
                               CASE_BYTES)) {
    return false;
  }
  if (!r4k_params_fixture_covers(&packed, PRESETS, k_rates, sizeof k_rates / sizeof *k_rates)) {
    r4k_params_fixture_close(&packed);
    return false;
  }
  return true;
}

int main(int argc, char **argv) {
  if (argc > 2) {
    fprintf(stderr, "usage: %s [capture-prefix]\n", argv[0]);
    fprintf(stderr, "  expects <prefix>-<preset offset>-<rate>-writes.csv and -state.u24be\n");
    return 2;
  }
  if (!fixture_open()) {
    return 1;
  }
  const int result = argc == 2 ? compare_captures(argv[1]) : run_fixtures();
  r4k_params_fixture_close(&packed);
  return result;
}
