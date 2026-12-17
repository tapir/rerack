/* mod factory|one's knobs to its config: the page conversions and the DSP
 * words they send, in the firmware's knob order.
 */
#ifndef H35K_MODFACTORY1_SETUP_H
#define H35K_MODFACTORY1_SETUP_H

#include "h35k_modfactory1.h"
#include "h35k_tempo.h"

/* Patch sources, for the 28 patch knobs: 0 zero, 1 left in, 2 right in, 3..6
 * Mix 1..4, 7..8 AM 1..2, 9..10 Delay 1..2, 11..12 Filter 1..2, 13..14 ducker
 * 1..2, 15..16 envelope 1..2, 17..18 LFO 1..2, 19..20 Knob 1..2, 21 noise,
 * 22 full scale, 23 negative full scale, 24..25 Mod Scale 1..2. */
#define H35K_MODFACTORY1_SETUP_KNOBS(X)                                                            \
  X(left_out, left_out, "l out", 0, 25, 11)                                                        \
  X(right_out, right_out, "r out", 0, 25, 12)                                                      \
  X(mix_1a_in, mix_1a_in, "mix1a in", 0, 25, 1)                                                    \
  X(mix_1b_in, mix_1b_in, "mix1b in", 0, 25, 11)                                                   \
  X(mix_2a_in, mix_2a_in, "mix2a in", 0, 25, 2)                                                    \
  X(mix_2b_in, mix_2b_in, "mix2b in", 0, 25, 12)                                                   \
  X(mix_3a_in, mix_3a_in, "mix3a in", 0, 25, 7)                                                    \
  X(mix_3b_in, mix_3b_in, "mix3b in", 0, 25, 8)                                                    \
  X(mix_4a_in, mix_4a_in, "mix4a in", 0, 25, 7)                                                    \
  X(mix_4b_in, mix_4b_in, "mix4b in", 0, 25, 8)                                                    \
  X(am_1_in, am_1_in, "am1 in", 0, 25, 9)                                                          \
  X(am_1_mod, am_1_mod, "am1 mod", 0, 25, 13)                                                      \
  X(am_2_in, am_2_in, "am2 in", 0, 25, 10)                                                         \
  X(am_2_mod, am_2_mod, "am2 mod", 0, 25, 14)                                                      \
  X(delay_1_in, delay_1_in, "dly1 in", 0, 25, 1)                                                   \
  X(delay_1_mod_in, delay_1_mod_in, "dly1 mod", 0, 25, 17)                                         \
  X(delay_2_in, delay_2_in, "dly2 in", 0, 25, 2)                                                   \
  X(delay_2_mod_in, delay_2_mod_in, "dly2 mod", 0, 25, 18)                                         \
  X(filter_1_in, filter_1_in, "flt1 in", 0, 25, 7)                                                 \
  X(filter_1_mod_in, filter_1_mod_in, "flt1 mod", 0, 25, 15)                                       \
  X(filter_2_in, filter_2_in, "flt2 in", 0, 25, 8)                                                 \
  X(filter_2_mod_in, filter_2_mod_in, "flt2 mod", 0, 25, 16)                                       \
  X(env_1_in, env_1_in, "env1 in", 0, 25, 1)                                                       \
  X(env_2_in, env_2_in, "env2 in", 0, 25, 2)                                                       \
  X(lfo_1_in, lfo_1_in, "lfo1 in", 0, 25, 1)                                                       \
  X(lfo_2_in, lfo_2_in, "lfo2 in", 0, 25, 2)                                                       \
  X(mod_scale_1_in, mod_scale_1_in, "mscl1 in", 0, 25, 22)                                         \
  X(mod_scale_2_in, mod_scale_2_in, "mscl2 in", 0, 25, 22)                                         \
  X(knob_1, knob_1, "knob 1", 0, 1000, 0)                                                          \
  X(knob_2, knob_2, "knob 2", 0, 1000, 0)                                                          \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(bpm, bpm, "bpm", 30, 200, 100)                                                                 \
  X(cutoff_1, cutoff_1, "cutoff 1", 0, 7000, 2000)                                                 \
  X(cutoff_2, cutoff_2, "cutoff 2", 0, 7000, 2000)                                                 \
  X(q_1, q_1, "q1", 1, 1000, 1)                                                                    \
  X(q_2, q_2, "q2", 1, 1000, 1)                                                                    \
  X(type_1, type_1, "type 1", 0, 2, 0)                                                             \
  X(type_2, type_2, "type 2", 0, 2, 0)                                                             \
  X(mod_amount_1, mod_amount_1, "modamt 1", -7000, 7000, 2000)                                     \
  X(mod_amount_2, mod_amount_2, "modamt 2", -7000, 7000, 2000)                                     \
  X(delay_1, delay_1, "delay 1", 0, 32000, 0)                                                      \
  X(delay_2, delay_2, "delay 2", 0, 32000, 0)                                                      \
  X(delay_1_bpm, delay_1_bpm, "dly1 bpm", 0, 96, 12)                                               \
  X(delay_2_bpm, delay_2_bpm, "dly2 bpm", 0, 96, 24)                                               \
  X(delay_1_feedback, delay_1_feedback, "delay1fb", -100, 100, 60)                                 \
  X(delay_2_feedback, delay_2_feedback, "delay2fb", -100, 100, 60)                                 \
  X(loop_1, loop_1, "loop 1", 0, 1, 0)                                                             \
  X(loop_2, loop_2, "loop 2", 0, 1, 0)                                                             \
  X(delay_1_mod, delay_1_mod, "delay1 m", -5000, 5000, 20)                                         \
  X(delay_2_mod, delay_2_mod, "delay2 m", -5000, 5000, -20)                                        \
  X(lfo_1_freq, lfo_1_freq, "lfo1 frq", 0, 30000, 6)                                               \
  X(lfo_2_freq, lfo_2_freq, "lfo2 frq", 0, 30000, 8)                                               \
  X(lfo_1_bpm, lfo_1_bpm, "lfo1 bpm", 0, 96, 0)                                                    \
  X(lfo_2_bpm, lfo_2_bpm, "lfo2 bpm", 0, 96, 0)                                                    \
  X(lfo_1_wave, lfo_1_wave, "lfo1wave", 0, 12, 0)                                                  \
  X(lfo_2_wave, lfo_2_wave, "lfo2wave", 0, 12, 0)                                                  \
  X(lfo_1_threshold, lfo_1_threshold, "thresh 1", -40, 0, -30)                                     \
  X(lfo_2_threshold, lfo_2_threshold, "thresh 2", -40, 0, -30)                                     \
  X(lfo_1_mod, lfo_1_mod, "lfo1 mod", 0, 30000, 0)                                                 \
  X(lfo_2_mod, lfo_2_mod, "lfo2 mod", 0, 30000, 0)                                                 \
  X(env_1_attack, env_1_attack, "env1 att", 0, 10000, 10)                                          \
  X(env_2_attack, env_2_attack, "env2 att", 0, 10000, 10)                                          \
  X(env_1_decay, env_1_decay, "env1 dec", 0, 10000, 1000)                                          \
  X(env_2_decay, env_2_decay, "env2 dec", 0, 10000, 1000)                                          \
  X(env_1_threshold, env_1_threshold, "envthr 1", -40, 0, -20)                                     \
  X(env_2_threshold, env_2_threshold, "envthr 2", -40, 0, -20)                                     \
  X(env_1_ratio, env_1_ratio, "ratio 1", 10, 1000, 20)                                             \
  X(env_2_ratio, env_2_ratio, "ratio 2", 10, 1000, 20)                                             \
  X(am_1_amount, am_1_amount, "am1 amt", -200, 200, 100)                                           \
  X(am_2_amount, am_2_amount, "am2 amt", -200, 200, 100)                                           \
  X(am_1_offset, am_1_offset, "am1 ofs", -200, 200, 0)                                             \
  X(am_2_offset, am_2_offset, "am2 ofs", -200, 200, 0)                                             \
  X(mix_1a, mix_1a, "mix1 a", -100, 100, 0)                                                        \
  X(mix_1b, mix_1b, "mix1 b", -100, 100, 0)                                                        \
  X(mix_2a, mix_2a, "mix2 a", -100, 100, 0)                                                        \
  X(mix_2b, mix_2b, "mix2 b", -100, 100, 0)                                                        \
  X(mix_3a, mix_3a, "mix3 a", -100, 100, 0)                                                        \
  X(mix_3b, mix_3b, "mix3 b", -100, 100, 0)                                                        \
  X(mix_4a, mix_4a, "mix4 a", -100, 100, 0)                                                        \
  X(mix_4b, mix_4b, "mix4 b", -100, 100, 0)                                                        \
  X(mod_scale_1, mod_scale_1, "mscale 1", -1000, 1000, 0)                                          \
  X(mod_scale_2, mod_scale_2, "mscale 2", -1000, 1000, 0)

