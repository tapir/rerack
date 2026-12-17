/* mod factory|two's knobs to its config: the page conversions and the DSP
 * words they send, in the firmware's knob order.
 */
#ifndef H35K_MODFACTORY2_SETUP_H
#define H35K_MODFACTORY2_SETUP_H

#include "h35k_modfactory2.h"
#include "h35k_tempo.h"

/* Patch sources, for the 28 patch knobs: 0 zero, 1 left in, 2 right in, 3..6
 * Mix 1..4, 7..8 AM 1..2, 9..10 Delay 1..2, 11..12 Detune 1..2, 13 ducker,
 * 14 envelope, 15 LFO, 16 Mod Knob, 17 noise, 18 full scale, 19 negative full
 * scale, 20..21 Mod Scale 1..2. */
#define H35K_MODFACTORY2_SETUP_KNOBS(X)                                                            \
  X(left_out, left_out, "l out", 0, 21, 3)                                                         \
  X(right_out, right_out, "r out", 0, 21, 4)                                                       \
  X(mix_1a_in, mix_1a_in, "mix1a in", 0, 21, 11)                                                   \
  X(mix_1b_in, mix_1b_in, "mix1b in", 0, 21, 7)                                                    \
  X(mix_2a_in, mix_2a_in, "mix2a in", 0, 21, 12)                                                   \
  X(mix_2b_in, mix_2b_in, "mix2b in", 0, 21, 8)                                                    \
  X(mix_3a_in, mix_3a_in, "mix3a in", 0, 21, 0)                                                    \
  X(mix_3b_in, mix_3b_in, "mix3b in", 0, 21, 0)                                                    \
  X(mix_4a_in, mix_4a_in, "mix4a in", 0, 21, 0)                                                    \
  X(mix_4b_in, mix_4b_in, "mix4b in", 0, 21, 0)                                                    \
  X(am_1_in, am_1_in, "am1 in", 0, 21, 9)                                                          \
  X(am_1_mod, am_1_mod, "am1 mod", 0, 21, 13)                                                      \
  X(am_2_in, am_2_in, "am2 in", 0, 21, 10)                                                         \
  X(am_2_mod, am_2_mod, "am2 mod", 0, 21, 13)                                                      \
  X(delay_1_in, delay_1_in, "dly1 in", 0, 21, 1)                                                   \
  X(delay_1_mod_in, delay_1_mod_in, "dly1 mod", 0, 21, 15)                                         \
  X(delay_1_cut_in, delay_1_cut_in, "dly1 cut", 0, 21, 14)                                         \
  X(delay_2_in, delay_2_in, "dly2 in", 0, 21, 2)                                                   \
  X(delay_2_mod_in, delay_2_mod_in, "dly2 mod", 0, 21, 15)                                         \
  X(delay_2_cut_in, delay_2_cut_in, "dly2 cut", 0, 21, 14)                                         \
  X(detune_1_in, detune_1_in, "dtn1 in", 0, 21, 1)                                                 \
  X(detune_1_mod_in, detune_1_mod_in, "dtn1 mod", 0, 21, 15)                                       \
  X(detune_2_in, detune_2_in, "dtn2 in", 0, 21, 2)                                                 \
  X(detune_2_mod_in, detune_2_mod_in, "dtn2 mod", 0, 21, 15)                                       \
  X(env_in, env_in, "env in", 0, 21, 1)                                                            \
  X(lfo_in, lfo_in, "lfo in", 0, 21, 1)                                                            \
  X(mod_scale_1_in, mod_scale_1_in, "msc1 in", 0, 21, 18)                                          \
  X(mod_scale_2_in, mod_scale_2_in, "msc2 in", 0, 21, 18)                                          \
  X(mod_knob, mod_knob, "mod knob", 0, 1000, 0)                                                    \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(bpm, bpm, "bpm", 30, 200, 100)                                                                 \
  X(detune_1, detune_1, "detune 1", -100, 100, -10)                                                \
  X(detune_2, detune_2, "detune 2", -100, 100, 10)                                                 \
  X(detune_1_delay, detune_1_delay, "dtn1 dly", 0, 175, 25)                                        \
  X(detune_2_delay, detune_2_delay, "dtn2 dly", 0, 175, 25)                                        \
  X(detune_1_bpm, detune_1_bpm, "dtn1 bpm", 0, 96, 0)                                              \
  X(detune_2_bpm, detune_2_bpm, "dtn2 bpm", 0, 96, 0)                                              \
  X(mod_amount_1, mod_amount_1, "modamt 1", -1200, 1200, 0)                                        \
  X(mod_amount_2, mod_amount_2, "modamt 2", -1200, 1200, 0)                                        \
  X(fade_length_1, fade_length_1, "fade 1", 1, 1000, 1000)                                         \
  X(fade_length_2, fade_length_2, "fade 2", 1, 1000, 1000)                                         \
  X(splice_1, splice_1, "splice 1", 1, 700, 25)                                                    \
  X(splice_2, splice_2, "splice 2", 1, 700, 25)                                                    \
  X(delay_1, delay_1, "delay 1", 0, 32000, 0)                                                      \
  X(delay_2, delay_2, "delay 2", 0, 32000, 0)                                                      \
  X(delay_1_bpm, delay_1_bpm, "dly1 bpm", 0, 96, 8)                                                \
  X(delay_2_bpm, delay_2_bpm, "dly2 bpm", 0, 96, 24)                                               \
  X(feedback_1, feedback_1, "fdback 1", -100, 100, 75)                                             \
  X(feedback_2, feedback_2, "fdback 2", -100, 100, 60)                                             \
  X(highcut_1, highcut_1, "hicut 1", 0, 20000, 8000)                                               \
  X(highcut_2, highcut_2, "hicut 2", 0, 20000, 8000)                                               \
  X(loop_1, loop_1, "loop 1", 0, 1, 0)                                                             \
  X(loop_2, loop_2, "loop 2", 0, 1, 0)                                                             \
  X(delay_mod_1, delay_mod_1, "dlymod 1", -5000, 5000, 20)                                         \
  X(delay_mod_2, delay_mod_2, "dlymod 2", -5000, 5000, -20)                                        \
  X(cut_mod_1, cut_mod_1, "cutmod 1", 0, 20000, 0)                                                 \
  X(cut_mod_2, cut_mod_2, "cutmod 2", 0, 20000, 0)                                                 \
  X(lfo_freq, lfo_freq, "lfo freq", 0, 30000, 6)                                                   \
  X(lfo_bpm, lfo_bpm, "lfo bpm", 0, 96, 0)                                                         \
  X(lfo_wave, lfo_wave, "lfo wave", 0, 12, 0)                                                      \
  X(lfo_threshold, lfo_threshold, "lfo thr", -40, 0, -30)                                          \
  X(lfo_mod, lfo_mod, "lfo mod", 0, 30000, 0)                                                      \
  X(env_attack, env_attack, "attack", 0, 10000, 10)                                                \
  X(env_decay, env_decay, "decay", 0, 10000, 1000)                                                 \
  X(env_threshold, env_threshold, "env thr", -40, 0, -20)                                          \
  X(env_ratio, env_ratio, "ratio", 10, 1000, 20)                                                   \
  X(am_1_amount, am_1_amount, "am1 amt", -200, 200, 100)                                           \
  X(am_2_amount, am_2_amount, "am2 amt", -200, 200, 100)                                           \
  X(am_1_offset, am_1_offset, "am1 off", -200, 200, 0)                                             \
  X(am_2_offset, am_2_offset, "am2 off", -200, 200, 0)                                             \
  X(mix_1a, mix_1a, "mix 1a", -100, 100, 100)                                                      \
  X(mix_1b, mix_1b, "mix 1b", -100, 100, 100)                                                      \
  X(mix_2a, mix_2a, "mix 2a", -100, 100, 100)                                                      \
  X(mix_2b, mix_2b, "mix 2b", -100, 100, 100)                                                      \
  X(mix_3a, mix_3a, "mix 3a", -100, 100, 0)                                                        \
  X(mix_3b, mix_3b, "mix 3b", -100, 100, 0)                                                        \
  X(mix_4a, mix_4a, "mix 4a", -100, 100, 0)                                                        \
  X(mix_4b, mix_4b, "mix 4b", -100, 100, 0)                                                        \
  X(mod_scale_1, mod_scale_1, "modscl 1", -1000, 1000, 0)                                          \
  X(mod_scale_2, mod_scale_2, "modscl 2", -1000, 1000, 0)

