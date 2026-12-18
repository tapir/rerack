#ifndef RR_DEVICE_H
#define RR_DEVICE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define RR_DEVICE_ABI 6
#define RR_NO_OFFSET UINT32_MAX

enum rr_kind { RR_INT, RR_CHOICE };
enum rr_unit {
  RR_PLAIN,
  RR_PERCENT,
  RR_DECIBELS,
  RR_MILLISECONDS,
  RR_CENTS,
  RR_DECIBELS_PER_SECOND,
  RR_FIXED,
  RR_CUSTOM
};

typedef struct {
  const char *const *items; /* items[i] represents min + i. */
  int count;
} rr_choices;

typedef struct rr_param {
  const char *field;
  const char *name;
  int min, max, def;
  enum rr_kind kind;
  int unit; /* rr_unit or a device-private format starting at RR_CUSTOM. */
  const rr_choices *choices;
  uint32_t rawOffset;
  int link; /* Index of the parameter supplying linked, or -1. */
  int decimals;
  const char *suffix;
  const char *label;
  int labelRaw;
  int fixed;
  int fixedRaw;
  double (*rateHz)(int raw, int linked);
  const struct rr_device *device;
} rr_param;

typedef struct {
  const char *name;
  const int *knobs;
  int knobCount;
} rr_page;

struct rr_effect;

/* Allocate bytes of zeroed, malloc-aligned storage per instance. Configure before reset.
 * A failed configure leaves the previous configuration intact. All calls are allocation-free.
 * Values are in descriptor order. Align is optional; position is in beats or seconds. */
typedef struct {
  size_t bytes;
  int takesBeat;
  int alignInBeats;
  double glideSeconds, fadeSeconds;
  int (*sleepFrames)(double rate);
  int (*configure)(void *instance, const struct rr_effect *effect, unsigned rate, const int *values,
                   double beatMs);
  void (*reset)(void *instance);
  void (*copy)(void *target, const void *source);
  void (*process)(void *instance, const float *inL, const float *inR, float *outL, float *outR,
                  size_t frames);
  void (*align)(void *instance, double position);
} rr_engine;

#define RR_FAMILY_DYNAMICS "Dynamics"
#define RR_FAMILY_EQ "EQ & Filter"
#define RR_FAMILY_DRIVE "Drive, Amp & Cab"
#define RR_FAMILY_PITCH "Pitch & Harmony"
#define RR_FAMILY_MODULATION "Modulation"
#define RR_FAMILY_DELAY "Delay & Repeat"
#define RR_FAMILY_REVERB "Reverb"
#define RR_FAMILY_SYNTH "Synth & Vocoder"
#define RR_FAMILY_MULTI_FX "Multi-FX"
#define RR_FAMILY_UTILITY "Utility"

static const char *const rr_families[] = {
    RR_FAMILY_DYNAMICS, RR_FAMILY_EQ,     RR_FAMILY_DRIVE, RR_FAMILY_PITCH,    RR_FAMILY_MODULATION,
    RR_FAMILY_DELAY,    RR_FAMILY_REVERB, RR_FAMILY_SYNTH, RR_FAMILY_MULTI_FX, RR_FAMILY_UTILITY,
};

static inline int rr_family_index(const char *family) {
  if (!family)
    return -1;
  for (size_t i = 0; i < sizeof rr_families / sizeof rr_families[0]; ++i) {
    if (strcmp(family, rr_families[i]) == 0)
      return (int)i;
  }
  return -1;
}

typedef struct rr_effect {
  const rr_engine *engine;
  const char *key;
  const char *name;
  const char *family;
  const rr_param *knobs;
  int knobCount;
  const rr_page *pages;
  int pageCount;
  int deviceLatency[2]; /* Fixed wet processing frames, excluding musical delays. */
  int nativeDryDelay[2]; /* Original mixer only, not the host strip. */
  int bpmKnob; /* -1 if absent. */
} rr_effect;

/* These describe the wet engine, not host wiring, bypass or the dry path. */
enum rr_input {
  RR_IN_AVERAGE, /* (L + R) / 2 */
  RR_IN_SUM,     /* L + R */
  RR_IN_FOLD,    /* Other mono combination; see detail. */
  RR_IN_LEFT,
  RR_IN_RIGHT,
  RR_IN_STEREO,
  RR_IN_DUAL, /* Independent processing, including detection and feedback. */
  RR_IN_ROLES,
  RR_IN_HYBRID,
  RR_IN_MONO /* One native input, supplied in the first process buffer. */
};

enum rr_output { RR_OUT_MONO, RR_OUT_STEREO, RR_OUT_LEFT, RR_OUT_RIGHT };
enum rr_channel_role {
  RR_CH_AUDIO,
  RR_CH_UNUSED,
  RR_CH_KEY,
  RR_CH_CARRIER,
  RR_CH_MODULATOR,
  RR_CH_CONTROL
};

