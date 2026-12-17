#ifndef DP4_ESP_CORE_H
#define DP4_ESP_CORE_H

#include "dp4_esp_math.h"
#include "dp4_esp_state.h"

typedef struct dp4_esp_ram_cycle {
  uint32_t address;
  uint8_t cycle; /* 0 read, 1 write, 2 dump */
  uint8_t io;
} dp4_esp_ram_cycle;

static inline int64_t dp4_esp_sext48(uint64_t bits) {
  uint64_t const low = bits & UINT64_C(0xffffffffffff);
  return (int64_t)low - (low < UINT64_C(0x800000000000) ? 0 : INT64_C(0x1000000000000));
}

/* Preserve both the raw sign and the 24-bit sign without a signed shift. */
static inline int32_t dp4_esp_asr(int32_t value) {
  uint32_t const bits = (uint32_t)value;
  return (int32_t)((bits >> 1) | (bits & 0x80000000u) | (bits & 0x00800000u));
}

/* A set N flag sign-extends the CCR/CMR operand above bit 23. */
static inline int32_t dp4_esp_cc_word(uint8_t flags) {
  if ((flags & DP4_ESP_CC_N) == 0u) {
    return (int32_t)flags * 65536;
  }
  return ((int32_t)flags - 256) * 65536;
}

static inline int32_t dp4_esp_read_macl(const dp4_esp_state *st) {
  if (st->mac_overflow != 0u) {
    return st->mac < 0 ? 0 : 0x00ffffff;
  }
  return (int32_t)((uint64_t)st->mac & 0x00ffffffu);
}

static inline int32_t dp4_esp_read_mach(const dp4_esp_state *st) {
  dp4_esp_mac const mac = {st->mac, st->mac_overflow};
  return (int32_t)dp4_esp_mach(mac);
}

static inline void dp4_esp_write_memsiz(dp4_esp_state *st, uint32_t value) {
  st->memsiz = dp4_esp_word(value);
  st->dbase &= dp4_esp_memsiz_decode(st->memsiz).mask;
}

/* If a third word arrives before a store, the oldest one is lost. */
static inline void dp4_esp_dol_push(dp4_esp_state *st, int32_t value) {
  int16_t const word = dp4_esp_sext16(dp4_esp_dol((uint32_t)value));
  if (st->dol_count >= 2u) {
    st->dol[0] = st->dol[1];
    st->dol[1] = word;
  } else {
    st->dol[st->dol_count] = word;
    st->dol_count = (uint8_t)(st->dol_count + 1u);
  }
}

/* Cycle N-2 lands in DIL, unless it was a write. The reference core stubs I/O. */
static inline void dp4_esp_ram_fetch(dp4_esp_state *st, dp4_esp_ram_cycle cyc,
                                     const int16_t *delay) {
  if (cyc.cycle == 1u) {
    return;
  }
  st->dil = cyc.io != 0u ? 0 : delay[cyc.address & 0xffffu];
}

/* Cycle N-1 stores the oldest DOL word on writes and consumes it on writes or dumps. */
static inline void dp4_esp_ram_finish(dp4_esp_state *st, dp4_esp_ram_cycle cyc, int16_t *delay) {
  if (cyc.cycle == 0u) {
    return;
  }
  if ((cyc.cycle == 1u) && (cyc.io == 0u)) {
    delay[cyc.address & 0xffffu] = st->dol[0];
  }
  /* An empty FIFO still drives the last word on a write. */
  if (st->dol_count == 2u) {
    st->dol[0] = st->dol[1];
  }
  if (st->dol_count > 0u) {
    st->dol_count = (uint8_t)(st->dol_count - 1u);
  }
}

#endif /* DP4_ESP_CORE_H */
