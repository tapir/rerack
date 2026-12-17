/* The DSP stages the recorder dispatches to. */
#ifndef R4K_RECORD_STAGE_H
#define R4K_RECORD_STAGE_H

#define R4K_RECORD_STAGES(X)                                                                       \
  X(dsp_shared)                                                                                    \
  X(ambiator)                                                                                      \
  X(dvr2)                                                                                          \
  X(dvr2_tank)                                                                                     \
  X(nonlin2)                                                                                       \
  X(reverb4)                                                                                       \
  X(reverb4_engine)                                                                                \
  X(vss3)                                                                                          \
  X(vss3_tail)                                                                                     \
  X(vss4)                                                                                          \
  X(vss4_resampler)                                                                                \
  X(vss_checkpoint)

#define R4K_RECORD_PROTO(name) int r4k_record_##name(int argc, char **argv);
R4K_RECORD_STAGES(R4K_RECORD_PROTO)
#undef R4K_RECORD_PROTO

#endif /* R4K_RECORD_STAGE_H */
