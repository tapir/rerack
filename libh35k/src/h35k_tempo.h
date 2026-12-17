/* The tempo rule the effects with tempo-driven knobs share: a host beat in ms, the
 * result of one tempo-driven quantity, and which of the two paths a beat picks.
 *
 * A beat that is positive and finite runs the note exactly: the true length or rate,
 * at the device's rate, to the nearest word the effect's setup can produce, and past
 * the effect's limit it holds at the limit. Any other beat (NaN, zero, negative,
 * infinite) keeps the effect's own tempo source with the firmware's own math.
 */
#ifndef H35K_TEMPO_H
#define H35K_TEMPO_H

#include <math.h>

typedef struct {
  double value; /* the delay in ms or the rate in Hz; NaN while the quantity follows no tempo */
  int limited;  /* the note asked for something out of reach, so value holds at the limit */
} h35k_tempo_result;

static inline int h35k_tempo_exact(double beat_ms) { return beat_ms > 0.0 && isfinite(beat_ms); }

#endif /* H35K_TEMPO_H */
