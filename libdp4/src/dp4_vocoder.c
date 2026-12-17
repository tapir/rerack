#include "dp4_vocoder.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"
#include "dp4_vocoder_pass.h"

/* The rest state the OS leaves on unit A, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr_a[] = {
    {0x01u, 0x7fffff}, {0x02u, 0x800001}, {0x03u, 0xc03d44}, {0x04u, 0xc0484d}, {0x05u, 0xc04d27},
    {0x06u, 0xc05b0a}, {0x07u, 0xc06126}, {0x08u, 0xc0729f}, {0x09u, 0x001ea2}, {0x0au, 0x003e2d},
    {0x0bu, 0x002693}, {0x0cu, 0x004e4b}, {0x0du, 0x003093}, {0x0eu, 0x006292}, {0x0fu, 0xffe15d},
    {0x10u, 0xffc1d2}, {0x11u, 0xffd96c}, {0x12u, 0xffb1b4}, {0x13u, 0xffcf6d}, {0x14u, 0xff9d6d},
    {0x15u, 0x001ea2}, {0x16u, 0x002c1a}, {0x17u, 0x002693}, {0x18u, 0x003788}, {0x19u, 0x003093},
    {0x1au, 0x0045eb}, {0x1bu, 0xffe15d}, {0x1cu, 0xffd3e5}, {0x1du, 0xffd96c}, {0x1eu, 0xffc877},
    {0x1fu, 0xffcf6d}, {0x20u, 0xffba14}, {0x21u, 0x7fb520}, {0x22u, 0x7fa4be}, {0x23u, 0x7f9d41},
    {0x24u, 0x7f86e3}, {0x25u, 0x7f7c9a}, {0x26u, 0x7f5dae}, {0x27u, 0xdf299a}, {0x28u, 0xe038d3},
    {0x29u, 0x2be00c}, {0x2au, 0x2b051d}, {0x2bu, 0xa83fe8}, {0x2cu, 0xa9f5c4}, {0x2du, 0x4ea9ca},
    {0x2eu, 0x4c4d49},
};

/* The rest state the OS leaves on unit B, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr_b[] = {
    {0x01u, 0x800001}, {0x02u, 0x800001}, {0x03u, 0xc07a4e}, {0x04u, 0xc09048}, {0x05u, 0xc099f2},
    {0x06u, 0xc0b594}, {0x07u, 0xc0c1ba}, {0x08u, 0xc0e472}, {0x09u, 0x003d27}, {0x0au, 0x007c15},
    {0x0bu, 0x004cf9}, {0x0cu, 0x009c28}, {0x0du, 0x0060dd}, {0x0eu, 0x00c476}, {0x0fu, 0xffc2d8},
    {0x10u, 0xff83ea}, {0x11u, 0xffb306}, {0x12u, 0xff63d7}, {0x13u, 0xff9f23}, {0x14u, 0xff3b89},
    {0x15u, 0x003d27}, {0x16u, 0x005803}, {0x17u, 0x004cf9}, {0x18u, 0x006ec3}, {0x19u, 0x0060dd},
    {0x1au, 0x008b5a}, {0x1bu, 0xffc2d8}, {0x1cu, 0xffa7fc}, {0x1du, 0xffb306}, {0x1eu, 0xff913c},
    {0x1fu, 0xff9f23}, {0x20u, 0xff74a5}, {0x21u, 0x7f4f5f}, {0x22u, 0x7f2414}, {0x23u, 0x7f0fec},
    {0x24u, 0x7ed284}, {0x25u, 0x7eb5c0}, {0x26u, 0x7e5d8f}, {0x27u, 0xdf299a}, {0x28u, 0xe038d3},
    {0x29u, 0x2be00c}, {0x2au, 0x2b051d}, {0x2bu, 0xa83fe8}, {0x2cu, 0xa9f5c4}, {0x2du, 0x4ea9ca},
    {0x2eu, 0x4c4d49},
};

/* The rest state the OS leaves on unit C, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr_c[] = {
    {0x01u, 0x7fffff}, {0x02u, 0x800001}, {0x03u, 0xc0f3b4}, {0x04u, 0xc11f4f}, {0x05u, 0xc13276},
    {0x06u, 0xc1692a}, {0x07u, 0xc18130}, {0x08u, 0xc1c5c1}, {0x09u, 0x0079da}, {0x0au, 0x00f716},
    {0x0bu, 0x00993b}, {0x0cu, 0x01369a}, {0x0du, 0x00c098}, {0x0eu, 0x01863a}, {0x0fu, 0xff8625},
    {0x10u, 0xff08e9}, {0x11u, 0xff66c4}, {0x12u, 0xfec965}, {0x13u, 0xff3f67}, {0x14u, 0xfe79c5},
    {0x15u, 0x0079da}, {0x16u, 0x00af42}, {0x17u, 0x00993b}, {0x18u, 0x00dc4f}, {0x19u, 0x00c098},
    {0x1au, 0x0114ca}, {0x1bu, 0xff8625}, {0x1cu, 0xff50bd}, {0x1du, 0xff66c4}, {0x1eu, 0xff23b0},
    {0x1fu, 0xff3f67}, {0x20u, 0xfeeb35}, {0x21u, 0x7e3400}, {0x22u, 0x7db3d1}, {0x23u, 0x7d7715},
    {0x24u, 0x7cbabe}, {0x25u, 0x7c6113}, {0x26u, 0x7b49be}, {0x27u, 0xdf299a}, {0x28u, 0xe038d3},
    {0x29u, 0x2be00c}, {0x2au, 0x2b051d}, {0x2bu, 0xa83fe8}, {0x2cu, 0xa9f5c4}, {0x2du, 0x4ea9ca},
    {0x2eu, 0x4c4d49},
};

/* The rest state the OS leaves on unit D, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr_d[] = {
    {0x01u, 0x800001}, {0x02u, 0x800001}, {0x03u, 0xc1e3d7}, {0x04u, 0xc239aa}, {0x05u, 0xc25f4c},
    {0x06u, 0xc2ca8c}, {0x07u, 0xc2f988}, {0x08u, 0xc37f49}, {0x09u, 0x00f1eb}, {0x0au, 0x01e9e9},
    {0x0bu, 0x012fa6}, {0x0cu, 0x026682}, {0x0du, 0x017cc4}, {0x0eu, 0x0301f1}, {0x0fu, 0xff0e14},
    {0x10u, 0xfe1616}, {0x11u, 0xfed059}, {0x12u, 0xfd997d}, {0x13u, 0xfe833b}, {0x14u, 0xfcfe0e},
    {0x15u, 0x00f1eb}, {0x16u, 0x015b7f}, {0x17u, 0x012fa6}, {0x18u, 0x01b3df}, {0x19u, 0x017cc4},
    {0x1au, 0x02221f}, {0x1bu, 0xff0e14}, {0x1cu, 0xfea480}, {0x1du, 0xfed059}, {0x1eu, 0xfe4c20},
    {0x1fu, 0xfe833b}, {0x20u, 0xfddde0}, {0x21u, 0x7ac43b}, {0x22u, 0x7922d1}, {0x23u, 0x785aba},
    {0x24u, 0x75e7af}, {0x25u, 0x74ba9d}, {0x26u, 0x710a64}, {0x27u, 0xdf299a}, {0x28u, 0xe038d3},
    {0x29u, 0x2be00c}, {0x2au, 0x2b051d}, {0x2bu, 0xa83fe8}, {0x2cu, 0xa9f5c4}, {0x2du, 0x4ea9ca},
    {0x2eu, 0x4c4d49},
};

/* One pass per unit per frame, in unit order. Every unit's HALT is latched on the same frame
 * clock, so a unit's SER2 pair is its partner's SER3 pair from the previous pass. The programs
 * never write the config's GPRs, so the config owns them. */
