/* String Modeller's knobs to its config: the page conversions and the DSP words they
 * send, in the firmware's knob order.
 */
#ifndef H35K_STRINGMODELLER_SETUP_H
#define H35K_STRINGMODELLER_SETUP_H

#include "h35k_stringmodeller.h"

#define H35K_STRINGMODELLER_SETUP_KNOBS(X)                                                         \
  X(pitch, pitch, "pitch", -10000, 10000, 2400)                                                    \
  X(decay, decay, "decay", 0, 100, 60)                                                             \
  X(release, release, "release", 0, 100, 60)                                                       \
  X(sustain, sustain, "sustain", 0, 1, 0)                                                          \
  X(gate, gate, "gate", 1, 100, 40)                                                                \
  X(gate_mode, gate_mode, "gate mode", 0, 2, 2)                                                    \
  X(hold, hold, "hold", 0, 1, 0)                                                                   \
  X(offset, offset, "offset", -10000, 10000, 0)                                                    \
  X(noise_frequency, noise_frequency, "freq", 0, 10000, 9000)                                      \
  X(noise_q, noise_q, "q", 0, 100, 0)                                                              \
  X(bright, bright, "bright", 0, 100, 100)                                                         \
  X(high_amount, high_amount, "high amt", -100, 100, 0)                                            \
  X(band_amount, band_amount, "band amt", -100, 100, 0)                                            \
  X(low_amount, low_amount, "low amt", -100, 100, 0)                                               \
  X(in_amount, in_amount, "in amt", -100, 100, 25)                                                 \
  X(chorus, chorus, "chorus", 0, 100, 100)                                                         \
  X(speed, speed, "speed", 0, 100, 40)                                                             \
  X(depth, depth, "depth", 0, 100, 8)                                                              \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(k_decay, k_decay, "k decay", -100, 100, 0)                                                     \
  X(k_gate, k_gate, "k gate", -100, 100, 0)                                                        \
  X(k_level, k_level, "k level", -100, 100, 0)                                                     \
  X(k_bright, k_bright, "k bright", -100, 100, 0)                                                  \
  X(v_decay, v_decay, "v decay", -100, 100, 0)                                                     \
  X(v_gate, v_gate, "v gate", -100, 100, 0)                                                        \
  X(v_level, v_level, "v level", -100, 100, 0)                                                     \
  X(v_bright, v_bright, "v bright", -100, 100, 0)                                                  \
  X(k_release, k_release, "k release", -100, 100, 0)                                               \
  X(note_0, note[0], "note 1", 0, 127, 26)                                                         \
  X(note_1, note[1], "note 2", 0, 127, 28)                                                         \
  X(note_2, note[2], "note 3", 0, 127, 30)                                                         \
  X(note_3, note[3], "note 4", 0, 127, 32)                                                         \
  X(note_4, note[4], "note 5", 0, 127, 34)                                                         \
  X(note_5, note[5], "note 6", 0, 127, 36)                                                         \
  X(start_0, start[0], "start 1", 0, 127, 0)                                                       \
  X(start_1, start[1], "start 2", 0, 127, 0)                                                       \
  X(start_2, start[2], "start 3", 0, 127, 0)                                                       \
  X(start_3, start[3], "start 4", 0, 127, 0)                                                       \
  X(start_4, start[4], "start 5", 0, 127, 0)                                                       \
  X(start_5, start[5], "start 6", 0, 127, 0)

typedef struct {
  int pitch;           /* -10000..10000: hundredths of a note from A440, the strings' tuning */
  int decay;           /* 0..100: decay while a note is held (Normal mode) */
  int release;         /* 0..100: decay after a note ends */
  int sustain;         /* 0..1: off, on (the sustain pedal) */
  int gate;            /* 1..100: the pluck's attack, soft to buzzy */
  int gate_mode;       /* 0..2: normal, keyed, open (strings always excited) */
  int hold;            /* 0..1: no effect, it only stops MIDI notes retuning the strings */
  int offset;          /* -10000..10000: hundredths of a note, from the next Pitch or Note on */
  int noise_frequency; /* 0..10000: hundredths, the noise filter's centre */
  int noise_q;         /* 0..100: the noise filter's resonance */
  int bright;          /* 0..100: the decaying string's tone, warm to bright */
  int high_amount;     /* -100..100 %: highpass noise into the strings */
  int band_amount;     /* -100..100 %: bandpass noise into the strings */
  int low_amount;      /* -100..100 %: lowpass noise into the strings */
  int in_amount;       /* -100..100 %: the left input into the strings */
  int chorus;          /* 0..100: chorus amount */
  int speed;           /* 0..100: chorus sweep rate */
  int depth;           /* 0..100: chorus sweep range, 100 about 300 ms */
  int mix;             /* 0..100 %: dry to wet */
  int k_decay;         /* -100..100: keyboard scaling of Decay */
  int k_gate;          /* -100..100: keyboard scaling of Gate */
  int k_level;         /* -100..100: keyboard scaling of level */
  int k_bright;        /* -100..100: keyboard scaling of Bright */
  int v_decay;         /* -100..100: velocity (Start) scaling of Decay */
  int v_gate;          /* -100..100: velocity scaling of Gate */
  int v_level;         /* -100..100: velocity scaling of level */
  int v_bright;        /* -100..100: velocity scaling of Bright */
  int k_release;       /* -100..100: keyboard scaling of Release */
  int note[6];         /* 0..127: each string's note */
  int start[6];        /* 0..127: each string's velocity, which plucks it */
} h35k_stringmodeller_setup_raw;

int h35k_stringmodeller_setup_config(const h35k_stringmodeller_setup_raw *raw,
                                     h35k_stringmodeller_config *config);

#endif /* H35K_STRINGMODELLER_SETUP_H */
