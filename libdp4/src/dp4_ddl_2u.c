#include "dp4_ddl_2u.h"

#include <string.h>

#include "dp4_ddl_2u_pass.h"
#include "dp4_esp_math.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on unit A, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr_a[] = {
    {0x00u, 0x5a7efa}, {0x01u, 0x5a7efa}, {0x02u, 0x7fffac}, {0x03u, 0x03ee00}, {0x04u, 0x03ee00},
    {0x05u, 0x07d600}, {0x06u, 0x0bbe00}, {0x07u, 0x0fa600}, {0x08u, 0x138e00}, {0x09u, 0x177600},
    {0x0au, 0x100000}, {0x0bu, 0x7fffac}, {0x0cu, 0x5a7efa}, {0x0du, 0x5a7efa}, {0x10u, 0x7fdf3b},
    {0x12u, 0x7fdf3b}, {0x13u, 0x0ccccc}, {0x14u, 0x7fdf3b}, {0x18u, 0x0ccccc}, {0x19u, 0x733333},
    {0x1au, 0xffff00}, {0x1bu, 0x000100}, {0x1cu, 0x039555}, {0x1du, 0x400000}, {0x34u, 0x000600},
    {0x7cu, 0x4ec000}, {0xb5u, 0x5a8279}, {0xb6u, 0x000100}, {0xb7u, 0xffff00},
};

/* The rest state the OS leaves on unit B, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr_b[] = {
    {0x02u, 0x7fffac}, {0x03u, 0x03ee00}, {0x04u, 0x03ee00}, {0x05u, 0x07d600}, {0x06u, 0x0bbe00},
    {0x07u, 0x0fa600}, {0x08u, 0x138e00}, {0x09u, 0x177600}, {0x0au, 0x100000}, {0x0bu, 0x7fffac},
    {0x0cu, 0x5a7efa}, {0x0du, 0x5a7efa}, {0x0eu, 0x400000}, {0x0fu, 0x400000}, {0x10u, 0x7fdf3b},
    {0x11u, 0x0ccccc}, {0x12u, 0x7fdf3b}, {0x14u, 0x7fdf3b}, {0x15u, 0x0ccccc}, {0x17u, 0x000001},
    {0x18u, 0x0ccccc}, {0x19u, 0x733333}, {0x1au, 0xffff00}, {0x1bu, 0x000100}, {0x1cu, 0x039555},
    {0x1du, 0x400000}, {0x34u, 0x000600}, {0x4fu, 0x000200}, {0x51u, 0x000500}, {0x53u, 0x000300},
    {0xb5u, 0x5a8279}, {0xb6u, 0x000100}, {0xb7u, 0xffff00},
};

/* One pass per unit per frame, in unit order. Every unit's HALT is latched on the same frame
 * clock, so a unit's SER2 pair is its partner's SER3 pair from the previous pass. The programs
 * never write the config's GPRs, so the config owns them. */
static void dp4_ddl_2u_chain(dp4_ddl_2u_state *state, const dp4_ddl_2u_config *config) {
  dp4_ddl_2u_pass_state *unit_a = &state->unit_a;
  dp4_ddl_2u_b_pass_state *unit_b = &state->unit_b;

  unit_a->gpr[0x1f] = config->delay_time_first;
  unit_a->gpr[0x33] = config->regen;
  unit_a->gpr[0x35] = config->regen_35;
  unit_a->gpr[0x0e] = config->damping;
  unit_a->gpr[0x0f] = config->damping_0f;
  unit_a->gpr[0x11] = config->mode_first;
  unit_a->gpr[0x15] = config->mode_third;
  unit_a->gpr[0x17] = config->loop_second;
  unit_a->ser2l = state->link[1][0];
  unit_a->ser2r = state->link[1][1];
  dp4_ddl_2u_pass(unit_a, state->delay_a);

  unit_b->gpr[0x7c] = config->wet;
  unit_b->gpr[0x7d] = config->dry;
  unit_b->gpr[0x1f] = config->delay_time_second;
  unit_b->gpr[0x01] = config->pan;
  unit_b->gpr[0x00] = config->pan_00;
  unit_b->gpr[0x13] = config->mode_second;
  unit_b->ser2l = state->link[0][0];
  unit_b->ser2r = state->link[0][1];
  dp4_ddl_2u_b_pass(unit_b, state->delay_b);
  dp4_tail_slots_5(unit_b, state->delay_b);

  state->link[0][0] = unit_a->ser3l;
  state->link[0][1] = unit_a->ser3r;
  state->link[1][0] = unit_b->ser3l;
  state->link[1][1] = unit_b->ser3r;
}

/* What the converters hear: the SER1 and SER3 pairs of the last unit of each pair, which is the
 * window of its own half of the pair, summed and saturated to Q15. */
static int32_t dp4_ddl_2u_clamp(int32_t sample) {
  return sample > 0x7fff ? 0x7fff : (sample < -0x8000 ? -0x8000 : sample);
}

static void dp4_ddl_2u_frame(dp4_ddl_2u_state *state, const dp4_ddl_2u_config *config,
                             const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  state->unit_a.ser0l = dp4_esp_sext16((uint32_t)in[0]);
  state->unit_a.ser0r = dp4_esp_sext16((uint32_t)in[1]);
  state->unit_b.ser0l = dp4_esp_sext16((uint32_t)in[0]);
  state->unit_b.ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_ddl_2u_chain(state, config);

  out[0] = dp4_ddl_2u_clamp((int32_t)state->unit_b.ser1l + (int32_t)state->unit_b.ser3l);
  out[1] = dp4_ddl_2u_clamp((int32_t)state->unit_b.ser1r + (int32_t)state->unit_b.ser3r);
}

void dp4_ddl_2u_state_init(dp4_ddl_2u_state *state, const dp4_ddl_2u_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr_a / sizeof k_rest_gpr_a[0]; index++) {
    state->unit_a.gpr[k_rest_gpr_a[index].gpr] = k_rest_gpr_a[index].word;
  }
  state->unit_a.gpr[0x1f] = config->delay_time_first;
  state->unit_a.gpr[0x33] = config->regen;
  state->unit_a.gpr[0x35] = config->regen_35;
  state->unit_a.gpr[0x0e] = config->damping;
  state->unit_a.gpr[0x0f] = config->damping_0f;
  state->unit_a.gpr[0x11] = config->mode_first;
  state->unit_a.gpr[0x15] = config->mode_third;
  state->unit_a.gpr[0x17] = config->loop_second;

  state->unit_a.dlength = 0xffffffu;
  state->unit_a.dbase = 0xffff00u;
  state->unit_a.sigreg = 0xffffffu;
  state->unit_a.memsiz = 0x0000ffu;
  for (unsigned index = 0; index < sizeof k_rest_gpr_b / sizeof k_rest_gpr_b[0]; index++) {
    state->unit_b.gpr[k_rest_gpr_b[index].gpr] = k_rest_gpr_b[index].word;
  }
  state->unit_b.gpr[0x7c] = config->wet;
  state->unit_b.gpr[0x7d] = config->dry;
  state->unit_b.gpr[0x1f] = config->delay_time_second;
  state->unit_b.gpr[0x01] = config->pan;
  state->unit_b.gpr[0x00] = config->pan_00;
  state->unit_b.gpr[0x13] = config->mode_second;

  state->unit_b.dlength = 0xffffffu;
  state->unit_b.dbase = 0xffff00u;
  state->unit_b.sigreg = 0xffffffu;
  state->unit_b.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(ddl_2u, dp4_ddl_2u_frame)