static void dp4_vocoder_chain(dp4_vocoder_state *state, const dp4_vocoder_config *config) {
  dp4_vocoder_pass_state *unit_a = &state->unit_a;
  dp4_vocoder_b_pass_state *unit_b = &state->unit_b;
  dp4_vocoder_pass_state *unit_c = &state->unit_c;
  dp4_vocoder_b_pass_state *unit_d = &state->unit_d;

  unit_a->gpr[0x7c] = config->low_wet;
  unit_a->gpr[0x7d] = config->low_dry;
  unit_a->gpr[0xa1] = config->low_speech_gain;
  unit_a->gpr[0xa0] = config->low_sibilance_lev;
  unit_a->gpr[0xa2] = config->low_pre_emphasis;
  unit_a->gpr[0x6e] = config->low_response_time_6e;
  unit_a->gpr[0x6f] = config->low_response_time_6f;
  unit_a->gpr[0x70] = config->low_response_time_70;
  unit_a->gpr[0x71] = config->low_response_time_71;
  unit_a->ser2l = state->link[1][0];
  unit_a->ser2r = state->link[1][1];
  dp4_vocoder_pass(unit_a, state->delay_a);
  dp4_tail_slots_0(unit_a, state->delay_a);

  unit_b->gpr[0x7c] = config->mid1_wet;
  unit_b->gpr[0x7d] = config->mid1_dry;
  unit_b->gpr[0xa1] = config->mid1_speech_gain;
  unit_b->gpr[0xa0] = config->mid1_sibilance_lev;
  unit_b->gpr[0xa2] = config->mid1_pre_emphasis;
  unit_b->gpr[0x6e] = config->mid1_response_time_6e;
  unit_b->gpr[0x6f] = config->mid1_response_time_6f;
  unit_b->gpr[0x70] = config->mid1_response_time_70;
  unit_b->gpr[0x71] = config->mid1_response_time_71;
  unit_b->ser2l = state->link[0][0];
  unit_b->ser2r = state->link[0][1];
  dp4_vocoder_b_pass(unit_b, state->delay_b);
  dp4_tail_slots_3(unit_b, state->delay_b);

  unit_c->gpr[0x7c] = config->mid2_wet;
  unit_c->gpr[0x7d] = config->mid2_dry;
  unit_c->gpr[0xa1] = config->mid2_speech_gain;
  unit_c->gpr[0xa0] = config->mid2_sibilance_lev;
  unit_c->gpr[0xa2] = config->mid2_pre_emphasis;
  unit_c->gpr[0x6e] = config->mid2_response_time_6e;
  unit_c->gpr[0x6f] = config->mid2_response_time_6f;
  unit_c->gpr[0x70] = config->mid2_response_time_70;
  unit_c->gpr[0x71] = config->mid2_response_time_71;
  unit_c->ser2l = state->link[3][0];
  unit_c->ser2r = state->link[3][1];
  dp4_vocoder_pass(unit_c, state->delay_c);
  dp4_tail_slots_0(unit_c, state->delay_c);

  unit_d->gpr[0x7c] = config->high_wet;
  unit_d->gpr[0x7d] = config->high_dry;
  unit_d->gpr[0xa1] = config->high_speech_gain;
  unit_d->gpr[0xa0] = config->high_sibilance_lev;
  unit_d->gpr[0xa2] = config->high_pre_emphasis;
  unit_d->gpr[0x6e] = config->high_response_time_6e;
  unit_d->gpr[0x6f] = config->high_response_time_6f;
  unit_d->gpr[0x70] = config->high_response_time_70;
  unit_d->gpr[0x71] = config->high_response_time_71;
  unit_d->ser2l = state->link[2][0];
  unit_d->ser2r = state->link[2][1];
  dp4_vocoder_b_pass(unit_d, state->delay_d);
  dp4_tail_slots_3(unit_d, state->delay_d);

  state->link[0][0] = unit_a->ser3l;
  state->link[0][1] = unit_a->ser3r;
  state->link[1][0] = unit_b->ser3l;
  state->link[1][1] = unit_b->ser3r;
  state->link[2][0] = unit_c->ser3l;
  state->link[2][1] = unit_c->ser3r;
  state->link[3][0] = unit_d->ser3l;
  state->link[3][1] = unit_d->ser3r;
}

