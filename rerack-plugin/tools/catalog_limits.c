#include <rr_registry.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

_Static_assert(RR_DEVICE_ABI == 6, "Check the host against the new device interface");

int main(void) {
  int widest = 0;
  const int count = (int)(sizeof rr_devices / sizeof rr_devices[0]);
  for (int unit = 0; unit < count; ++unit) {
    const rr_device *d = rr_devices[unit]();
    if (!d || !d->deviceRate || !d->effects || !d->name || !d->format || !d->formatShort ||
        !d->channels || !d->parse || !d->value || !d->milliseconds || !d->syncKind || !d->blend ||
        d->resolutionBits < 1 || d->effectCount < 1 || d->effectCount - 1 > INT16_MAX ||
        unit > INT8_MAX) {
      fprintf(stderr, "Invalid catalog at device %d\n", unit);
      return EXIT_FAILURE;
    }
    for (int i = 0; i < d->effectCount; ++i) {
      const rr_effect *effect = &d->effects[i];
      if (rr_family_index(effect->family) < 0) {
        fprintf(stderr, "%s: invalid category at effect %d\n", d->name, i);
        return EXIT_FAILURE;
      }
      const rr_engine *engine = effect->engine;
      if (!d->channels(i, NULL, (unsigned)d->deviceRate(48000.0)) ||
          !effect->knobs || !engine || !engine->bytes || !engine->configure ||
          !engine->reset || !engine->copy || !engine->process || !engine->sleepFrames ||
          effect->knobCount < 1 || effect->knobCount - 1 > UINT8_MAX) {
        fprintf(stderr, "%s: invalid engine or knob count at effect %d\n", d->name, i);
        return EXIT_FAILURE;
      }
      if (widest < effect->knobCount)
        widest = effect->knobCount;
    }
  }
  printf("#pragma once\n#define RR_DEVICE_COUNT %d\n#define RR_MAX_KNOBS %d\n", count,
         widest);
  return EXIT_SUCCESS;
}
