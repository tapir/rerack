/* Fixture check for the DVR-2 host parameter translation.
 *
 * The fixtures were recorded from the H8 firmware: reverse_engineering's
 * r4k_record runs the real init/load routines with the xemu DSP behind the
 * write port, so the CSV holds the DSP transport as the host emitted it. This
 * test undoes that transport (X:0x41 block buffer, X:4 base, X:5 command) and
 * compares the resulting (space, address, word) map with the native module.
 *
 *   test_dvr2_params                    replay tests/fixtures/dvr2-params.bin
 *   test_dvr2_params writes.csv payload.hex hz    full map for one capture
 */
#include "r4k_dsp_math.h"
#include "r4k_dvr2_internal.h"
#include "r4k_dvr2_setup.h"
#include "r4k_dvr2_transport.h"
#include "r4k_params_fixture.h"
#include "r4k_test_hash.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char fixture_magic[] = "R4KDM001";

/* case: u32 preset index, u32 hz, u64 FNV-1a hash of the final map */
enum {
  CASE_BYTES = 4 + 4 + 8,
  MAX_WRITES = 16384,
  EXPECTED_PRESETS = 14,
};

static const unsigned k_rates[] = {44100, 48000, 88200, 96000};

typedef struct {
  int space;
  uint32_t address;
  uint32_t word;
  size_t sequence;
} entry;

typedef struct {
  entry items[MAX_WRITES];
  size_t count;
  bool overflow;
} write_log;

static void log_emit(void *context, int space, uint32_t address, uint32_t word) {
  write_log *log = context;
  if (log->count < MAX_WRITES) {
    log->items[log->count].space = space;
    log->items[log->count].address = address;
    log->items[log->count].word = word & 0xffffffu;
    log->items[log->count].sequence = log->count;
    ++log->count;
  } else {
    log->overflow = true;
  }
}

static int compare_entry(const void *a, const void *b) {
  const entry *left = a;
  const entry *right = b;
  if (left->space != right->space) {
    return left->space - right->space;
  }
  if (left->address != right->address) {
    return left->address < right->address ? -1 : 1;
  }
  return (left->sequence > right->sequence) - (left->sequence < right->sequence);
}

/* Sort by address and keep the last value written to it. */
static void normalise(write_log *log) {
  qsort(log->items, log->count, sizeof(log->items[0]), compare_entry);
  size_t out = 0;
  for (size_t i = 0; i < log->count; ++i) {
    if (out > 0 && log->items[out - 1].space == log->items[i].space &&
        log->items[out - 1].address == log->items[i].address) {
      log->items[out - 1].word = log->items[i].word;
      continue;
    }
    log->items[out++] = log->items[i];
  }
  log->count = out;
}

static uint64_t hash_entry(uint64_t hash, const entry *e, uint32_t word) {
  const unsigned char bytes[] = {(unsigned char)e->space,
                                 (unsigned char)(e->address >> 16),
                                 (unsigned char)(e->address >> 8),
                                 (unsigned char)e->address,
                                 (unsigned char)(word >> 16),
                                 (unsigned char)(word >> 8),
                                 (unsigned char)word};
  return r4k_test_hash_bytes(hash, bytes, sizeof bytes);
}

static uint64_t hash_log(const write_log *log) {
  uint64_t hash = R4K_TEST_HASH_SEED;
  for (size_t i = 0; i < log->count; ++i) {
    const entry *e = &log->items[i];
    hash = hash_entry(hash, e, e->word);
  }
  return hash;
}

static r4k_dvr2_setup_raw setup_from_params(const r4k_dvr2_params *params) {
  return (r4k_dvr2_setup_raw){
      .pre_delay = params->word[14],
      .decay = params->word[11],
      .lo_decay = params->word[12],
      .hi_decay = params->word[13],
      .q_scale = params->word[32],
      .hi_cut = params->word[31],
      .wet_level = (int16_t)params->word[5],
      .input_trans = params->word[33],
      .trim_lo = params->word[34],
      .mod_depth = params->word[15],
      .lo_res = params->word[16],
      .legacy_mode = params->word[0] == 0,
  };
}

/* The public setup has to stage exactly the words the H8 translation emits for
 * the same preset, in the named coefficient groups. Program patches, the room
 * response, the ramp and the loader's zeroed state words are the translation's
 * own business. */