/* What the converters hear: the SER1 and SER3 pairs of the last unit of each pair, which is the
 * window of its own half of the pair, summed and saturated to Q15. */
static int32_t dp4_vocoder_clamp(int32_t sample) {
  return sample > 0x7fff ? 0x7fff : (sample < -0x8000 ? -0x8000 : sample);
}

static void dp4_vocoder_frame(dp4_vocoder_state *state, const dp4_vocoder_config *config,
                              const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  state->unit_a.ser0l = dp4_esp_sext16((uint32_t)in[0]);
  state->unit_a.ser0r = dp4_esp_sext16((uint32_t)in[1]);
  state->unit_b.ser0l = dp4_esp_sext16((uint32_t)in[0]);
  state->unit_b.ser0r = dp4_esp_sext16((uint32_t)in[1]);
  state->unit_c.ser0l = dp4_esp_sext16((uint32_t)in[0]);
  state->unit_c.ser0r = dp4_esp_sext16((uint32_t)in[1]);
  state->unit_d.ser0l = dp4_esp_sext16((uint32_t)in[0]);
  state->unit_d.ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_vocoder_chain(state, config);

  out[0] = dp4_vocoder_clamp((int32_t)state->unit_b.ser1l + (int32_t)state->unit_d.ser1l +
                             (int32_t)state->unit_b.ser3l + (int32_t)state->unit_d.ser3l);
  out[1] = dp4_vocoder_clamp((int32_t)state->unit_b.ser1r + (int32_t)state->unit_d.ser1r +
                             (int32_t)state->unit_b.ser3r + (int32_t)state->unit_d.ser3r);
}

