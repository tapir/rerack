#ifndef R4K_PARAMS_FIXTURE_H
#define R4K_PARAMS_FIXTURE_H

/* Preset parameter fixture: the factory preset payloads the host reads and the
 * write map the firmware produces for each one. Big-endian throughout, like
 * the firmware words it holds.
 *
 *   8 bytes  magic
 *   u32      preset records
 *   u32      case records
 *   preset records, then case records. A preset record starts with a
 *   NUL-padded name when the test carries one, so a failure names the preset.
 *   A case record starts with the u32 index of the preset it replays; the rest
 *   of it is the test's own expected results.
 *
 * FIXTURES overrides the directory, else the repository fixtures are read when
 * the test runs from the repository root.
 */
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define R4K_PARAMS_NAME 24u
#define R4K_PARAMS_MAGIC_BYTES 8u
#define R4K_PARAMS_HEADER (R4K_PARAMS_MAGIC_BYTES + 8u)

typedef struct {
  unsigned char *data;
  const unsigned char *presets;
  const unsigned char *cases;
  uint32_t preset_count;
  uint32_t case_count;
  unsigned preset_bytes;
  unsigned case_bytes;
} r4k_params_fixture;

static inline uint16_t r4k_params_u16(const unsigned char *p) {
  return (uint16_t)((uint16_t)p[0] << 8 | p[1]);
}

