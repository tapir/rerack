#include "h35k_fixture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEADER_BYTES 16u
#define SECTION_BYTES 12u

static const char k_magic[8] = {'H', '3', '5', 'K', 'F', 'I', 'X', '1'};

static uint32_t get_u32(const unsigned char *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_u32(unsigned char *p, uint32_t value) {
  p[0] = (unsigned char)(value & 0xFFu);
  p[1] = (unsigned char)((value >> 8) & 0xFFu);
  p[2] = (unsigned char)((value >> 16) & 0xFFu);
  p[3] = (unsigned char)((value >> 24) & 0xFFu);
}

static uint16_t get_u16(const unsigned char *p) {
  return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

static void put_u16(unsigned char *p, uint16_t value) {
  p[0] = (unsigned char)(value & 0xFFu);
  p[1] = (unsigned char)((value >> 8) & 0xFFu);
}

static int32_t get_i32(const unsigned char *p) { return (int32_t)get_u32(p); }

static int16_t get_i16(const unsigned char *p) { return (int16_t)get_u16(p); }

static unsigned fixed_size(unsigned kind) {
  switch (kind) {
  case H35K_FIX_KNOBS:
    return H35K_FIX_KNOBS_SIZE;
  case H35K_FIX_OUTPUT:
    return H35K_FIX_OUTPUT_SIZE;
  default:
    return 0;
  }
}

int h35k_fixture_load(h35k_fixture *fixture, const char *path) {
  memset(fixture, 0, sizeof *fixture);
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    fprintf(stderr, "h35k: cannot open %s\n", path);
    return -1;
  }
  if (fseek(file, 0, SEEK_END) != 0) {
    fclose(file);
    return -1;
  }
  long length = ftell(file);
  if (length < 0 || fseek(file, 0, SEEK_SET) != 0) {
    fclose(file);
    return -1;
  }
  size_t bytes = (size_t)length;
  unsigned char *data = malloc(bytes + 1u);
  if (data == NULL || fread(data, 1, bytes, file) != bytes) {
    fprintf(stderr, "h35k: cannot read %s\n", path);
    free(data);
    fclose(file);
    return -1;
  }
  fclose(file);
  fixture->data = data;
  fixture->bytes = bytes;

  if (bytes < HEADER_BYTES || memcmp(data, k_magic, sizeof k_magic) != 0) {
    fprintf(stderr, "h35k: %s is not a fixture file\n", path);
    goto fail;
  }
  if (get_u32(data + 8) != H35K_FIXTURE_RATE) {
    fprintf(stderr, "h35k: %s holds a rate of %u, not %u\n", path, get_u32(data + 8),
            H35K_FIXTURE_RATE);
    goto fail;
  }
  uint32_t sections = get_u32(data + 12);
  size_t offset = HEADER_BYTES;
  unsigned previous = 0;
  for (uint32_t s = 0; s < sections; s++) {
    if (offset + SECTION_BYTES > bytes) {
      fprintf(stderr, "h35k: %s is truncated in section %u\n", path, s);
      goto fail;
    }
    unsigned kind = get_u32(data + offset);
    uint32_t size = get_u32(data + offset + 4);
    uint32_t count = get_u32(data + offset + 8);
    offset += SECTION_BYTES;
    if (kind <= previous || kind > H35K_FIX_KINDS) {
      fprintf(stderr, "h35k: %s section %u has kind %u\n", path, s, kind);
      goto fail;
    }
    previous = kind;
    unsigned fixed = fixed_size(kind);
    if (fixed != 0u && size != fixed) {
      fprintf(stderr, "h35k: %s kind %u has record size %u, not %u\n", path, kind, size, fixed);
      goto fail;
    }
    if (kind == H35K_FIX_KNOBS) {
      if (count == 0u || count > 0x3FFFFFFFu) {
        fprintf(stderr, "h35k: %s has %u knobs\n", path, count);
        goto fail;
      }
      fixture->knobs = count;
    } else if (kind == H35K_FIX_SETUP) {
      const uint32_t minimum = 4u * fixture->knobs;
      if (fixture->knobs == 0u || size < minimum || ((size - minimum) & 1u) != 0u) {
        fprintf(stderr, "h35k: %s setup record is %u bytes\n", path, size);
        goto fail;
      }
    } else if (kind == H35K_FIX_SEGMENT) {
      if (fixture->knobs == 0u || size != 4u * (fixture->knobs + 1u)) {
        fprintf(stderr, "h35k: %s segment record is %u bytes\n", path, size);
        goto fail;
      }
    }
    size_t records = (size_t)size * (size_t)count;
    if (size != 0u && count != 0u && records / (size_t)count != (size_t)size) {
      fprintf(stderr, "h35k: %s section %u overflows\n", path, s);
      goto fail;
    }
    if (records > bytes - offset) {
      fprintf(stderr, "h35k: %s is truncated in section %u\n", path, s);
      goto fail;
    }
    fixture->offset[kind] = offset;
    fixture->size[kind] = size;
    fixture->count[kind] = count;
    offset += records;
  }
  if (offset != bytes) {
    fprintf(stderr, "h35k: %s has %zu trailing bytes\n", path, bytes - offset);
    goto fail;
  }
  return 0;

fail:
  h35k_fixture_free(fixture);
  return -1;
}

void h35k_fixture_free(h35k_fixture *fixture) {
  free(fixture->data);
  fixture->data = NULL;
  fixture->bytes = 0;
}

const void *h35k_fixture_records(const h35k_fixture *fixture, unsigned kind, uint32_t *count,
                                 uint32_t *size) {
  if (kind == 0u || kind > H35K_FIX_KINDS || fixture->size[kind] == 0u) {
    return NULL;
  }
  if (count != NULL) {
    *count = fixture->count[kind];
  }
  if (size != NULL) {
    *size = fixture->size[kind];
  }
  return fixture->data + fixture->offset[kind];
}

int h35k_fixture_writer_open(h35k_fixture_writer *writer, const char *path) {
  memset(writer, 0, sizeof *writer);
  size_t length = strlen(path);
  writer->path = malloc(length + 1u);
  if (writer->path == NULL) {
    return -1;
  }
  memcpy(writer->path, path, length + 1u);
  return 0;
}

int h35k_fixture_writer_add(h35k_fixture_writer *writer, unsigned kind, uint32_t size,
                            const void *record) {
  if (kind == 0u || kind > H35K_FIX_KINDS || size == 0u) {
    return -1;
  }
  size_t *used = &writer->used[kind];
  if (writer->size[kind] != 0u && writer->size[kind] != size) {
    return -1;
  }
  writer->size[kind] = size;
  if (*used + size > writer->cap[kind]) {
    size_t cap = writer->cap[kind] == 0u ? 4096u : writer->cap[kind];
    while (cap < *used + size) {
      cap *= 2u;
    }
    unsigned char *grown = realloc(writer->data[kind], cap);
    if (grown == NULL) {
      return -1;
    }
    writer->data[kind] = grown;
    writer->cap[kind] = cap;
  }
  memcpy(writer->data[kind] + *used, record, size);
  *used += size;
  writer->count[kind]++;
  return 0;
}

int h35k_fixture_writer_close(h35k_fixture_writer *writer) {
  if (writer->path == NULL) {
    return -1;
  }
  size_t length = strlen(writer->path);
  char *tmp = malloc(length + sizeof ".tmp");
  int status = -1;
  if (tmp == NULL) {
    goto done;
  }
  memcpy(tmp, writer->path, length);
  memcpy(tmp + length, ".tmp", sizeof ".tmp");
  FILE *file = fopen(tmp, "wb");
  if (file == NULL) {
    free(tmp);
    goto done;
  }
  unsigned char header[HEADER_BYTES];
  uint32_t sections = 0;
  for (unsigned kind = 1; kind <= H35K_FIX_KINDS; kind++) {
    if (writer->count[kind] != 0u) {
      sections++;
    }
  }
  memcpy(header, k_magic, sizeof k_magic);
  put_u32(header + 8, H35K_FIXTURE_RATE);
  put_u32(header + 12, sections);
  int ok = fwrite(header, 1, sizeof header, file) == sizeof header;
  for (unsigned kind = 1; ok && kind <= H35K_FIX_KINDS; kind++) {
    if (writer->count[kind] == 0u) {
      continue;
    }
    unsigned char section[SECTION_BYTES];
    put_u32(section, kind);
    put_u32(section + 4, writer->size[kind]);
    put_u32(section + 8, writer->count[kind]);
    ok = fwrite(section, 1, sizeof section, file) == sizeof section &&
         fwrite(writer->data[kind], 1, writer->used[kind], file) == writer->used[kind];
  }
  ok = fclose(file) == 0 && ok;
  if (ok && rename(tmp, writer->path) != 0) {
    ok = 0;
  }
  if (!ok) {
    remove(tmp);
  }
  free(tmp);
  status = ok ? 0 : -1;
done:
  h35k_fixture_writer_abort(writer);
  return status;
}

void h35k_fixture_writer_abort(h35k_fixture_writer *writer) {
  for (unsigned kind = 1; kind <= H35K_FIX_KINDS; kind++) {
    free(writer->data[kind]);
    writer->data[kind] = NULL;
  }
  free(writer->path);
  writer->path = NULL;
  memset(writer->used, 0, sizeof writer->used);
  memset(writer->cap, 0, sizeof writer->cap);
  memset(writer->size, 0, sizeof writer->size);
  memset(writer->count, 0, sizeof writer->count);
}

void h35k_fixture_put_i32(unsigned char *record, uint32_t words, const int32_t *values) {
  for (uint32_t i = 0; i < words; i++) {
    put_u32(record + 4u * i, (uint32_t)values[i]);
  }
}

void h35k_fixture_get_i32(const void *record, uint32_t words, int32_t *values) {
  const unsigned char *bytes = record;
  for (uint32_t i = 0; i < words; i++) {
    values[i] = get_i32(bytes + 4u * i);
  }
}

void h35k_fixture_put_i16(unsigned char *record, uint32_t words, const int16_t *values) {
  for (uint32_t i = 0; i < words; i++) {
    put_u16(record + 2u * i, (uint16_t)values[i]);
  }
}

void h35k_fixture_get_i16(const void *record, uint32_t words, int16_t *values) {
  const unsigned char *bytes = record;
  for (uint32_t i = 0; i < words; i++) {
    values[i] = get_i16(bytes + 2u * i);
  }
}

void h35k_fixture_put_setup(unsigned char *record, uint32_t knobs, const int32_t *values,
                            uint32_t words, const int16_t *setup_words) {
  h35k_fixture_put_i32(record, knobs, values);
  h35k_fixture_put_i16(record + 4u * knobs, words, setup_words);
}

void h35k_fixture_get_setup(const void *record, uint32_t knobs, int32_t *values, uint32_t words,
                            int16_t *setup_words) {
  if (values != NULL) {
    h35k_fixture_get_i32(record, knobs, values);
  }
  if (setup_words != NULL) {
    h35k_fixture_get_i16((const unsigned char *)record + 4u * knobs, words, setup_words);
  }
}

void h35k_fixture_put_segment(unsigned char *record, uint32_t knobs, const int32_t *values,
                              uint32_t frames) {
  h35k_fixture_put_i32(record, knobs, values);
  put_u32(record + 4u * knobs, frames);
}

void h35k_fixture_get_segment(const void *record, uint32_t knobs, int32_t *values,
                              uint32_t *frames) {
  if (values != NULL) {
    h35k_fixture_get_i32(record, knobs, values);
  }
  if (frames != NULL) {
    *frames = get_u32((const unsigned char *)record + 4u * knobs);
  }
}

void h35k_fixture_put_knob(unsigned char *record, const h35k_fixture_knob *knob) {
  memset(record, 0, H35K_FIX_KNOBS_SIZE);
  size_t length = strlen(knob->name);
  if (length >= H35K_FIXTURE_NAME) {
    length = H35K_FIXTURE_NAME - 1u;
  }
  memcpy(record, knob->name, length);
  put_u32(record + H35K_FIXTURE_NAME, (uint32_t)knob->min);
  put_u32(record + H35K_FIXTURE_NAME + 4u, (uint32_t)knob->max);
  put_u32(record + H35K_FIXTURE_NAME + 8u, (uint32_t)knob->def);
}

void h35k_fixture_get_knob(const void *record, h35k_fixture_knob *knob) {
  const unsigned char *bytes = record;
  memcpy(knob->name, bytes, H35K_FIXTURE_NAME);
  knob->name[H35K_FIXTURE_NAME] = '\0';
  knob->min = get_i32(bytes + H35K_FIXTURE_NAME);
  knob->max = get_i32(bytes + H35K_FIXTURE_NAME + 4u);
  knob->def = get_i32(bytes + H35K_FIXTURE_NAME + 8u);
}

void h35k_fixture_put_output(unsigned char *record, int16_t left, int16_t right) {
  put_u16(record, (uint16_t)left);
  put_u16(record + 2, (uint16_t)right);
}

void h35k_fixture_get_output(const void *record, int16_t *left, int16_t *right) {
  const unsigned char *bytes = record;
  *left = get_i16(bytes);
  *right = get_i16(bytes + 2);
}

void h35k_fixture_put_da_mix(unsigned char *record, const int16_t wet[2], const int16_t dry[2]) {
  record[0] = (unsigned char)wet[0];
  record[1] = (unsigned char)dry[0];
  record[2] = (unsigned char)wet[1];
  record[3] = (unsigned char)dry[1];
}

void h35k_fixture_get_da_mix(const void *record, int16_t wet[2], int16_t dry[2]) {
  const unsigned char *bytes = record;
  wet[0] = bytes[0];
  dry[0] = bytes[1];
  wet[1] = bytes[2];
  dry[1] = bytes[3];
}

/* The channel is the conversion word's top bit. */
void h35k_fixture_put_da_timing(unsigned char *record, unsigned channel, uint32_t conversion,
                                uint32_t step) {
  put_u32(record, (conversion & 0x7FFFFFFFu) | ((uint32_t)(channel & 1u) << 31));
  put_u32(record + 4, step);
}

void h35k_fixture_get_da_timing(const void *record, unsigned *channel, uint32_t *conversion,
                                uint32_t *step) {
  const unsigned char *bytes = record;
  const uint32_t word = get_u32(bytes);
  *channel = (unsigned)(word >> 31);
  *conversion = word & 0x7FFFFFFFu;
  *step = get_u32(bytes + 4);
}