void dp4_vocoder_state_init(dp4_vocoder_state *state, const dp4_vocoder_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr_a / sizeof k_rest_gpr_a[0]; index++) {
    state->unit_a.gpr[k_rest_gpr_a[index].gpr] = k_rest_gpr_a[index].word;
  }
  state->unit_a.gpr[0x7c] = config->low_wet;
  state->unit_a.gpr[0x7d] = config->low_dry;
  state->unit_a.gpr[0xa1] = config->low_speech_gain;
  state->unit_a.gpr[0xa0] = config->low_sibilance_lev;
  state->unit_a.gpr[0xa2] = config->low_pre_emphasis;
  state->unit_a.gpr[0x6e] = config->low_response_time_6e;
  state->unit_a.gpr[0x6f] = config->low_response_time_6f;
  state->unit_a.gpr[0x70] = config->low_response_time_70;
  state->unit_a.gpr[0x71] = config->low_response_time_71;

  state->unit_a.dlength = 0xffffffu;
  state->unit_a.dbase = 0xffff00u;
  state->unit_a.sigreg = 0xffffffu;
  state->unit_a.memsiz = 0x0000ffu;
  for (unsigned index = 0; index < sizeof k_rest_gpr_b / sizeof k_rest_gpr_b[0]; index++) {
    state->unit_b.gpr[k_rest_gpr_b[index].gpr] = k_rest_gpr_b[index].word;
  }
  state->unit_b.gpr[0x7c] = config->mid1_wet;
  state->unit_b.gpr[0x7d] = config->mid1_dry;
  state->unit_b.gpr[0xa1] = config->mid1_speech_gain;
  state->unit_b.gpr[0xa0] = config->mid1_sibilance_lev;
  state->unit_b.gpr[0xa2] = config->mid1_pre_emphasis;
  state->unit_b.gpr[0x6e] = config->mid1_response_time_6e;
  state->unit_b.gpr[0x6f] = config->mid1_response_time_6f;
  state->unit_b.gpr[0x70] = config->mid1_response_time_70;
  state->unit_b.gpr[0x71] = config->mid1_response_time_71;

  state->unit_b.dlength = 0xffffffu;
  state->unit_b.dbase = 0xffff00u;
  state->unit_b.sigreg = 0xffffffu;
  state->unit_b.memsiz = 0x0000ffu;
  for (unsigned index = 0; index < sizeof k_rest_gpr_c / sizeof k_rest_gpr_c[0]; index++) {
    state->unit_c.gpr[k_rest_gpr_c[index].gpr] = k_rest_gpr_c[index].word;
  }
  state->unit_c.gpr[0x7c] = config->mid2_wet;
  state->unit_c.gpr[0x7d] = config->mid2_dry;
  state->unit_c.gpr[0xa1] = config->mid2_speech_gain;
  state->unit_c.gpr[0xa0] = config->mid2_sibilance_lev;
  state->unit_c.gpr[0xa2] = config->mid2_pre_emphasis;
  state->unit_c.gpr[0x6e] = config->mid2_response_time_6e;
  state->unit_c.gpr[0x6f] = config->mid2_response_time_6f;
  state->unit_c.gpr[0x70] = config->mid2_response_time_70;
  state->unit_c.gpr[0x71] = config->mid2_response_time_71;

  state->unit_c.dlength = 0xffffffu;
  state->unit_c.dbase = 0xffff00u;
  state->unit_c.sigreg = 0xffffffu;
  state->unit_c.memsiz = 0x0000ffu;
  for (unsigned index = 0; index < sizeof k_rest_gpr_d / sizeof k_rest_gpr_d[0]; index++) {
    state->unit_d.gpr[k_rest_gpr_d[index].gpr] = k_rest_gpr_d[index].word;
  }
  state->unit_d.gpr[0x7c] = config->high_wet;
  state->unit_d.gpr[0x7d] = config->high_dry;
  state->unit_d.gpr[0xa1] = config->high_speech_gain;
  state->unit_d.gpr[0xa0] = config->high_sibilance_lev;
  state->unit_d.gpr[0xa2] = config->high_pre_emphasis;
  state->unit_d.gpr[0x6e] = config->high_response_time_6e;
  state->unit_d.gpr[0x6f] = config->high_response_time_6f;
  state->unit_d.gpr[0x70] = config->high_response_time_70;
  state->unit_d.gpr[0x71] = config->high_response_time_71;

  state->unit_d.dlength = 0xffffffu;
  state->unit_d.dbase = 0xffff00u;
  state->unit_d.sigreg = 0xffffffu;
  state->unit_d.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(vocoder, dp4_vocoder_frame)
