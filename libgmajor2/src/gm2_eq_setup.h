/* Freq, Gain and Width to the EQ's words: the Gate & EQ block's updater
 * P:0x0906B6, which runs the per-band chain P:0x095C3C and the word conversion
 * P:0x090620.
 *
 *   Freq   10^(1 + (raw + 24)/80) Hz; 241 is Off
 *   Gain   10^(raw/20); 0 dB leaves the band flat
 *   Width  2^((raw - 10)/3) octaves
 *
 * The chain's branch for a frequency of half the sample rate or more
 * (P:0x095D2D) is not ported: the top of the Freq window is 20 kHz, below half
 * of either rate a context holds.
 */
#ifndef GM2_EQ_SETUP_H
#define GM2_EQ_SETUP_H

#include "gm2_base.h"
#include "gm2_eq.h"

#define GM2_EQ_SETUP_KNOBS(X)                                                                      \
  X(freq_1, band[0].freq, "EQ1 Freq", 25, 241, 60)                                                 \
  X(gain_1, band[0].gain, "EQ1 Gain", -12, 12, 6)                                                  \
  X(width_1, band[0].width, "EQ1 Width", 3, 16, 10)                                                \
  X(freq_2, band[1].freq, "EQ2 Freq", 25, 241, 100)                                                \
  X(gain_2, band[1].gain, "EQ2 Gain", -12, 12, -6)                                                 \
  X(width_2, band[1].width, "EQ2 Width", 3, 16, 6)                                                 \
  X(freq_3, band[2].freq, "EQ3 Freq", 25, 241, 180)                                                \
  X(gain_3, band[2].gain, "EQ3 Gain", -12, 12, 3)                                                  \
  X(width_3, band[2].width, "EQ3 Width", 3, 16, 4)

typedef struct {
  struct {
    int freq;  /* 25..241: 41 Hz..20 kHz, 80 steps a decade; 241 is Off */
    int gain;  /* -12..12 dB */
    int width; /* 3..16: 0.2..4 octaves, three steps an octave */
  } band[GM2_EQ_BANDS];
} gm2_eq_setup_raw;

int gm2_eq_setup_config(const gm2_context *context, const gm2_eq_setup_raw *raw,
                        gm2_eq_config *config);

#endif /* GM2_EQ_SETUP_H */
