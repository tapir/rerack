/* One recorded TMS32010 case: the inputs the recorder puts in the core and the
 * words it reads back. Little-endian in the fixture; 30 bytes. */
#ifndef H35K_TMS32010_H
#define H35K_TMS32010_H

#include <stdint.h>

#include "h35k_fixture.h"

#define H35K_TMS_RECORD_SIZE 30u

enum h35k_tms_instruction {
  H35K_TMS_LAC = 1,
  H35K_TMS_ADD,
  H35K_TMS_SUB,
  H35K_TMS_ADDS,
  H35K_TMS_SUBS,
  H35K_TMS_ADDH,
  H35K_TMS_SUBH,
  H35K_TMS_SACH,
  H35K_TMS_SACL,
  H35K_TMS_MPY,
  H35K_TMS_APAC,
  H35K_TMS_SPAC,
  H35K_TMS_LTA,
  H35K_TMS_LTD,
  H35K_TMS_ZALH,
  H35K_TMS_SUBC,
  H35K_TMS_ABS,
  H35K_TMS_COUNT
};

/* Bit 0 is the OV flag on entry and bit 1 the OV flag after the instruction. */
enum { H35K_TMS_FLAG_OV_IN = 1u, H35K_TMS_FLAG_OV_OUT = 2u };

typedef struct {
  uint16_t instruction;
  uint8_t ovm;
  uint8_t shift;
  int32_t acc_in;
  int32_t p_in;
  int32_t acc_out;
  int32_t p_out;
  int16_t t_in;
  int16_t word;
  uint16_t data_out;
  uint16_t flags;
  int16_t t_out;
} h35k_tms_record;

static inline void h35k_tms_put_u16(unsigned char *p, uint16_t value) {
  p[0] = (unsigned char)(value & 0xFFu);
  p[1] = (unsigned char)(value >> 8);
}

static inline void h35k_tms_put_u32(unsigned char *p, uint32_t value) {
  p[0] = (unsigned char)(value & 0xFFu);
  p[1] = (unsigned char)((value >> 8) & 0xFFu);
  p[2] = (unsigned char)((value >> 16) & 0xFFu);
  p[3] = (unsigned char)((value >> 24) & 0xFFu);
}

static inline uint16_t h35k_tms_get_u16(const unsigned char *p) {
  return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

static inline uint32_t h35k_tms_get_u32(const unsigned char *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void h35k_tms_encode(unsigned char *p, const h35k_tms_record *r) {
  h35k_tms_put_u16(p + 0, r->instruction);
  p[2] = r->ovm;
  p[3] = r->shift;
  h35k_tms_put_u32(p + 4, (uint32_t)r->acc_in);
  h35k_tms_put_u32(p + 8, (uint32_t)r->p_in);
  h35k_tms_put_u32(p + 12, (uint32_t)r->acc_out);
  h35k_tms_put_u32(p + 16, (uint32_t)r->p_out);
  h35k_tms_put_u16(p + 20, (uint16_t)r->t_in);
  h35k_tms_put_u16(p + 22, (uint16_t)r->word);
  h35k_tms_put_u16(p + 24, r->data_out);
  h35k_tms_put_u16(p + 26, r->flags);
  h35k_tms_put_u16(p + 28, (uint16_t)r->t_out);
}

static inline void h35k_tms_decode(const unsigned char *p, h35k_tms_record *r) {
  r->instruction = h35k_tms_get_u16(p + 0);
  r->ovm = p[2];
  r->shift = p[3];
  r->acc_in = (int32_t)h35k_tms_get_u32(p + 4);
  r->p_in = (int32_t)h35k_tms_get_u32(p + 8);
  r->acc_out = (int32_t)h35k_tms_get_u32(p + 12);
  r->p_out = (int32_t)h35k_tms_get_u32(p + 16);
  r->t_in = (int16_t)h35k_tms_get_u16(p + 20);
  r->word = (int16_t)h35k_tms_get_u16(p + 22);
  r->data_out = h35k_tms_get_u16(p + 24);
  r->flags = h35k_tms_get_u16(p + 26);
  r->t_out = (int16_t)h35k_tms_get_u16(p + 28);
}

/* Compares every record of the fixture's TMS32010 section with the helpers in
 * h35k_dsp_math.h; returns the records that agree and sets the failures. */
unsigned check_tms32010(const h35k_fixture *fixture, unsigned *failures);

#endif /* H35K_TMS32010_H */