typedef struct {
  int left_out;        /* 0..21: a patch source */
  int right_out;       /* 0..21 */
  int mix_1a_in;       /* 0..21 */
  int mix_1b_in;       /* 0..21 */
  int mix_2a_in;       /* 0..21 */
  int mix_2b_in;       /* 0..21 */
  int mix_3a_in;       /* 0..21 */
  int mix_3b_in;       /* 0..21 */
  int mix_4a_in;       /* 0..21 */
  int mix_4b_in;       /* 0..21 */
  int am_1_in;         /* 0..21 */
  int am_1_mod;        /* 0..21 */
  int am_2_in;         /* 0..21 */
  int am_2_mod;        /* 0..21 */
  int delay_1_in;      /* 0..21 */
  int delay_1_mod_in;  /* 0..21 */
  int delay_1_cut_in;  /* 0..21 */
  int delay_2_in;      /* 0..21 */
  int delay_2_mod_in;  /* 0..21 */
  int delay_2_cut_in;  /* 0..21 */
  int detune_1_in;     /* 0..21 */
  int detune_1_mod_in; /* 0..21 */
  int detune_2_in;     /* 0..21 */
  int detune_2_mod_in; /* 0..21; no effect */
  int env_in;          /* 0..21 */
  int lfo_in;          /* 0..21 */
  int mod_scale_1_in;  /* 0..21 */
  int mod_scale_2_in;  /* 0..21 */
  int mod_knob;        /* 0..1000: thousandths */
  int mix;             /* 0..100 %: dry to wet */
  int bpm;             /* 30..200 */
  double beat_ms;      /* ms per beat: positive and finite follows the note, else the BPM knob */
  int detune_1;        /* -100..100 cents */
  int detune_2;        /* -100..100 cents */
  int detune_1_delay;  /* 0..175 ms */
  int detune_2_delay;  /* 0..175 ms */
  int detune_1_bpm;    /* 0..96: beat index added to the delay, 0 none */
  int detune_2_bpm;    /* 0..96 */
  int mod_amount_1;    /* -1200..1200 cents at full modulation */
  int mod_amount_2;    /* -1200..1200 cents */
  int fade_length_1;   /* 1..1000 ms */
  int fade_length_2;   /* 1..1000 ms */
  int splice_1;        /* 1..700 ms */
  int splice_2;        /* 1..700 ms */
  int delay_1;         /* 0..32000 ms */
  int delay_2;         /* 0..32000 ms */
  int delay_1_bpm;     /* 0..96: beat index added to the delay, 0 none */
  int delay_2_bpm;     /* 0..96 */
  int feedback_1;      /* -100..100 % */
  int feedback_2;      /* -100..100 % */
  int highcut_1;       /* 0..20000 Hz */
  int highcut_2;       /* 0..20000 Hz */
  int loop_1;          /* 0..1: 1 loops the delay, its input off */
  int loop_2;          /* 0..1 */
  int delay_mod_1;     /* -5000..5000: tenths of a ms at full modulation */
  int delay_mod_2;     /* -5000..5000 */
  int cut_mod_1;       /* 0..20000 Hz; acts only while Highcut 1 is below 10 Hz */
  int cut_mod_2;       /* 0..20000 Hz */
  int lfo_freq;        /* 0..30000: hundredths of a Hz */
  int lfo_bpm;         /* 0..96: beat index added to the rate, 0 none */
  int lfo_wave;        /* 0..12: six waves, then five retriggered and two alternating */
  int lfo_threshold;   /* -40..0 dB: the retrigger level */
  int lfo_mod;         /* 0..30000: rate modulation */
  int env_attack;      /* 0..10000 ms */
  int env_decay;       /* 0..10000 ms */
  int env_threshold;   /* -40..0 dB */
  int env_ratio;       /* 10..1000: tenths */
  int am_1_amount;     /* -200..200 % */
  int am_2_amount;     /* -200..200 % */
  int am_1_offset;     /* -200..200 % */
  int am_2_offset;     /* -200..200 % */
  int mix_1a;          /* -100..100 % */
  int mix_1b;          /* -100..100 % */
  int mix_2a;          /* -100..100 % */
  int mix_2b;          /* -100..100 % */
  int mix_3a;          /* -100..100 % */
  int mix_3b;          /* -100..100 % */
  int mix_4a;          /* -100..100 % */
  int mix_4b;          /* -100..100 % */
  int mod_scale_1;     /* -1000..1000: thousandths */
  int mod_scale_2;     /* -1000..1000 */
} h35k_modfactory2_setup_raw;

int h35k_modfactory2_setup_config(const h35k_modfactory2_setup_raw *raw,
                                  h35k_modfactory2_config *config);

/* The tempo-driven quantities in report order, for h35k_modfactory2_tempo: delay 1,
 * delay 2, detune 1 and detune 2 in ms, then the LFO in Hz. */
#define H35K_MODFACTORY2_TEMPO_RESULTS 5

/* One result per tempo-driven quantity, in the order above: the delay or rate the
 * setup's words really run and whether a limit held it, NaN while its BPM index is 0.
 * Returns the number of entries written, 0 for a NULL pointer. */
int h35k_modfactory2_tempo(const h35k_modfactory2_setup_raw *raw,
                           h35k_tempo_result out[H35K_MODFACTORY2_TEMPO_RESULTS]);

#endif /* H35K_MODFACTORY2_SETUP_H */