static inline uint32_t r4k_params_u32(const unsigned char *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static inline uint64_t r4k_params_u64(const unsigned char *p) {
  return (uint64_t)r4k_params_u32(p) << 32 | r4k_params_u32(p + 4);
}

/* The capture log spells the same bytes, two hex digits each. */
static inline bool r4k_params_hex(const char *hex, unsigned char *bytes, size_t size) {
  if (strlen(hex) != 2u * size) {
    return false;
  }
  for (size_t i = 0; i < size; ++i) {
    const char pair[3] = {hex[2 * i], hex[2 * i + 1], '\0'};
    if (!isxdigit((unsigned char)pair[0]) || !isxdigit((unsigned char)pair[1])) {
      return false;
    }
    bytes[i] = (unsigned char)strtoul(pair, NULL, 16);
  }
  return true;
}

static inline const unsigned char *r4k_params_preset(const r4k_params_fixture *fixture,
                                                     uint32_t index) {
  return fixture->presets + (size_t)index * fixture->preset_bytes;
}

static inline const unsigned char *r4k_params_case(const r4k_params_fixture *fixture,
                                                   uint32_t index) {
  return fixture->cases + (size_t)index * fixture->case_bytes;
}

/* The packed fixtures hold the full preset-by-rate matrix. A file that lost
 * cases, repeated one, or gained an unrecorded rate is not a smaller truth. */
static inline bool r4k_params_fixture_covers(const r4k_params_fixture *fixture, uint32_t presets,
                                             const unsigned *rates, size_t rate_count) {
  if (fixture->preset_count != presets) {
    fprintf(stderr, "%u presets, expected %u\n", fixture->preset_count, presets);
    return false;
  }
  const size_t expected = (size_t)presets * rate_count;
  if (fixture->case_count != expected) {
    fprintf(stderr, "%u cases, expected %zu\n", fixture->case_count, expected);
    return false;
  }
  for (uint32_t i = 0; i < fixture->case_count; ++i) {
    const unsigned char *record = r4k_params_case(fixture, i);
    const uint32_t index = r4k_params_u32(record);
    const unsigned hz = r4k_params_u32(record + 4);
    bool known = false;
    for (size_t k = 0; k < rate_count; ++k) {
      known = known || hz == rates[k];
    }
    if (!known) {
      fprintf(stderr, "case %u: unrecorded rate %u\n", i, hz);
      return false;
    }
    for (uint32_t k = 0; k < i; ++k) {
      const unsigned char *other = r4k_params_case(fixture, k);
      if (r4k_params_u32(other) == index && r4k_params_u32(other + 4) == hz) {
        fprintf(stderr, "case %u repeats preset %u at %u Hz\n", i, index, hz);
        return false;
      }
    }
  }
  return true;
}

/* One row of a recorded write log: space,address,word[,caller]. The
 * recorder writes fixed-width hex, so a short, long or overflowing field is a
 * corrupt capture rather than a number to clamp. */
typedef struct {
  unsigned space;
  uint32_t address;
  uint32_t word;
  uint32_t pc;
  bool has_pc;
} r4k_params_write;

static inline bool r4k_params_hex_field(const char *text, size_t digits, uint32_t *value) {
  uint32_t word = 0;
  for (size_t i = 0; i < digits; ++i) {
    const char digit = text[i];
    if (digit >= '0' && digit <= '9') {
      word = word << 4 | (uint32_t)(digit - '0');
    } else if (digit >= 'a' && digit <= 'f') {
      word = word << 4 | (uint32_t)(digit - 'a' + 10);
    } else if (digit >= 'A' && digit <= 'F') {
      word = word << 4 | (uint32_t)(digit - 'A' + 10);
    } else {
      return false;
    }
  }
  *value = word;
  return true;
}

static inline bool r4k_params_write_parse(const char *line, r4k_params_write *write) {
  memset(write, 0, sizeof *write);
  const size_t length = strlen(line);
  if (length != 16 && length != 23) {
    return false;
  }
  if (line[length - 1] != '\n' || line[0] < '0' || line[0] > '2' || line[1] != ',' ||
      line[8] != ',' || !r4k_params_hex_field(line + 2, 6, &write->address) ||
      !r4k_params_hex_field(line + 9, 6, &write->word)) {
    return false;
  }
  write->space = (unsigned)(line[0] - '0');
  if (write->address >= (write->space == 2 ? 0x1000u : 0x200000u)) {
    return false;
  }
  if (length == 23) {
    if (line[15] != ',' || !r4k_params_hex_field(line + 16, 6, &write->pc)) {
      return false;
    }
    write->has_pc = true;
  }
  return true;
}

typedef bool (*r4k_params_write_sink)(void *context, const r4k_params_write *write);

static inline bool r4k_params_capture_read(const char *path, bool need_pc,
                                           r4k_params_write_sink sink, void *context) {
  FILE *file = fopen(path, "r");
  if (file == NULL) {
    perror(path);
    return false;
  }
  char line[128];
  bool ok = fgets(line, sizeof line, file) != NULL;
  bool four = false;
  if (ok && strcmp(line, "space,address,word,caller\n") == 0) {
    four = true;
  } else if (ok && strcmp(line, "space,address,word\n") == 0) {
    four = false;
  } else {
    fprintf(stderr, "%s: not a write log\n", path);
    ok = false;
  }
  if (ok && need_pc && !four) {
    fprintf(stderr, "%s: the write log holds no caller column\n", path);
    ok = false;
  }
  size_t rows = 0;
  while (ok && fgets(line, sizeof line, file) != NULL) {
    r4k_params_write write;
    ++rows;
    if (!r4k_params_write_parse(line, &write) || write.has_pc != four) {
      fprintf(stderr, "%s: malformed write at line %zu\n", path, rows + 1);
      ok = false;
    } else {
      ok = sink(context, &write);
    }
  }
  if (ok && rows == 0) {
    fprintf(stderr, "%s: holds no writes\n", path);
    ok = false;
  }
  ok = ok && !ferror(file);
  return fclose(file) == 0 && ok;
}

/* The reader rejects by design; keep the fixed widths and ranges honest. */
static inline unsigned r4k_params_capture_selfcheck(void) {
  static const struct {
    const char *line;
    bool valid;
  } trials[] = {
      {"1,000468,0f9e4a\n", true},          {"2,0007be,0080ff,02c3ce\n", true},
      {"1,000468,0F9E4A,04DDE8\n", true},   {"3,000468,0f9e4a,04dde8\n", false},
      {"1,00468,0f9e4a,04dde8\n", false},   {"1,000468,0f9e4a,04dde\n", false},
      {"1,000468,0f9e4a,04dde88\n", false}, {"1,200000,0f9e4a,04dde8\n", false},
      {"2,001000,0f9e4a,04dde8\n", false},  {"1,000468,0f9e4a,0x4dde8\n", false},
      {"1,000468,0f9e4a,04dde8", false},
  };
  unsigned failures = 0;
  for (size_t i = 0; i < sizeof trials / sizeof *trials; ++i) {
    r4k_params_write write;
    if (r4k_params_write_parse(trials[i].line, &write) != trials[i].valid) {
      fprintf(stderr, "capture row self-check %zu: %s\n", i,
              trials[i].valid ? "rejected" : "accepted");
      ++failures;
    }
  }
  return failures;
}

static inline void r4k_params_fixture_close(r4k_params_fixture *fixture) {
  free(fixture->data);
  memset(fixture, 0, sizeof *fixture);
}

static inline bool r4k_params_fixture_open(r4k_params_fixture *fixture, const char *name,
                                           const char *magic, unsigned preset_bytes,
                                           unsigned case_bytes) {
  memset(fixture, 0, sizeof *fixture);
  const char *dir = getenv("FIXTURES");
  if (dir == NULL || dir[0] == '\0') {
    dir = "tests/fixtures";
  }
  char path[1024];
  const int written = snprintf(path, sizeof path, "%s/%s", dir, name);
  if (written < 0 || (size_t)written >= sizeof path) {
    fprintf(stderr, "fixture path too long: %s/%s\n", dir, name);
    return false;
  }
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  long length = 0;
  if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) < 0 || (uintmax_t)length > SIZE_MAX ||
      fseek(file, 0, SEEK_SET) != 0) {
    fprintf(stderr, "%s: cannot size the fixture\n", path);
    fclose(file);
    return false;
  }
  unsigned char *data = malloc(length == 0 ? 1u : (size_t)length);
  const bool read = data != NULL && fread(data, 1, (size_t)length, file) == (size_t)length;
  if (fclose(file) != 0 || !read) {
    fprintf(stderr, "%s: cannot read the fixture\n", path);
    free(data);
    return false;
  }
  fixture->data = data;
  const size_t bytes = (size_t)length;
  if (bytes < R4K_PARAMS_HEADER || memcmp(data, magic, R4K_PARAMS_MAGIC_BYTES) != 0) {
    fprintf(stderr, "%s: not a %s fixture\n", path, name);
    goto fail;
  }
  fixture->preset_count = r4k_params_u32(data + 8);
  fixture->case_count = r4k_params_u32(data + 12);
  if (fixture->preset_count == 0 || fixture->case_count == 0) {
    fprintf(stderr, "%s: holds no records\n", path);
    goto fail;
  }
  const size_t records = bytes - R4K_PARAMS_HEADER;
  if (preset_bytes == 0 || case_bytes < sizeof(uint32_t) ||
      fixture->preset_count > records / preset_bytes) {
    fprintf(stderr, "%s: invalid preset record count\n", path);
    goto fail;
  }
  const size_t presets = (size_t)fixture->preset_count * preset_bytes;
  if ((records - presets) % case_bytes != 0 ||
      (records - presets) / case_bytes != fixture->case_count) {
    fprintf(stderr, "%s: invalid case record count\n", path);
    goto fail;
  }
  fixture->preset_bytes = preset_bytes;
  fixture->case_bytes = case_bytes;
  fixture->presets = data + R4K_PARAMS_HEADER;
  fixture->cases = fixture->presets + presets;
  for (uint32_t i = 0; i < fixture->case_count; ++i) {
    const uint32_t index = r4k_params_u32(r4k_params_case(fixture, i));
    if (index >= fixture->preset_count) {
      fprintf(stderr, "%s: case %u replays preset %u of %u\n", path, i, index,
              fixture->preset_count);
      goto fail;
    }
  }
  return true;

fail:
  r4k_params_fixture_close(fixture);
  return false;
}

#endif /* R4K_PARAMS_FIXTURE_H */
