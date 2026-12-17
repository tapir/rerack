/* The Intellifex LTD's device metadata: configurations, knobs, pages and
 * value conversions. */
#ifndef IFX_DEVICE_H
#define IFX_DEVICE_H

#include "rr_device.h"

enum { IFX_UNITY_LEVEL = 46 };

#ifdef __cplusplus
extern "C" {
#endif

const rr_device *ifx_device(void);

#ifdef __cplusplus
}
#endif

#endif /* IFX_DEVICE_H */
