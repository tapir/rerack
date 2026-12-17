/* The firmware's own lookup data, word for word as the initializers hold it,
 * gathered here so each setup reads its rows from one module instead of
 * including them where it uses them.
 */
#ifndef R4K_TABLES_H
#define R4K_TABLES_H

#include <stdbool.h>
#include <stdint.h>

enum { R4K_TABLES_VSS4_DESCRIPTOR_GROUPS = 13, R4K_TABLES_VSS4_TAPS_PER_ARRAY = 60 };

/* The rows every VSS3 voice and curve table holds. */
enum { R4K_TABLES_VSS3_VOICES = 59, R4K_TABLES_VSS3_CURVES = 64 };

/* One staged DSP word: the space (0 = X, 1 = Y, 2 = P), the address and a
 * 24-bit value, in the order the VSS3 load writes them. */
typedef struct {
  uint8_t space;
  uint16_t address;
  uint32_t word;
} r4k_tables_vss3_word;

/* The X and Y words the VSS3 load stages for every preset, then the coefficient
 * block of each rate family: 44.1/48 kHz and 88.2/96 kHz. */
extern const r4k_tables_vss3_word r4k_tables_vss3_fixed_words[29];
extern const r4k_tables_vss3_word r4k_tables_vss3_rate48_words[222];
extern const r4k_tables_vss3_word r4k_tables_vss3_rate44_words[302];

/* The 256-word sine the load stages to Y:0x500 onward. */
extern const uint32_t r4k_tables_vss3_sine[256];

/* 0x3752e's early reflection geometry: a row per geometry lookup entry, and the
 * 68 words one row's delay vectors span. The two rate families differ. */
extern const uint16_t r4k_tables_vss3_geom48[21][68];
extern const uint16_t r4k_tables_vss3_geom44[21][68];

/* 0x3432c's decay matrix extra words, 14 per geometry row. */
extern const int32_t r4k_tables_vss3_matrix_extra48[21][14];
extern const int32_t r4k_tables_vss3_matrix_extra44[21][14];

/* The voice's own program bits, per voice: which of the 49 stages swap X and Y,
 * which save the accumulator and which of two saves each takes. */
extern const uint64_t r4k_tables_vss3_program_swap[R4K_TABLES_VSS3_VOICES];
extern const uint64_t r4k_tables_vss3_program_clr[R4K_TABLES_VSS3_VOICES];
extern const uint64_t r4k_tables_vss3_program_clrb[R4K_TABLES_VSS3_VOICES];

/* 0x330cc's coefficients per voice (58 by 56) and 0x32b08's per early curve
 * (64 by 56). */
extern const uint16_t r4k_tables_vss3_voice_coeff[R4K_TABLES_VSS3_VOICES][56];
extern const int32_t r4k_tables_vss3_curve_coeff[R4K_TABLES_VSS3_CURVES][56];

/* 0x352ea's level rows: the lookup from the geometry index to a voice, the two
 * 14-word rows a voice's 14 taps take, the row's scale in percent and the six
 * width taps per entry. */
extern const uint16_t r4k_tables_vss3_level_lookup[1088];
extern const float r4k_tables_vss3_level_a1[R4K_TABLES_VSS3_CURVES][14];
extern const float r4k_tables_vss3_level_a2[R4K_TABLES_VSS3_CURVES][14];
extern const int16_t r4k_tables_vss3_level_scale[21];
extern const float r4k_tables_vss3_level_taps[R4K_TABLES_VSS3_CURVES][6];

/* 0x359b0's schedule rows: the reflection lengths and addresses by geometry row
 * and voice, their ramps, periods and bends, the alternate rows a second
 * position takes, and the lookup from the preset's two fields to a geometry
 * row. */
extern const uint32_t r4k_tables_vss3_sched_geom48[21][14];
extern const uint32_t r4k_tables_vss3_sched_geom44[21][14];
extern const uint32_t r4k_tables_vss3_sched_38[16][16];
extern const uint32_t r4k_tables_vss3_sched_38b[16][16];
extern const uint32_t r4k_tables_vss3_sched_70[16][16];
extern const uint32_t r4k_tables_vss3_sched_70b[16][16];
extern const uint32_t r4k_tables_vss3_sched_a8[16][16];
extern const uint32_t r4k_tables_vss3_sched_a8b[16][16];
extern const float r4k_tables_vss3_sched_f0[16][16];
extern const float r4k_tables_vss3_sched_f0b[16][16];
extern const uint16_t r4k_tables_vss3_sched_lookup[512];

/* 0x35f0e's 9-word post filter row per early curve. */
extern const float r4k_tables_vss3_post_table[R4K_TABLES_VSS3_CURVES][9];

/* 0x33a9c's four pan angles per early curve, in degrees. */
extern const int16_t r4k_tables_vss3_pan_taps[R4K_TABLES_VSS3_CURVES][4];

/* The dispersion filters' four raw words per voice, and the input shelf's
 * cutoff per voice. */
extern const float r4k_tables_vss3_dispersion_rows[59][4][4];
extern const float r4k_tables_vss3_input_freq[59];

/* The early type, early position and early size codes to a voice or geometry
 * row: 1024 entries from the first two fields, 512 for the third field of a
 * voice beyond the first group, and 320 rows of the size code. */
extern const uint16_t r4k_tables_vss3_voice_lookup[1024];
extern const uint16_t r4k_tables_vss3_voice_second[512];
extern const uint16_t r4k_tables_vss3_geom_lookup[320];

/* One VSS4 tap descriptor: the delay offset in samples at 44.1 kHz, its level
 * and the bank and segment the program reads it in. */
typedef struct {
  uint16_t offset;
  int16_t level;
  uint8_t flags;
} r4k_tables_vss4_tap_slot;

