/* The Ensoniq DP/4's knob metadata and device descriptor, for hosts that read it. */
#ifndef DP4_DEVICE_H
#define DP4_DEVICE_H

#include "rr_device.h"

#ifdef __cplusplus
extern "C" {
#endif

const rr_device *dp4_device(void);

#ifdef __cplusplus
}
#endif

#endif /* DP4_DEVICE_H */
