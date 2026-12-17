/* Fixture container: the firmware's answers plus the knob values that produced
 * them, so a file describes itself. Little-endian throughout.
 *
 *   16-byte header: "DP4FIX01", u32 rate in millihertz, u32 section count
 *   per section:    u32 kind, u32 record size, u32 record count, records
 *
 * Sections appear in ascending kind order, one of each kind at most. Every kind
 * but the setup, segment and output records has a fixed record size.
 *
 * The kinds are an enum so a new section takes the next value after
 * DP4_FIX_OUTPUT: the lookup-table fixture the native kernels will need adds
 * DP4_FIX_TABLE_INDEX and DP4_FIX_TABLE_WORDS there, and the reader below needs
 * no other change than their validation.
 */
#ifndef DP4_FIXTURE_H
#define DP4_FIXTURE_H

#include <stddef.h>
#include <stdint.h>

/* The rate the recorded test signal is generated at, 38,759.69 Hz, held in
 * millihertz so the header keeps the fraction; the signal itself uses the whole
 * hertz DP4_EFFECT_RATE (dp4_effect.h). It is not the device's sample rate
 * (DP4_DEVICE_RATE_MHZ): the recorded arithmetic does not depend on it, and
 * changing it changes every fixture's input. */
#define DP4_FIXTURE_RATE_MHZ 38759690u

#define DP4_FIXTURE_NAME 24u

enum dp4_fixture_kind {
  DP4_FIX_KNOBS = 1,
  DP4_FIX_SETUP = 2,
  DP4_FIX_SEGMENT = 3,
  DP4_FIX_OUTPUT = 4,
  DP4_FIX_KINDS = 4
};

#define DP4_FIX_KNOBS_SIZE 36u
#define DP4_FIX_OUTPUT_SIZE 4u

/* One knob as the firmware's parameter table prints it. */
typedef struct {
  char name[DP4_FIXTURE_NAME + 1u];
  int32_t min;
  int32_t max;
  int32_t def;
} dp4_fixture_knob;

typedef struct {
  unsigned char *data;
  size_t bytes;
  uint32_t knobs;
  size_t offset[DP4_FIX_KINDS + 1u];
  uint32_t size[DP4_FIX_KINDS + 1u];
  uint32_t count[DP4_FIX_KINDS + 1u];
} dp4_fixture;

/* Reads and validates a whole file: magic, device rate, every section's kind,
 * size and count, and that the records end exactly at the end of the file. 0 on
 * success, -1 with a message on stderr. */
int dp4_fixture_load(dp4_fixture *fixture, const char *path);
void dp4_fixture_free(dp4_fixture *fixture);

const void *dp4_fixture_records(const dp4_fixture *fixture, unsigned kind, uint32_t *count,
                                uint32_t *size);

/* Accumulates records in memory and writes them to <path>.tmp at the end, so a
 * failed run leaves the previous file alone. */
typedef struct {
  char *path;
  unsigned char *data[DP4_FIX_KINDS + 1u];
  size_t used[DP4_FIX_KINDS + 1u];
  size_t cap[DP4_FIX_KINDS + 1u];
  uint32_t size[DP4_FIX_KINDS + 1u];
  uint32_t count[DP4_FIX_KINDS + 1u];
} dp4_fixture_writer;

int dp4_fixture_writer_open(dp4_fixture_writer *writer, const char *path);
int dp4_fixture_writer_add(dp4_fixture_writer *writer, unsigned kind, uint32_t size,
                           const void *record);
int dp4_fixture_writer_close(dp4_fixture_writer *writer);
void dp4_fixture_writer_abort(dp4_fixture_writer *writer);

/* Record codecs. Setup words are signed 24-bit GPR values in four bytes; an
 * output record holds two Q15 samples in two bytes each. */
void dp4_fixture_put_i32(unsigned char *record, uint32_t words, const int32_t *values);
void dp4_fixture_get_i32(const void *record, uint32_t words, int32_t *values);
void dp4_fixture_put_segment(unsigned char *record, uint32_t knobs, const int32_t *values,
                             uint32_t frames);
void dp4_fixture_get_segment(const void *record, uint32_t knobs, int32_t *values, uint32_t *frames);
void dp4_fixture_put_knob(unsigned char *record, const dp4_fixture_knob *knob);
void dp4_fixture_get_knob(const void *record, dp4_fixture_knob *knob);
void dp4_fixture_put_output(unsigned char *record, int32_t left, int32_t right);
void dp4_fixture_get_output(const void *record, int32_t *left, int32_t *right);

#endif /* DP4_FIXTURE_H */
