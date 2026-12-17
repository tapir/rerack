#include "h35k_modfactory_design.h"

#include "h35k_base.h"
#include "h35k_fixed_math.h"
#include "h35k_tempo.h"

#include <math.h>
#include <stddef.h>

/* $2F9D: envelope times, four runs of 10, 9, 9 and 10 words. */
static const int16_t k_env_time[38] = {
    0x7FFF, 0x4DB8, 0x2A5E, 0x1D16, 0x1624, 0x11DF, 0x0EFB, 0x0CE5, 0x0B52, 0x0A16,
    0x0919, 0x0497, 0x0312, 0x024E, 0x01D9, 0x018A, 0x0152, 0x0128, 0x0107, 0x00ED,
    0x0076, 0x004F, 0x003B, 0x002F, 0x0028, 0x0022, 0x001E, 0x001A, 0x0018, 0x000C,
    0x0008, 0x0006, 0x0005, 0x0004, 0x0003, 0x0003, 0x0003, 0x0002,
};

/* $2B0C: LFO trigger levels for -40..0 dB. */
static const int16_t k_lfo_threshold[41] = {
    0x0170, 0x019D, 0x01CF, 0x0207, 0x0247, 0x028E, 0x02DE, 0x0337, 0x039B, 0x040C, 0x048B,
    0x0518, 0x05B8, 0x066A, 0x0733, 0x0813, 0x0910, 0x0A2B, 0x0B68, 0x0CCD, 0x0E5D, 0x101D,
    0x1214, 0x1449, 0x16C3, 0x198A, 0x1CA8, 0x2027, 0x2413, 0x287A, 0x2D6A, 0x32F5, 0x392C,
    0x4026, 0x47FA, 0x50C3, 0x5A9D, 0x65AC, 0x7214, 0x7FFF, 0x7FFF,
};

void h35k_modfactory_design_patch_amounts(h35k_modfactory_core_config *core,
                                          const int mix_amount[8], const int am_amount[2],
                                          const int am_offset[2], const int mod_scale[2]) {
  for (unsigned i = 0; i < 8u; i++) {
    core->mix_amount[i] = h35k_percent_q15((int16_t)h35k_clamp(mix_amount[i], -100, 100));
  }
  for (unsigned k = 0; k < 2u; k++) {
    core->am_amount[k] = h35k_q15_mul_frac((int16_t)h35k_clamp(am_amount[k], -200, 200), 163);
    core->am_offset[k] = h35k_q15_mul_frac((int16_t)h35k_clamp(am_offset[k], -200, 200), 163);
    core->mod_scale[k] = h35k_scale_q15((int16_t)h35k_clamp(mod_scale[k], -1000, 1000));
  }
}

/* A delay word's step and the LFO's own rate scale. */
enum {
  DELAY_STEP_SAMPLES = 32,
  /* The LFO adds sixteen times its word to a 2^21-unit cycle every four frames, so a
   * word of one runs H35K_DEVICE_RATE / LFO_RATE_UNITS Hz. */
  LFO_RATE_UNITS = 524288
};

/* A value's place in a table split into runs of ones, tens, hundreds and
 * thousands. */
unsigned h35k_modfactory_design_decade_index(int value, unsigned thousands) {
  const int i = value < 10     ? value
                : value < 100  ? 10 + value / 10 - 1
                : value < 1000 ? 19 + value / 100 - 1
                               : 28 + h35k_clamp(value / 1000 - 1, 0, (int)thousands - 1);
  return (unsigned)i;
}

/* $17DA: the ms a BPM index adds to a delay. */
int h35k_modfactory_design_bpm_ms(int bpm_index, int bpm) {
  return 2500 * h35k_clamp(bpm_index, 0, 96) / bpm;
}

/* The ms a knob and its BPM index ask for: the exact note in the exact path, else the
 * firmware's integer step. */
static double note_ms(int ms, int bpm_index, int bpm, double beat_ms) {
  const int index = h35k_clamp(bpm_index, 0, 96);
  const int knob = h35k_clamp(ms, 0, 32000);
  if (index != 0 && h35k_tempo_exact(beat_ms)) {
    return (double)knob + (double)index * beat_ms / 24.0;
  }
  return (double)knob + (double)h35k_modfactory_design_bpm_ms(index, bpm);
}

