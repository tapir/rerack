/* Decay, Rev Delay, Lo Cut, Lo Damp, Hi Cut, Hi Soften, the Lo, LoMid, HiMid
 * and Hi decay ratios, the Lo, Mid and Hi crossovers, Diffuse, Space Mod Type,
 * Depth, Rate and Width, Mod Type, Rate and Width, Hi Color, Early and Reverb
 * Level, Early and Reverb Balance, Early Type, Pre Delay, Reverb Type, Early
 * Size, Early Position and Width to the VSS3 config: the H8's preset load
 * routines, one setup chain for every preset.
 *
 *   H8 0x3187C  init
 *   H8 0x3197E  load: the routines below, in the order the firmware runs them
 *   H8 0x31FA4  mute
 *
 * The firmware reads each knob from the preset record's value block as a signed
 * 16-bit field at twice the device's parameter number; the struct keeps those
 * fields in parameter order and setup_config packs them back before
 * translating. A field's comment gives its device range and the unit the loader
 * scales it to.
 */
#ifndef R4K_VSS3_SETUP_H
#define R4K_VSS3_SETUP_H

#include "r4k_base.h"
#include "r4k_vss3.h"

#define R4K_VSS3_SETUP_KNOBS(X)                                                                    \
  X(decay, decay, "Decay", 10, 290, 123)                                                           \
  X(rev_delay, rev_delay, "Rev Delay", 0, 200, 10)                                                 \
  X(lo_cut, lo_cut, "Lo Cut", 0, 80, 76)                                                           \
  X(lo_damp, lo_damp, "Lo Damp", -36, 0, 0)                                                        \
  X(hi_cut, hi_cut, "Hi Cut", 0, 240, 167)                                                         \
  X(hi_soften, hi_soften, "Hi Soften", -50, 50, 19)                                                \
  X(lo_decay, lo_decay, "Lo Decay", 1, 250, 100)                                                   \
  X(lo_mid_decay, lo_mid_decay, "Lo Mid Decay", 1, 250, 101)                                       \
  X(hi_mid_decay, hi_mid_decay, "Hi Mid Decay", 1, 250, 103)                                       \
  X(hi_decay, hi_decay, "Hi Decay", 1, 250, 70)                                                    \
  X(lo_xover, lo_xover, "Lo Xover", 0, 255, 56)                                                    \
  X(mid_xover, mid_xover, "Mid Xover", 0, 255, 95)                                                 \
  X(hi_xover, hi_xover, "Hi Xover", 0, 255, 145)                                                   \
  X(diffuse, diffuse, "Diffuse", -50, 50, -12)                                                     \
  X(space_mod_type, space_mod_type, "Space Mod Type", 0, 8, 0)                                     \
  X(space_mod_depth, space_mod_depth, "Space Mod Depth", -50, 50, 0)                               \
  X(space_mod_rate, space_mod_rate, "Space Mod Rate", -100, 100, 0)                                \
  X(space_mod_width, space_mod_width, "Space Mod Width", 0, 100, 0)                                \
  X(mod_type, mod_type, "Mod Type", 0, 6, 1)                                                       \
  X(mod_rate, mod_rate, "Mod Rate", -100, 100, -21)                                                \
  X(mod_width, mod_width, "Mod Width", 0, 200, 7)                                                  \
  X(hi_color, hi_color, "Hi Color", -40, 40, -1)                                                   \
  X(early_level, early_level, "Early Level", -100, 0, 0)                                           \
  X(reverb_level, reverb_level, "Reverb Level", -100, 0, -8)                                       \
  X(early_balance, early_balance, "Early Balance", -127, 127, 0)                                   \
  X(balance, balance, "Balance", -127, 127, 0)                                                     \
  X(early_type, early_type, "Early Type", 30, 53, 49)                                              \
  X(pre_delay, pre_delay, "Pre Delay", 0, 100, 25)                                                 \
  X(reverb_type, reverb_type, "Reverb Type", 0, 5, 3)                                              \
  X(early_size, early_size, "Early Size", 0, 2, 1)                                                 \
  X(early_position, early_position, "Early Position", 0, 1, 0)                                     \
  X(width, width, "Width", 0, 3, 3)                                                                \
  X(dry_level, dry_level, "Dry Level", -100, 0, 0)

typedef struct {
  int decay;           /* 10..290: packed decay, 0.1..20 s */
  int rev_delay;       /* 0..200 ms: the diffuse field's onset */
  int lo_cut;          /* 0..80: 20..200 Hz, the diffuse field's low cut */
  int lo_damp;         /* -36..0: -18..0 dB in half dB steps, the low shelf's cut */
  int hi_cut;          /* 0..240: 20 Hz..20 kHz, the input's bandwidth */
  int hi_soften;       /* -50..50: offsets the Hi decay ratio */
  int lo_decay;        /* 1..250 %: the low band's decay multiplier */
  int lo_mid_decay;    /* 1..250 % */
  int hi_mid_decay;    /* 1..250 % */
  int hi_decay;        /* 1..250 %: the Hi Decay knob, 0.01..2.5 */
  int lo_xover;        /* 0..255: 20..500 Hz */
  int mid_xover;       /* 0..255: 200 Hz..2 kHz */
  int hi_xover;        /* 0..255: 500 Hz..20 kHz */
  int diffuse;         /* -50..50: offsets the width taps' diffusion */
  int space_mod_type;  /* 0..5: Off, Normal, Fast, Slow, MidFreq, Sync; 6..8 sound Off */
  int space_mod_depth; /* -50..50 % */
  int space_mod_rate;  /* -100..100: the type's rate offset */
  int space_mod_width; /* 0..100 % */
  int mod_type;        /* 0..6: Off, Smooth 1, Smooth 2, Perc, Wow, Vintage, Wild */
  int mod_rate;        /* -100..100: the type's rate offset */
  int mod_width;       /* 0..200 % */
  int hi_color;        /* -40..40: the early reflections' spectral balance */
  int early_level;     /* -100..0 dB */
  int reverb_level;    /* -100..0 dB */
  int early_balance;   /* -127..127: 100 dB at the ends, -127 right to 127 left */
  int balance;         /* -127..127: the diffuse field's code on the same scale */
  int early_type;      /* 30..53: the early voice the panel offers */
  int pre_delay;       /* 0..100 ms */
  int reverb_type;     /* 0..5: Smooth, Natural, Alive, Fast, Fast Wd, Alive Wd */
  int early_size;      /* 0..2: Small, Medium, Large where available */
  int early_position;  /* 0..1: 0 Close, 1 Distant */
  int width;           /* 0..3: the width column of the reverb type's row */
  int dry_level;       /* -100..0: off at -100, half-dB steps from -80 to 0 */
  bool dry_enabled;    /* false keeps the dry path muted */
} r4k_vss3_setup_raw;

/* 0 on success; -1 for a NULL argument or a context without a rate. Every
 * knob is forced into its descriptor window. */
int r4k_vss3_setup_config(const r4k_context *context, const r4k_vss3_setup_raw *raw,
                          r4k_vss3_config *config);

#endif /* R4K_VSS3_SETUP_H */