static size_t check_setup(unsigned hz, const r4k_dvr2_params *params, const write_log *reference) {
  r4k_context context;
  r4k_dvr2_config config;
  const r4k_dvr2_setup_raw raw = setup_from_params(params);
  if (r4k_context_init(&context, hz) != 0 || r4k_dvr2_setup_config(&context, &raw, &config) != 0) {
    fprintf(stderr, "setup rejected fixture %u Hz\n", hz);
    return 1;
  }
  size_t failures = 0;
  bool seen[R4K_DVR2_COEFS] = {false};
  for (size_t i = 0; i < reference->count; ++i) {
    const entry *e = &reference->items[i];
    if (e->space > 1) {
      continue;
    }
    for (unsigned k = 0; k < R4K_DVR2_COEF_SPANS; ++k) {
      const r4k_dvr2_coef_span *span = &r4k_dvr2_coef_spans[k];
      const uint32_t offset = e->address - span->address;
      if ((int)span->y != e->space || offset >= span->words) {
        continue;
      }
      const unsigned index = (unsigned)span->index + offset;
      seen[index] = true;
      if (config.coef[index] != (int32_t)r4k_s24(e->word)) {
        if (failures < 8) {
          fprintf(stderr, "setup %u Hz space %d address %03x: coef %u is %06x, expected %06x\n", hz,
                  e->space, e->address, index, (uint32_t)config.coef[index] & 0xffffffu, e->word);
        }
        ++failures;
      }
      break;
    }
  }
  for (unsigned i = 0; i < R4K_DVR2_COEFS; ++i) {
    if (config.coef[i] != 0 && !seen[i]) {
      if (failures < 8) {
        fprintf(stderr, "setup %u Hz coef %u is %06x, the translation never wrote it\n", hz, i,
                (uint32_t)config.coef[i] & 0xffffffu);
      }
      ++failures;
    }
  }
  if (config.sample_rate != hz) {
    fprintf(stderr, "setup %u Hz kept rate %u\n", hz, config.sample_rate);
    ++failures;
  }
  const int32_t layout = params->low_resolution ? 1 : 0;
  if (config.coef[R4K_DVR2_COEF_X_FLAGS + 1] != layout) {
    fprintf(stderr, "setup %u Hz staged layout %d\n", hz,
            (int)config.coef[R4K_DVR2_COEF_X_FLAGS + 1]);
    ++failures;
  }
  return failures;
}

/* One raw knob and the bounds the H8 keeps for it. `legacy` marks the knobs
 * the legacy setup still reads; the rest it fixes at its own preset values. */
typedef struct {
  size_t offset;
  int low;
  int high;
  int below;
  int above;
  bool legacy;
} limit_case;

static bool limit_config(const r4k_dvr2_setup_raw *base, size_t offset, int value,
                         r4k_dvr2_config *config) {
  r4k_context context;
  r4k_dvr2_setup_raw raw = *base;
  memcpy((char *)&raw + offset, &value, sizeof value);
  return r4k_context_init(&context, 44100) == 0 &&
         r4k_dvr2_setup_config(&context, &raw, config) == 0;
}

/* Every parameter word is clamped to the bounds table at 0xcc160, so a raw
 * value outside a knob's range has to land on the endpoint word for word. */