/* Input connectors are independent of internal wet processing, e.g. a stereo fold-down. */
enum rr_input_layout { RR_INPUT_STEREO, RR_INPUT_MONO, RR_INPUT_SPECIALIZED, RR_INPUT_GENERATOR };
enum rr_input_mode {
  RR_MODE_NONE = 0,
  RR_MODE_STEREO = 1,
  RR_MODE_AVERAGE = 2,
  RR_MODE_LEFT = 4,
  RR_MODE_RIGHT = 8,
  RR_MODE_SWAP = 16
};

#define RR_SINGLE_MODES (RR_MODE_AVERAGE | RR_MODE_LEFT | RR_MODE_RIGHT)
#define RR_STEREO_INPUT                                                                            \
  RR_INPUT_STEREO, RR_MODE_STEREO | RR_SINGLE_MODES | RR_MODE_SWAP, RR_MODE_STEREO
#define RR_MONO_INPUT(mode) RR_INPUT_MONO, RR_SINGLE_MODES, mode
#define RR_SPECIALIZED_INPUT RR_INPUT_SPECIALIZED, RR_MODE_STEREO | RR_SINGLE_MODES, RR_MODE_STEREO
#define RR_GENERATOR_INPUT RR_INPUT_GENERATOR, 0, RR_MODE_NONE

typedef struct {
  enum rr_input input;
  enum rr_output output; /* MONO means the same signal on both outputs. */
  enum rr_channel_role left, right;
  const char *detail;
  enum rr_input_layout layout;
  uint32_t supportedModes; /* For roles, STEREO maps L/R to the two roles in order. */
  enum rr_input_mode defaultMode;
} rr_channels;

enum rr_sync { RR_SYNC_NONE, RR_SYNC_LENGTH, RR_SYNC_RATE };
enum rr_role { RR_NORMAL, RR_LFO, RR_DIVISION, RR_TEMPO_TARGET, RR_TIME_CHOICE };

typedef struct {
  double value; /* Hz for rates, otherwise ms. NaN when the division is inactive. */
  int limited;
  int rate;
} rr_tempo;

enum rr_route_kind { RR_SPLIT_CHANNELS, RR_SPLIT_ENGINES, RR_GATED_DRY, RR_PANNED_DRY };

typedef struct {
  enum rr_route_kind kind;
  int first, second; /* Effect parameter indices; second is -1 for a single control. */
  const char *processor; /* Name of the dry gate, otherwise NULL. */
} rr_route;

typedef struct {
  double wet, dry, inputDb, outputDb;
} rr_channel_blend;

typedef struct {
  double wet, dry; /* Linear gains relative to the fixedRaw render and the input, respectively. */
  double inputDb, outputDb; /* Negative infinity means muted. */
  int routeCount;
  rr_route routes[3]; /* Active routing differences not captured by the scalar gains. */
  rr_channel_blend channels[2]; /* Exact gains when routes includes RR_SPLIT_CHANNELS. */
} rr_blend;

/* Borrowed immutable data. Pass the linked parameter's raw value, or 0 if absent.
 * format uses snprintf's buffer and return convention. parse returns the nearest raw value. */
typedef struct rr_device {
  const char *name;
  const rr_effect *effects;
  int effectCount;
  int resolutionBits;
  double (*deviceRate)(double hostRate);
  /* Optional additional wet conversion delay in device frames. */
  double (*conversionDelay)(int effect, unsigned deviceRate);
  double (*value)(const rr_param *, int raw, int linked);
  int (*format)(const rr_param *, int raw, int linked, char *out, size_t capacity);
  int (*formatShort)(const rr_param *, int raw, int linked, char *out, size_t capacity);
  enum rr_sync (*syncKind)(const rr_param *);
  int (*parse)(const rr_param *, const char *text, int linked);
  /* Duration in milliseconds, or NaN for non-time parameters. */
  double (*milliseconds)(const rr_param *, int raw, int linked);
  /* Optional. tempo returns 1 for a reported division, given knobCount raw values. */
  enum rr_role (*role)(const rr_param *);
  int (*tempo)(int effect, int knob, const int *values, unsigned sampleRate, double beatMs,
               rr_tempo *result);
  /* Supply knobCount raw values before substituting fixedRaw. Returns 1 on success, 0 on invalid
   * arguments. */
  int (*blend)(int effect, const int *values, rr_blend *out);
  int invertDry; /* Original mixer's dry polarity. */
  /* Borrowed static description for knobCount engine values (fixedRaw already applied).
   * NULL values select defaults. Invalid effect indices return NULL. */
  const rr_channels *(*channels)(int effect, const int *values, unsigned deviceRate);
} rr_device;

#endif
