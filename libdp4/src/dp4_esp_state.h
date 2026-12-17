#ifndef DP4_ESP_STATE_H
#define DP4_ESP_STATE_H

#include <stdint.h>

typedef struct dp4_esp_state {
  int32_t gpr[0xc0]; /* sign-extended 24-bit words */
  int16_t ser0l, ser0r, ser1l, ser1r, ser2l, ser2r, ser3l, ser3r;
  int64_t mac;
  uint8_t mac_overflow;
  uint8_t ccr;
  uint8_t cmr;
  uint32_t sigreg;
  uint32_t dlength, abase, bbase, dbase;
  uint32_t memsiz;
  int16_t dil;
  int16_t dol[2]; /* oldest first */
  uint8_t dol_count;
  /* The last slot's writes and the last two RAM cycles finish next pass. */
  uint8_t alu_write_result;
  int32_t alu_a_value, alu_b_value;
  uint8_t mac_write_result;
  int32_t mac_c_value, mac_d_value;
  uint32_t ram_address, ram_address_prev;
  uint8_t ram_cycle, ram_cycle_prev;
  uint8_t ram_io, ram_io_prev;
} dp4_esp_state;

#endif /* DP4_ESP_STATE_H */