static size_t check_limits(void) {
  static const r4k_dvr2_setup_raw base = {
      .pre_delay = 125,
      .decay = 32,
      .lo_decay = 10,
      .hi_decay = 67,
      .q_scale = 14,
      .hi_cut = 26,
      .input_trans = 0,
      .trim_lo = 1,
      .mod_depth = 30,
      .lo_res = 0,
      .wet_level = 0,
      .dry_level = 0,
      .dry_enabled = true,
  };
  static const limit_case cases[] = {
      {offsetof(r4k_dvr2_setup_raw, pre_delay), 0, 500, -1, 501, true},
      {offsetof(r4k_dvr2_setup_raw, decay), 4, 45, 3, 46, true},
      {offsetof(r4k_dvr2_setup_raw, lo_decay), 5, 20, 4, 21, true},
      {offsetof(r4k_dvr2_setup_raw, hi_decay), 25, 67, 24, 68, true},
      {offsetof(r4k_dvr2_setup_raw, q_scale), 3, 14, 2, 15, false},
      {offsetof(r4k_dvr2_setup_raw, hi_cut), 16, 26, 15, 27, false},
      {offsetof(r4k_dvr2_setup_raw, mod_depth), 0, 200, -1, 201, false},
      {offsetof(r4k_dvr2_setup_raw, lo_res), 0, 1, -1, 2, false},
      {offsetof(r4k_dvr2_setup_raw, input_trans), 0, 1, -1, 2, false},
      {offsetof(r4k_dvr2_setup_raw, trim_lo), 0, 1, -1, 2, false},
      {offsetof(r4k_dvr2_setup_raw, wet_level), -100, 0, -101, 1, true},
      {offsetof(r4k_dvr2_setup_raw, dry_level), -100, 0, -101, 1, true},
  };
  size_t failures = 0;
  for (unsigned mode = 0; mode < 2; ++mode) {
    r4k_dvr2_setup_raw raw = base;
    raw.legacy_mode = mode != 0;
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
      const limit_case *c = &cases[i];
      r4k_dvr2_config low, below, high, above;
      if (!limit_config(&raw, c->offset, c->low, &low) ||
          !limit_config(&raw, c->offset, c->below, &below) ||
          !limit_config(&raw, c->offset, c->high, &high) ||
          !limit_config(&raw, c->offset, c->above, &above)) {
        fprintf(stderr, "limit case %zu: setup rejected the raw values\n", i);
        ++failures;
        continue;
      }
      if (memcmp(&low, &below, sizeof low) != 0) {
        fprintf(stderr, "limit case %zu: %d does not clamp to %d\n", i, c->below, c->low);
        ++failures;
      }
      if (memcmp(&high, &above, sizeof high) != 0) {
        fprintf(stderr, "limit case %zu: %d does not clamp to %d\n", i, c->above, c->high);
        ++failures;
      }
      const bool one_config = memcmp(&low, &high, sizeof low) == 0;
      if (raw.legacy_mode) {
        /* The legacy setup fixes the tone and resolution knobs at its own
         * values, so only the knobs it reads may move the config. */
        if (one_config == c->legacy) {
          fprintf(stderr, "limit case %zu: the range %d..%d %s in legacy mode\n", i, c->low,
                  c->high, one_config ? "changes the config" : "stages one config");
          ++failures;
        }
        continue;
      }
      r4k_dvr2_config inside_low, inside_high;
      if (!limit_config(&raw, c->offset, c->low + 1, &inside_low) ||
          !limit_config(&raw, c->offset, c->high - 1, &inside_high)) {
        fprintf(stderr, "limit case %zu: setup rejected the inner raw values\n", i);
        ++failures;
        continue;
      }
      if (memcmp(&low, &inside_low, sizeof low) == 0 ||
          memcmp(&high, &inside_high, sizeof high) == 0) {
        fprintf(stderr, "limit case %zu: the range %d..%d stops short of an endpoint\n", i, c->low,
                c->high);
        ++failures;
      }
    }
  }
  return failures;
}

static int run_fixtures(void) {
  r4k_params_fixture file;
  if (!r4k_params_fixture_open(&file, "dvr2-params.bin", fixture_magic, R4K_DVR2_PAYLOAD_BYTES,
                               CASE_BYTES)) {
    return 2;
  }
  if (!r4k_params_fixture_covers(&file, EXPECTED_PRESETS, k_rates,
                                 sizeof k_rates / sizeof *k_rates)) {
    r4k_params_fixture_close(&file);
    return 2;
  }
  size_t failures = 0;
  for (uint32_t i = 0; i < file.case_count; ++i) {
    const unsigned char *record = r4k_params_case(&file, i);
    const uint8_t *payload = r4k_params_preset(&file, r4k_params_u32(record));
    const unsigned hz = r4k_params_u32(record + 4);
    const uint64_t hash = r4k_params_u64(record + 8);
    r4k_dvr2_params params;
    write_log log = {0};
    r4k_dvr2_params_decode(&params, payload);
    if (params.low_resolution != (params.word[16] != 0)) {
      fprintf(stderr, "case %u: layout flag does not follow word 16\n", i);
      ++failures;
    }
    const int status = r4k_dvr2_params_configure(&params, hz, NULL, log_emit, &log);
    normalise(&log);
    const uint64_t actual = hash_log(&log);
    if (actual != hash) {
      fprintf(stderr, "case %u (%u Hz): expected %016llx, got %016llx\n", i, hz,
              (unsigned long long)hash, (unsigned long long)actual);
      ++failures;
    }
    if (status != R4K_DVR2_OK) {
      fprintf(stderr, "case %u: parameter status %d\n", i, status);
      ++failures;
    }
    failures += check_setup(hz, &params, &log);
  }
  static const unsigned rejected[] = {0, 22050, 44101, 192000};
  for (size_t i = 0; i < sizeof rejected / sizeof *rejected; ++i) {
    r4k_dvr2_params params = {0};
    write_log log = {0};
    const int status = r4k_dvr2_params_configure(&params, rejected[i], NULL, log_emit, &log);
    if (status != R4K_DVR2_UNSUPPORTED_RATE || log.count != 0) {
      fprintf(stderr, "%u Hz: status %d after %zu writes, expected the unsupported-rate status\n",
              rejected[i], status, log.count);
      ++failures;
    }
  }
  r4k_dvr2_params params = {0};
  write_log log = {0};
  if (r4k_dvr2_params_configure(NULL, 48000, NULL, log_emit, &log) != R4K_DVR2_INVALID_ARGUMENT ||
      r4k_dvr2_params_configure(&params, 48000, NULL, NULL, &log) != R4K_DVR2_INVALID_ARGUMENT) {
    fputs("configure did not reject a NULL argument\n", stderr);
    ++failures;
  }
  printf("%u fixtures, %zu failures\n", file.case_count, failures);
  const size_t limit_failures = check_limits();
  printf("limits: %zu mismatches over twelve knobs in both modes\n", limit_failures);
  failures += limit_failures;
  r4k_params_fixture_close(&file);
  return failures == 0 ? 0 : 1;
}

