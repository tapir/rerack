/* Every effect the test system covers, in report order: h35k_effect_<name> in
 * tests/effect_<name>.c, h35k_firmware_<name> in a tests/firmware_*.c, and the
 * fixture tests/fixtures/<name>.bin. */
#ifndef H35K_EFFECTS_H
#define H35K_EFFECTS_H

#define H35K_EFFECTS(X)                                                                            \
  X(longdigiplex)                                                                                  \
  X(dualdigiplex)                                                                                  \
  X(ultratap)                                                                                      \
  X(sweptcombs)                                                                                    \
  X(sweptreverb)                                                                                   \
  X(reverbfactory)                                                                                 \
  X(denseroom)                                                                                     \
  X(phaser)                                                                                        \
  X(banddelay)                                                                                     \
  X(stringmodeller)                                                                                \
  X(vocoder)                                                                                       \
  X(multishift)                                                                                    \
  X(patchfactory)                                                                                  \
  X(stutter)                                                                                       \
  X(dualshift)                                                                                     \
  X(layeredshift) X(stereoshift) X(reverseshift) X(diatonicshift) X(modfactory1) X(modfactory2)

#endif /* H35K_EFFECTS_H */
