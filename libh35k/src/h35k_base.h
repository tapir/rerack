/* The names every module shares: the device's rate, the channel count, the control tick and the
 * contract of the knob lists. */
#ifndef H35K_BASE_H
#define H35K_BASE_H

/* The firmware has no rate math: every time is a fixed sample count at its own
 * rate, and a host at another rate resamples to it. */
#define H35K_DEVICE_RATE 44100u

/* A frame is one left and one right sample. */
#define H35K_CHANNELS 2u

/* The host timekeeper divides the sample clock by 64. */
#define H35K_TICK_FRAMES 64u

/* Each h35k_X_setup.h lists its configuration's raw knobs as H35K_X_SETUP_KNOBS(X), one
 * X(key, member, name, min, max, def) row per field of its raw struct, in struct order: the
 * knob's stable key for hosts, its member designator in that struct, the label the firmware
 * prints, the inclusive window setup clamps it to, and the factory preset. The mod factories'
 * host beat, beat_ms, is no knob and has no row. */

#endif /* H35K_BASE_H */