/* Undo the DSP transport in a recorded write log. */
typedef struct {
  r4k_dvr2_transport bus;
  write_log *log;
} capture;

static bool capture_row(void *context, const r4k_params_write *write) {
  capture *state = context;
  return r4k_dvr2_transport_write(&state->bus, (int)write->space, write->address, write->word,
                                  log_emit, state->log);
}

static bool load_capture(const char *path, write_log *log) {
  capture state = {.log = log};
  return r4k_params_capture_read(path, false, capture_row, &state) && !state.bus.pending &&
         !log->overflow;
}

static int run_capture(const char *path, const char *hex, unsigned hz) {
  uint8_t payload[R4K_DVR2_PAYLOAD_BYTES];
  if (!r4k_params_hex(hex, payload, sizeof payload)) {
    fputs("payload must be 140 hex digits\n", stderr);
    return 2;
  }
  write_log reference = {0};
  if (!load_capture(path, &reference)) {
    return 2;
  }
  normalise(&reference);
  r4k_dvr2_params params;
  write_log native = {0};
  r4k_dvr2_params_decode(&params, payload);
  const int status = r4k_dvr2_params_configure(&params, hz, NULL, log_emit, &native);
  if (status != R4K_DVR2_OK) {
    fprintf(stderr, "%u Hz: parameter status %d\n", hz, status);
    return 2;
  }
  normalise(&native);
  size_t checked = 0;
  size_t failures = 0;
  /* The layout must be visible in the emitted patch words. */
  const bool low_resolution = params.low_resolution || params.word[0] == 0;
  const uint32_t expected_mix = low_resolution ? 0x200048 : 0x208f00;
  const uint32_t expected_descriptor = low_resolution ? 0x02099e : 0x56e100;
  bool mix_found = false;
  bool descriptor_found = false;
  for (size_t i = 0; i < native.count; ++i) {
    const entry *e = &native.items[i];
    if (e->space != 2) {
      continue;
    }
    if (e->address == 0x34e) {
      mix_found = true;
      if (e->word != expected_mix) {
        fprintf(stderr, "P:034e = %06x, expected %06x for this layout\n", e->word, expected_mix);
        ++failures;
      }
    }
    if (e->address == 0x3a0) {
      descriptor_found = true;
      if (e->word != expected_descriptor) {
        fprintf(stderr, "P:03a0 = %06x, expected %06x for this layout\n", e->word,
                expected_descriptor);
        ++failures;
      }
    }
  }
  if (!mix_found || !descriptor_found) {
    fputs("the patch did not stage both layout words\n", stderr);
    ++failures;
  }
  uint64_t reference_hash = R4K_TEST_HASH_SEED;
  for (size_t i = 0; i < native.count; ++i) {
    const entry *e = &native.items[i];
    uint32_t expected = 0; /* An unwritten slot reads as zero in DSP memory. */
    for (size_t k = 0; k < reference.count; ++k) {
      if (reference.items[k].space == e->space && reference.items[k].address == e->address) {
        expected = reference.items[k].word;
        break;
      }
    }
    reference_hash = hash_entry(reference_hash, e, expected);
    ++checked;
    if (expected != e->word) {
      if (failures < 16) {
        fprintf(stderr, "space %d address %04x: expected %06x, got %06x\n", e->space, e->address,
                expected, e->word);
      }
      ++failures;
    }
  }
  if (checked == 0) {
    fprintf(stderr, "%u Hz: the patch emitted no words\n", hz);
    ++failures;
  }
  printf("%zu words checked, %zu mismatches\n", checked, failures);
  printf("reference %016llx, %zu words\n", (unsigned long long)reference_hash, checked);
  return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
  if (r4k_params_capture_selfcheck() != 0) {
    return 1;
  }
  if (argc == 4) {
    return run_capture(argv[1], argv[2], (unsigned)strtoul(argv[3], NULL, 0));
  }
  if (argc != 1) {
    fprintf(stderr, "usage: %s [writes.csv payload.hex hz]\n", argv[0]);
    return 2;
  }
  return run_fixtures();
}