/* One source position's descriptors: the three segment lengths its offsets
 * subtract and the slots the preset's tap order picks. */
typedef struct {
  uint16_t first_lengths[3];
  uint8_t count;
  r4k_tables_vss4_tap_slot slots[R4K_TABLES_VSS4_TAPS_PER_ARRAY];
} r4k_tables_vss4_tap_geometry;

/* The seven line lengths and the sign mask of one tank type. */
typedef struct {
  uint16_t length[7];
  uint8_t signs;
} r4k_tables_vss4_decay_geometry;

/* One (location, reflection type) profile: each side's pan angles, the period
 * and depth of its seven lines, and whether it runs at all. */
typedef struct {
  uint16_t degrees[7];
  uint8_t period[7];
  uint8_t depth[7];
  bool enabled;
} r4k_tables_vss4_reflect_profile;

/* The decay design's rows: each location and size give both channels' tank
 * type and decay-time scale, and each location caps the decay in seconds. */
extern const uint8_t r4k_tables_vss4_room_decay[11][16][4];
extern const int r4k_tables_vss4_max_decay[11];

/* The tank types wider than the six short ones, by tank type. */
extern const uint8_t r4k_tables_vss4_decay_curve[20];

/* The four banks (44.1 and 48 kHz, single and dual) by the 20 tank types. */
extern const r4k_tables_vss4_decay_geometry r4k_tables_vss4_tank_geometry[4][20];

/* Each location's reflection type (0..9) to a profile. */
extern const uint8_t r4k_tables_vss4_room_profile[11][10];
extern const r4k_tables_vss4_reflect_profile r4k_tables_vss4_reflect_profiles[18][2];

/* The tap descriptors of each location and group. */
extern const r4k_tables_vss4_tap_geometry
    r4k_tables_vss4_geometry[11][R4K_TABLES_VSS4_DESCRIPTOR_GROUPS];

extern const uint8_t r4k_tables_ambiator_reflection_loss[9][12];
extern const float r4k_tables_ambiator_location_feet[9][12];
extern const uint16_t r4k_tables_ambiator_allpass_words[2][3][12];

extern const uint32_t r4k_tables_dvr2_impulse_48k_table[110];
extern const uint32_t r4k_tables_dvr2_impulse_44k_table[150];
extern const float r4k_tables_dvr2_hi_cut_curve[6][12];
extern const int r4k_tables_dvr2_legacy_decay[16];
extern const int r4k_tables_dvr2_legacy_hi_decay[4];

extern const uint32_t r4k_tables_nonlin2_stage_blocks[4][16];
extern const int32_t r4k_tables_nonlin2_diffusion[20][40];
extern const uint32_t r4k_tables_nonlin2_curve[256];
extern const int32_t r4k_tables_nonlin2_halfband_48[110];
extern const int32_t r4k_tables_nonlin2_halfband_44[150];
extern const uint16_t r4k_tables_nonlin2_curve_positions[20][256];
extern const uint32_t r4k_tables_nonlin2_curve_values[20][128];
extern const uint16_t r4k_tables_nonlin2_offset_q[20][40];
extern const uint16_t r4k_tables_nonlin2_offset_p[20][40];
extern const int32_t r4k_tables_nonlin2_level_gain[101];

extern const int16_t r4k_tables_reverb4_type_window[14][6];
extern const float r4k_tables_reverb4_level_coeff[14][10];
extern const float r4k_tables_reverb4_decay_fixed[14][8];
extern const float r4k_tables_reverb4_slot_defaults[14][10];
extern const uint16_t r4k_tables_reverb4_tap_words[14][54];
extern const float r4k_tables_reverb4_diffuse_a[14][9];
extern const float r4k_tables_reverb4_diffuse_b[14][9];
extern const uint16_t r4k_tables_reverb4_mod_address[40];
extern const int32_t r4k_tables_reverb4_mod_a_441[40];
extern const int32_t r4k_tables_reverb4_mod_a_480[40];
extern const int32_t r4k_tables_reverb4_mod_b[40];
extern const float r4k_tables_reverb4_level_curve[101];

extern const uint16_t r4k_tables_vss4ts_table_441_f0[8][33];
extern const uint16_t r4k_tables_vss4ts_table_480_f0[8][33];
extern const uint16_t r4k_tables_vss4ts_table_441_f1[8][33];
extern const uint16_t r4k_tables_vss4ts_table_480_f1[8][33];
extern const int32_t r4k_tables_vss4ts_init_words[110];

extern const int16_t r4k_tables_vss4_window[11][10];
extern const uint8_t r4k_tables_vss4_position[11][64];
extern const uint8_t r4k_tables_vss4_dry_pan[11][R4K_TABLES_VSS4_DESCRIPTOR_GROUPS];
extern const int8_t r4k_tables_vss4_dry_pan_db[8][2];
extern const uint8_t r4k_tables_vss4_descriptor[11][13][60];
extern const uint8_t r4k_tables_vss4_band[20][6];
extern const uint8_t r4k_tables_vss4_diffusion[10][15];
extern const uint8_t r4k_tables_vss4_record_block[2][20];
extern const uint8_t r4k_tables_vss4_room_record[11][16][2];
extern const uint8_t r4k_tables_vss4_record[6][48];
extern const uint8_t r4k_tables_vss4_head[11][16][20];
extern const uint8_t r4k_tables_vss4_tail[11][16][9];
extern const uint8_t r4k_tables_vss4_record_index[11][16];
extern const uint8_t r4k_tables_vss4_line_index[11][16][2];
extern const uint8_t r4k_tables_vss4_trim_byte[11][16][2];
extern const uint16_t r4k_tables_vss4_offset_441[11][16][2];

#endif /* R4K_TABLES_H */
