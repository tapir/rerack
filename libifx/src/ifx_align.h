/* What the effects' align calls share: the whole blocks of device time a song
 * position spans. For effect sources, not for hosts. */
#ifndef IFX_ALIGN_H
#define IFX_ALIGN_H

#include <stdint.h>

/* The 32-frame blocks in round(seconds * IFX_DEVICE_RATE) frames. A position
 * that is negative, not finite or past 12 hours is 0; the closed forms of the
 * align calls are checked against stepped runs up to 12 hours. */
uint64_t ifx_align_blocks(double seconds);

#endif /* IFX_ALIGN_H */
