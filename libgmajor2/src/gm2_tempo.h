/* The tempo path's answer for one tempo-driven quantity. */
#ifndef GM2_TEMPO_H
#define GM2_TEMPO_H

typedef struct {
  /* The delay in ms or the rate in Hz the effect really runs, from the words its
   * setup produces; NaN while the quantity follows no tempo. */
  double value;
  /* Nonzero while the note asks for more than the effect can run and `value` sits
   * on the effect's limit. */
  int limited;
} gm2_tempo_result;

#endif /* GM2_TEMPO_H */
