/* What every module shares: the frame constant, the context and the contract of the
 * knob lists. */
#ifndef DP4_BASE_H
#define DP4_BASE_H

#ifdef __cplusplus
extern "C" {
#endif

/* A frame is one left and one right sample. */
#define DP4_CHANNELS 2u

/* The rate every effect runs at, in millihertz: the sample rate the firmware's own
 * frequency tables are built for (reverse_engineering/EFFECTS.md, "Sample rate").
 * The host resamples between this rate and its own. */
#define DP4_DEVICE_RATE_MHZ 35720960u

/* What a setup needs from the host. It carries the device rate, so a setup can
 * refuse a context that was never initialised. */
typedef struct {
  unsigned rate_mhz; /* 0 = never initialised */
} dp4_context;

/* Sets the device rate: 0 on success, -1 for a NULL context. */
int dp4_context_init(dp4_context *context);

/* The rate a setup reads, or 0 when the context holds none. */
unsigned dp4_context_rate(const dp4_context *context);

/* Each dp4_X_setup.h lists its configuration's raw knobs as DP4_X_SETUP_KNOBS(X), one
 * X(key, member, name, min, max, def) row per knob field of its raw struct, in struct order:
 * the knob's stable key for hosts, its member designator in that struct, the label the
 * firmware prints, the knob's edit window (its DP4_X_<FIELD>_MIN/_MAX pair) and the factory
 * preset. Setup keeps whatever the knob's value byte holds, which a preset's stored byte may
 * carry past the window. A value the host supplies in place of a knob, such as Tempo Delay's
 * beat_ms, is no knob and has no row. */

/* One tempo-driven quantity an effect runs, as its report fills it: `value` in
 * milliseconds (or hertz) from the words its setup stages, and `limited` nonzero when
 * the note asked for something past the effect's own end and the value is held there. */
typedef struct {
  double value;
  int limited;
} dp4_tempo_result;

#ifdef __cplusplus
}
#endif

#endif /* DP4_BASE_H */
