#ifndef R4K_DVR2_TRANSPORT_H
#define R4K_DVR2_TRANSPORT_H

#include <stdbool.h>
#include <stdint.h>

#include "r4k_dvr2_internal.h"

enum { R4K_DVR2_STAGING = 0x41, R4K_DVR2_STAGING_WORDS = 0x17 };

typedef struct {
  uint32_t buffer[R4K_DVR2_STAGING_WORDS];
  uint32_t destination;
  bool pending;
} r4k_dvr2_transport;

/* Deliver staged block writes to their final X, Y or P addresses. */
static inline bool r4k_dvr2_transport_write(r4k_dvr2_transport *bus, int space, uint32_t address,
                                            uint32_t word, r4k_dvr2_emit write, void *context) {
  if (space != 0) {
    write(context, space, address, word);
    return true;
  }
  if (address >= R4K_DVR2_STAGING && address < R4K_DVR2_STAGING + R4K_DVR2_STAGING_WORDS) {
    bus->buffer[address - R4K_DVR2_STAGING] = word;
    return true;
  }
  if (address == 4) {
    bus->destination = word;
    bus->pending = true;
    return true;
  }
  if (address != 5) {
    write(context, space, address, word);
    return true;
  }
  switch (word) {
  case 0x110:
    space = 0;
    break;
  case 0x120:
    space = 1;
    break;
  case 0x300:
    space = 2;
    break;
  default:
    return false;
  }
  const uint32_t count = bus->buffer[1];
  const uint32_t limit = space == 2 ? 0x1000 : 0x200000;
  if (!bus->pending || count == 0 || count >= R4K_DVR2_STAGING_WORDS || bus->destination >= limit ||
      count > limit - bus->destination) {
    return false;
  }
  bus->pending = false;
  write(context, space, bus->destination, bus->buffer[0]);
  for (uint32_t i = 1; i < count; ++i) {
    write(context, space, bus->destination + i, bus->buffer[i + 1]);
  }
  return true;
}

#endif
