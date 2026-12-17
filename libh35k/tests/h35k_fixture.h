/* Fixture container: the firmware's answers plus the knob values that produced
 * them, so a file describes itself. Little-endian throughout.
 *
 *   16-byte header: "H35KFIX1", u32 rate, u32 section count
 *   per section:    u32 kind, u32 record size, u32 record count, records
 *
 * An effect whose D/As run off the synthesizers holds its conversions instead
 * of outputs: one DA_MIX record per segment, the Mix MDAC codes in force; one
 * DA_WORD per conversion, in time order (left first at one time); and a
 * DA_TIMING record wherever a channel's time step changes. A converter's
 * conversion n comes `step` eighths of a DSP cycle after its conversion n - 1,
 * `step` being the one its latest record at or before n gives; the record for
 * n = 0 gives the time from the start of the run.
 */
#ifndef H35K_FIXTURE_H
#define H35K_FIXTURE_H

#include "h35k_base.h"

#include <stddef.h>
#include <stdint.h>

#define H35K_FIXTURE_RATE H35K_DEVICE_RATE
#define H35K_FIXTURE_NAME 24u

enum h35k_fixture_kind {
  H35K_FIX_KNOBS = 1,
  H35K_FIX_SETUP = 2,
  H35K_FIX_SEGMENT = 3,
  H35K_FIX_OUTPUT = 4,
  H35K_FIX_TMS = 5, /* tests/h35k_tms32010.h */
  H35K_FIX_DA_MIX = 6,
  H35K_FIX_DA_TIMING = 7,
  H35K_FIX_DA_WORD = 8,
  H35K_FIX_KINDS = 8
};

#define H35K_FIX_KNOBS_SIZE 36u
#define H35K_FIX_OUTPUT_SIZE 4u
#define H35K_FIX_DA_MIX_SIZE 4u
#define H35K_FIX_DA_TIMING_SIZE 8u
#define H35K_FIX_DA_WORD_SIZE 2u

/* One knob as the firmware descriptor prints it. */
typedef struct {
  char name[H35K_FIXTURE_NAME + 1u];
  int32_t min;
  int32_t max;
  int32_t def;
} h35k_fixture_knob;

typedef struct {
  unsigned char *data;
  size_t bytes;
  uint32_t knobs;
  size_t offset[H35K_FIX_KINDS + 1u];
  uint32_t size[H35K_FIX_KINDS + 1u];
  uint32_t count[H35K_FIX_KINDS + 1u];
} h35k_fixture;

/* Reads and validates a whole file: magic, rate, every section's kind, size and
 * count, and that the records end exactly at the end of the file. 0 on success,
 * -1 with a message on stderr. */
int h35k_fixture_load(h35k_fixture *fixture, const char *path);
void h35k_fixture_free(h35k_fixture *fixture);

const void *h35k_fixture_records(const h35k_fixture *fixture, unsigned kind, uint32_t *count,
                                 uint32_t *size);

/* Accumulates records in memory and writes them to <path>.tmp at the end, so a
 * failed run leaves the previous file alone. */
typedef struct {
  char *path;
  unsigned char *data[H35K_FIX_KINDS + 1u];
  size_t used[H35K_FIX_KINDS + 1u];
  size_t cap[H35K_FIX_KINDS + 1u];
  uint32_t size[H35K_FIX_KINDS + 1u];
  uint32_t count[H35K_FIX_KINDS + 1u];
} h35k_fixture_writer;

int h35k_fixture_writer_open(h35k_fixture_writer *writer, const char *path);
int h35k_fixture_writer_add(h35k_fixture_writer *writer, unsigned kind, uint32_t size,
                            const void *record);
int h35k_fixture_writer_close(h35k_fixture_writer *writer);
void h35k_fixture_writer_abort(h35k_fixture_writer *writer);

/* Record codecs. */
void h35k_fixture_put_i32(unsigned char *record, uint32_t words, const int32_t *values);
void h35k_fixture_get_i32(const void *record, uint32_t words, int32_t *values);
void h35k_fixture_put_i16(unsigned char *record, uint32_t words, const int16_t *values);
void h35k_fixture_get_i16(const void *record, uint32_t words, int16_t *values);
void h35k_fixture_put_setup(unsigned char *record, uint32_t knobs, const int32_t *values,
                            uint32_t words, const int16_t *setup_words);
void h35k_fixture_get_setup(const void *record, uint32_t knobs, int32_t *values, uint32_t words,
                            int16_t *setup_words);
void h35k_fixture_put_segment(unsigned char *record, uint32_t knobs, const int32_t *values,
                              uint32_t frames);
void h35k_fixture_get_segment(const void *record, uint32_t knobs, int32_t *values,
                              uint32_t *frames);
void h35k_fixture_put_knob(unsigned char *record, const h35k_fixture_knob *knob);
void h35k_fixture_get_knob(const void *record, h35k_fixture_knob *knob);
void h35k_fixture_put_output(unsigned char *record, int16_t left, int16_t right);
void h35k_fixture_get_output(const void *record, int16_t *left, int16_t *right);
/* Codes are 0..255: wet and dry of the left channel, then of the right. */
void h35k_fixture_put_da_mix(unsigned char *record, const int16_t wet[2], const int16_t dry[2]);
void h35k_fixture_get_da_mix(const void *record, int16_t wet[2], int16_t dry[2]);
void h35k_fixture_put_da_timing(unsigned char *record, unsigned channel, uint32_t conversion,
                                uint32_t step);
void h35k_fixture_get_da_timing(const void *record, unsigned *channel, uint32_t *conversion,
                                uint32_t *step);

#endif /* H35K_FIXTURE_H */