/* The nearest whole number to a non-negative value; the library links no math library. */
static int round_count(double value) { return (int)(value + 0.5); }

/* Milliseconds at the device's rate. */
static double samples_ms(double samples) { return samples * 1000.0 / (double)H35K_DEVICE_RATE; }

/* The length a word reads, and whether a note past the limit word was held at it. */
static h35k_tempo_result tempo_result(double note, int16_t word, int16_t limit_word, int step,
                                      int offset) {
  const h35k_tempo_result result = {
      samples_ms((double)step * (double)word + (double)offset),
      word == limit_word && note > samples_ms((double)step * (double)limit_word + (double)offset)};
  return result;
}

/* The largest word the firmware scales a limit to: its sum path's own result at that
 * limit. */
static int16_t delay_limit_word(int max_ms) {
  const int16_t v = (int16_t)max_ms;
  return h35k_add_i16(v, h35k_q15_mul(v, 0x3000));
}

/* The nearest word to a length, clamped to the firmware's range. */
static int16_t delay_note_word(double ms, int16_t limit_word, int offset) {
  const double steps =
      (ms * (double)H35K_DEVICE_RATE / 1000.0 - (double)offset) / (double)DELAY_STEP_SAMPLES;
  if (!(steps > 0.0)) {
    return 0;
  }
  return steps >= (double)limit_word ? limit_word : (int16_t)round_count(steps);
}

/* $1E1D: ms to the delay word, 44 samples a ms in 32-sample steps. In the exact path
 * the word is the nearest step to the note, `offset` frames past a multiple of 32. */
int16_t h35k_modfactory_design_delay_word(int ms, int bpm_index, int bpm, double beat_ms,
                                          int max_ms, int offset, h35k_tempo_result *result) {
  const int index = h35k_clamp(bpm_index, 0, 96);
  const int16_t limit_word = delay_limit_word(max_ms);
  const double note = note_ms(ms, index, bpm, beat_ms);
  int16_t word;
  if (index != 0 && h35k_tempo_exact(beat_ms)) {
    word = delay_note_word(note, limit_word, offset);
  } else {
    const uint16_t sum = (uint16_t)((uint16_t)h35k_clamp(ms, 0, 32000) +
                                    (uint16_t)h35k_modfactory_design_bpm_ms(index, bpm));
    const int16_t v = (int16_t)h35k_clamp((int)(int16_t)sum, 0, max_ms);
    word = h35k_add_i16(v, h35k_q15_mul(v, 0x3000));
  }
  if (result != NULL) {
    *result = index == 0 ? (h35k_tempo_result){(double)NAN, 0}
                         : tempo_result(note, word, limit_word, DELAY_STEP_SAMPLES, offset);
  }
  return word;
}

/* The detuner's read distance for either path, held at `max_ms`, in samples; the
 * splices keep it from one sample. */
int16_t h35k_modfactory_design_detune_samples(int ms, int bpm_index, int bpm, double beat_ms,
                                              int max_ms, h35k_tempo_result *result) {
  const int index = h35k_clamp(bpm_index, 0, 96);
  const int16_t limit = h35k_ms_to_samples((int16_t)max_ms);
  const double note = note_ms(ms, index, bpm, beat_ms);
  int16_t samples;
  if (index != 0 && h35k_tempo_exact(beat_ms)) {
    const double held = note > (double)max_ms ? (double)max_ms : note;
    const int nearest = round_count(held * (double)H35K_DEVICE_RATE / 1000.0);
    samples = (int16_t)(nearest < 1 ? 1 : nearest > limit ? limit : nearest);
  } else {
    const int detune_ms =
        h35k_clamp((int)h35k_add_i16((int16_t)h35k_clamp(ms, 0, max_ms),
                                     (int16_t)h35k_modfactory_design_bpm_ms(index, bpm)),
                   0, max_ms);
    samples = h35k_ms_to_samples((int16_t)(detune_ms == 0 ? 1 : detune_ms));
  }
  if (result != NULL) {
    *result =
        index == 0 ? (h35k_tempo_result){(double)NAN, 0} : tempo_result(note, samples, limit, 1, 0);
  }
  return samples;
}

