/* Checks the TMS32010 helpers against the oracle fixture recorded from the
 * co-simulation's MAME core. Prints the first five mismatches. */
#include "h35k_tms32010.h"

#include "h35k_dsp_math.h"
#include "h35k_fixture.h"

#include <stdarg.h>
#include <stdio.h>

static unsigned tms_failures;
static unsigned tms_shown;

static void __attribute__((format(printf, 1, 2))) tms_detail(const char *format, ...) {
  va_list args;
  if (tms_shown >= 5u) {
    return;
  }
  tms_shown++;
  fputs("     ", stdout);
  va_start(args, format);
  vprintf(format, args);
  va_end(args);
  putchar('\n');
}

static const char *const k_names[] = {"?",    "LAC",  "ADD",  "SUB",  "ADDS", "SUBS",
                                      "ADDH", "SUBH", "SACH", "SACL", "MPY",  "APAC",
                                      "SPAC", "LTA",  "LTD",  "ZALH", "SUBC", "ABS"};

static unsigned check_record(const h35k_tms_record *r, uint32_t index) {
  int32_t want_acc = r->acc_in;
  int32_t want_p = r->p_in;
  int16_t want_t = r->t_in;
  uint16_t want_data = (uint16_t)r->word;
  uint8_t ov = (r->flags & H35K_TMS_FLAG_OV_IN) != 0u ? 1u : 0u;

  switch (r->instruction) {
  case H35K_TMS_LAC:
    want_acc = h35k_acc_from_q15(r->word, r->shift);
    break;
  case H35K_TMS_ADD:
    want_acc =
        h35k_add_bits_ov(r->acc_in, (uint32_t)h35k_acc_from_q15(r->word, r->shift), r->ovm, &ov);
    break;
  case H35K_TMS_SUB:
    want_acc =
        h35k_sub_bits_ov(r->acc_in, (uint32_t)h35k_acc_from_q15(r->word, r->shift), r->ovm, &ov);
    break;
  case H35K_TMS_ADDS:
    want_acc = h35k_add_bits_ov(r->acc_in, (uint32_t)(uint16_t)r->word, r->ovm, &ov);
    break;
  case H35K_TMS_SUBS:
    want_acc = h35k_sub_bits_ov(r->acc_in, (uint32_t)(uint16_t)r->word, r->ovm, &ov);
    break;
  case H35K_TMS_ADDH:
    want_acc = h35k_add_high_ov(r->acc_in, r->word, r->ovm, &ov);
    break;
  case H35K_TMS_SUBH:
    want_acc = h35k_sub_bits_ov(r->acc_in, (uint32_t)h35k_acc_from_high(r->word), r->ovm, &ov);
    break;
  case H35K_TMS_SACH:
    want_data = (uint16_t)h35k_q15_from_acc(r->acc_in, r->shift);
    break;
  case H35K_TMS_SACL:
    want_data = (uint16_t)h35k_low16(r->acc_in);
    break;
  case H35K_TMS_MPY:
    want_p = h35k_mul16(r->t_in, r->word);
    break;
  case H35K_TMS_APAC:
  case H35K_TMS_LTA:
  case H35K_TMS_LTD:
    want_acc = h35k_add_bits_ov(r->acc_in, (uint32_t)r->p_in, r->ovm, &ov);
    if (r->instruction == H35K_TMS_LTA || r->instruction == H35K_TMS_LTD) {
      want_t = r->word;
    }
    break;
  case H35K_TMS_SPAC:
    want_acc = h35k_sub_bits_ov(r->acc_in, (uint32_t)r->p_in, r->ovm, &ov);
    break;
  case H35K_TMS_ZALH:
    want_acc = h35k_acc_from_high(r->word);
    break;
  case H35K_TMS_SUBC:
    want_acc = h35k_div_step_ov(r->acc_in, r->word, &ov);
    break;
  case H35K_TMS_ABS:
    want_acc = r->ovm != 0 ? h35k_sat_abs32(r->acc_in) : h35k_wrap_abs32(r->acc_in);
    break;
  default:
    tms_detail("record %u has unknown instruction %u", index, r->instruction);
    tms_failures++;
    return 0;
  }

  if (r->acc_out != want_acc) {
    tms_detail("%s case %u: ACC %08X, helper %08X", k_names[r->instruction], index,
               (unsigned)r->acc_out, (unsigned)want_acc);
    tms_failures++;
    return 0;
  }
  if (r->p_out != want_p) {
    tms_detail("%s case %u: P %08X, helper %08X", k_names[r->instruction], index,
               (unsigned)r->p_out, (unsigned)want_p);
    tms_failures++;
    return 0;
  }
  if (r->t_out != want_t) {
    tms_detail("%s case %u: T %04X, helper %04X", k_names[r->instruction], index,
               (unsigned)(uint16_t)r->t_out, (unsigned)(uint16_t)want_t);
    tms_failures++;
    return 0;
  }
  if (r->data_out != want_data) {
    tms_detail("%s case %u: data %04X, helper %04X", k_names[r->instruction], index,
               (unsigned)r->data_out, (unsigned)want_data);
    tms_failures++;
    return 0;
  }
  if (((r->flags & H35K_TMS_FLAG_OV_OUT) != 0u) != ((ov & 1u) != 0u)) {
    tms_detail("%s case %u: OV out %u, helper %u", k_names[r->instruction], index,
               (r->flags & H35K_TMS_FLAG_OV_OUT) != 0u, (ov & 1u) != 0u);
    tms_failures++;
    return 0;
  }
  return 1;
}

static void check_definition(const char *what, int ok) {
  if (!ok) {
    tms_detail("%s", what);
    tms_failures++;
  }
}

static void check_remaining_helpers(void) {
  check_definition("h35k_s32 does not map the sign bit",
                   h35k_s32(0x80000000u) == H35K_DSP_ACC_MIN && h35k_s32(0xFFFFFFFFu) == -1);
  check_definition("h35k_s16 does not map the sign bit",
                   h35k_s16(0x8000u) == (int16_t)-32768 && h35k_s16(0xFFFFu) == -1);
}

unsigned check_tms32010(const h35k_fixture *fixture, unsigned *failures) {
  unsigned compared = 0;
  tms_failures = 0;
  tms_shown = 0;
  check_remaining_helpers();
  uint32_t count = 0;
  uint32_t size = 0;
  const void *records = h35k_fixture_records(fixture, H35K_FIX_TMS, &count, &size);
  if (records == NULL || count == 0u || size != H35K_TMS_RECORD_SIZE) {
    tms_detail("the fixture holds no usable TMS32010 records");
    tms_failures++;
    return 0;
  }
  for (uint32_t i = 0; i < count; i++) {
    h35k_tms_record record;
    h35k_tms_decode((const unsigned char *)records + (size_t)size * i, &record);
    if (check_record(&record, i)) {
      compared++;
    }
  }
  if (tms_failures != 0u) {
    printf("     %u of %u TMS32010 cases disagree with the oracle\n", tms_failures, count);
  }
  if (failures != NULL) {
    *failures = tms_failures;
  }
  return compared;
}