typedef struct {
  int left_out;         /* 0..25: a patch source */
  int right_out;        /* 0..25 */
  int mix_1a_in;        /* 0..25 */
  int mix_1b_in;        /* 0..25 */
  int mix_2a_in;        /* 0..25 */
  int mix_2b_in;        /* 0..25 */
  int mix_3a_in;        /* 0..25 */
  int mix_3b_in;        /* 0..25 */
  int mix_4a_in;        /* 0..25 */
  int mix_4b_in;        /* 0..25 */
  int am_1_in;          /* 0..25 */
  int am_1_mod;         /* 0..25 */
  int am_2_in;          /* 0..25 */
  int am_2_mod;         /* 0..25 */
  int delay_1_in;       /* 0..25 */
  int delay_1_mod_in;   /* 0..25 */
  int delay_2_in;       /* 0..25 */
  int delay_2_mod_in;   /* 0..25 */
  int filter_1_in;      /* 0..25 */
  int filter_1_mod_in;  /* 0..25 */
  int filter_2_in;      /* 0..25 */
  int filter_2_mod_in;  /* 0..25 */
  int env_1_in;         /* 0..25 */
  int env_2_in;         /* 0..25 */
  int lfo_1_in;         /* 0..25 */
  int lfo_2_in;         /* 0..25 */
  int mod_scale_1_in;   /* 0..25 */
  int mod_scale_2_in;   /* 0..25 */
  int knob_1;           /* 0..1000: tenths of a percent */
  int knob_2;           /* 0..1000 */
  int mix;              /* 0..100 %: dry to wet */
  int bpm;              /* 30..200 beats per minute */
  double beat_ms;       /* ms per beat: positive and finite follows the note, else the BPM knob */
  int cutoff_1;         /* 0..7000 Hz */
  int cutoff_2;         /* 0..7000 Hz */
  int q_1;              /* 1..1000: thousandths */
  int q_2;              /* 1..1000 */
  int type_1;           /* 0..2: lowpass, bandpass, highpass */
  int type_2;           /* 0..2 */
  int mod_amount_1;     /* -7000..7000 Hz at full-scale modulation */
  int mod_amount_2;     /* -7000..7000 Hz */
  int delay_1;          /* 0..32000 ms, held to 700 with the BPM delay */
  int delay_2;          /* 0..32000 ms */
  int delay_1_bpm;      /* 0..96: added 24ths of a beat at the BPM, 0 none */
  int delay_2_bpm;      /* 0..96 */
  int delay_1_feedback; /* -100..100 % */
  int delay_2_feedback; /* -100..100 % */
  int loop_1;           /* 0..1: freeze delay 1 */
  int loop_2;           /* 0..1 */
  int delay_1_mod;      /* -5000..5000: tenths of a ms at full-scale modulation */
  int delay_2_mod;      /* -5000..5000 */
  int lfo_1_freq;       /* 0..30000: hundredths of a Hz */
  int lfo_2_freq;       /* 0..30000 */
  int lfo_1_bpm;        /* 0..96: one cycle per that many 24ths of a beat added, 0 none */
  int lfo_2_bpm;        /* 0..96 */
  int lfo_1_wave;       /* 0..12: waveform and trigger mode */
  int lfo_2_wave;       /* 0..12 */
  int lfo_1_threshold;  /* -40..0 dB: the trigger level */
  int lfo_2_threshold;  /* -40..0 dB */
  int lfo_1_mod;        /* 0..30000: rate modulation depth */
  int lfo_2_mod;        /* 0..30000 */
  int env_1_attack;     /* 0..10000 ms */
  int env_2_attack;     /* 0..10000 ms */
  int env_1_decay;      /* 0..10000 ms */
  int env_2_decay;      /* 0..10000 ms */
  int env_1_threshold;  /* -40..0 dB: the ducker's threshold */
  int env_2_threshold;  /* -40..0 dB */
  int env_1_ratio;      /* 10..1000: tenths, the ducker's ratio */
  int env_2_ratio;      /* 10..1000 */
  int am_1_amount;      /* -200..200 % */
  int am_2_amount;      /* -200..200 % */
  int am_1_offset;      /* -200..200 % */
  int am_2_offset;      /* -200..200 % */
  int mix_1a;           /* -100..100 % */
  int mix_1b;           /* -100..100 % */
  int mix_2a;           /* -100..100 % */
  int mix_2b;           /* -100..100 % */
  int mix_3a;           /* -100..100 % */
  int mix_3b;           /* -100..100 % */
  int mix_4a;           /* -100..100 % */
  int mix_4b;           /* -100..100 % */
  int mod_scale_1;      /* -1000..1000: tenths of a percent */
  int mod_scale_2;      /* -1000..1000 */
} h35k_modfactory1_setup_raw;

int h35k_modfactory1_setup_config(const h35k_modfactory1_setup_raw *raw,
                                  h35k_modfactory1_config *config);

/* The tempo-driven quantities in report order, for h35k_modfactory1_tempo: delay 1,
 * delay 2 in ms, then LFO 1 and LFO 2 in Hz. */
#define H35K_MODFACTORY1_TEMPO_RESULTS 4

/* One result per tempo-driven quantity, in the order above: the delay or rate the
 * setup's words really run and whether a limit held it, NaN while its BPM index is 0.
 * Returns the number of entries written, 0 for a NULL pointer. */
int h35k_modfactory1_tempo(const h35k_modfactory1_setup_raw *raw,
                           h35k_tempo_result out[H35K_MODFACTORY1_TEMPO_RESULTS]);

#endif /* H35K_MODFACTORY1_SETUP_H */