/* $23B6: a downward modulation that could reach behind the write pointer is
 * held to one sample short of it. */
int16_t h35k_modfactory_design_delay_depth(int mod, int16_t delay) {
  int16_t word = h35k_tenth_ms_to_samples((int16_t)h35k_clamp(mod, -5000, 5000));
  if (word < 0) {
    const uint16_t edge = (uint16_t)((uint16_t)delay << 5);
    if ((int16_t)(uint16_t)((uint16_t)word + edge) <= 0) {
      word = (int16_t)(uint16_t)(0u - edge + 1u);
    }
  }
  return word;
}

/* The nearest rate word to a frequency, clamped to the firmware's range. */
static int16_t lfo_note_word(double hz, int16_t limit_word) {
  const double words = hz * (double)LFO_RATE_UNITS / (double)H35K_DEVICE_RATE;
  if (!(words > 0.0)) {
    return 0;
  }
  return words >= (double)limit_word ? limit_word : (int16_t)round_count(words);
}

/* The rate in hundredths of a Hz; a BPM index adds 40 * BPM / index. In the exact path
 * a BPM index stands for one cycle per that many 24ths of a beat. */
int16_t h35k_modfactory_design_lfo_rate(int freq, int bpm_index, int bpm, double beat_ms,
                                        h35k_tempo_result *result) {
  const int index = h35k_clamp(bpm_index, 0, 96);
  const int hundredths = h35k_clamp(freq, 0, 30000);
  const int16_t limit_word = h35k_modfactory_design_lfo_mod(30000);
  double hz = (double)hundredths / 100.0;
  int16_t word;
  if (index != 0 && h35k_tempo_exact(beat_ms)) {
    hz += 24000.0 / ((double)index * beat_ms);
    word = lfo_note_word(hz, limit_word);
  } else {
    const int added = index == 0 ? 0 : bpm * 40 / index;
    const uint16_t sum = (uint16_t)((uint16_t)hundredths + (uint16_t)added);
    hz += (double)added / 100.0;
    word = h35k_modfactory_design_lfo_mod((int)(int16_t)sum);
  }
  if (result != NULL) {
    const double limit = (double)limit_word * (double)H35K_DEVICE_RATE / (double)LFO_RATE_UNITS;
    *result =
        index == 0
            ? (h35k_tempo_result){(double)NAN, 0}
            : (h35k_tempo_result){(double)word * (double)H35K_DEVICE_RATE / (double)LFO_RATE_UNITS,
                                  word == limit_word && hz > limit};
  }
  return word;
}

int16_t h35k_modfactory_design_lfo_mod(int mod) {
  return h35k_q15_mul((int16_t)h35k_clamp(mod, 0, 30000), 3896);
}

/* $2B0C: the trigger level for -40..0 dB. */
int16_t h35k_modfactory_design_lfo_threshold(int db) {
  return k_lfo_threshold[h35k_clamp(db, -40, 0) + 40];
}

/* $27E2: the waveform's table offset and its trigger mode. */
void h35k_modfactory_design_lfo_wave(int wave, int16_t *offset, int16_t *mode) {
  const int v = h35k_clamp(wave, 0, 12);
  *offset = (int16_t)(v <= 5 ? 65 * v : v == 6 ? 0 : v <= 10 ? 65 * (v - 5) : v == 11 ? 130 : 260);
  *mode = (int16_t)(v <= 5 ? 0 : v <= 10 ? 1 : 2);
}

int16_t h35k_modfactory_design_env_time(int ms) {
  return k_env_time[h35k_modfactory_design_decade_index(h35k_clamp(ms, 0, 10000), 10u)];
}

int16_t h35k_modfactory_design_env_threshold(int db) {
  return h35k_q15_mul_frac((int16_t)h35k_clamp(db, -40, 0), 341);
}

int16_t h35k_modfactory_design_env_ratio(int ratio) {
  return (int16_t)((32767 / h35k_clamp(ratio, 10, 1000)) * 10 - 32767);
}
