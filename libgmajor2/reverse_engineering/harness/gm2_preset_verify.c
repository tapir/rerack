/* Ask the firmware about every factory preset: its applied routing and tap time,
 * and the descriptor window of every stored block word.
 *
 * Per preset the harness boots a fresh image, stubs the flash loader (it reads a
 * port the harness has no model for) and puts the ROM record in the RAM record
 * area the device runs at X:0x099AFF, then applies it with P:0x0836B9, the recall
 * callback, and reports the routing and tap words that leaves live. It then
 * presents every block as the preset's subtype selects it and calls P:0x0832CB,
 * which returns the live word at X:0x099B36 + 16*algorithm + index clamped into
 * the window of the descriptor entry the block's table holds: a stored word the
 * firmware would clamp comes back changed.
 *
 * It also runs the routing rebuild P:0x09790E for each mode on one preset and
 * reports the routing words the mode stages (X:0x098729, four distinct sets) and
 * a digest of the audio chain that rebuild assembles (Y:0x033D, one set for all
 * four modes).
 *
 * Usage: gm2_preset_verify [PREFIX]   one line per finding, then a summary.
 */
#include <dsp56300.h>

#include <stdio.h>

#include "gm2_emu.h"

#define PRESET_BANK 0x088001u /* the first of the 100 records, after the bank word */
#define PRESET_WORDS 167u
#define PRESET_COUNT 100u
#define RECORD_RAM 0x099AFFu /* X: where the device keeps the record it runs */
#define RECORD_FIRST_BLOCK 55u
#define RECORD_TAP_WORD 54u /* the preset's tap time in milliseconds */
#define LOADER 0x08E888u    /* copies a record from the flash port into RECORD_RAM */
#define RECALL 0x0836B9u    /* the descriptor callback that applies a record */
#define CLAMP 0x0832CBu
#define LIVE_ROUTING 0x099A6Cu /* the routing the recall leaves live */
#define LIVE_TAP 0x099A6Bu
#define ALGORITHMS 7u
#define ROUTING_APPLY 0x08E1F1u /* builds the mode's chain message list */
#define ROUTING_QUEUE 0x0980u   /* X: the 64-word command ring it fills */
#define ROUTING_MASK 0x09981Fu  /* X: one enable mask per routing */
#define ROUTING_REBUILD 0x09790Eu /* stages the mode's routing words, rebuilds the chain */
#define ROUTING_WORDS 0x098729u   /* X: the 15 words P:0x09774A fills, one set per mode */
#define ROUTING_WORD_COUNT 15u
#define CHAIN_TEXT 0x033Du /* Y: the audio chain's head and the task records it links */
#define CHAIN_WORDS 0x0203u /* up to Y:0x053F */
#define JOB_RECORD 0x01FCu   /* X: the list record P:0x0001CD runs */
#define JOB_PARAMS 0x01F6u   /* X: {src 0x098727, dst 0x0326, count, snap, step} */
#define SMOOTH 0x0001FDu     /* the one-pole the record names */
#define MIX_COEF 0x0326u     /* Y: the master task's coefficient table */
#define MIX_COEF_COUNT 20u   /* the job's count: 0x098727..0x09873A */

/* The chain itself is the image's own data, Y:0x0326..0x05DC from P:0x080158: the
 * master mixer record at Y:0x033D, seven copy records of four words at
 * Y:0x0344..0x035F, then one record per block. P:0x0978FF only patches the chain
 * end at Y:0x0343 and each block's slot words, so the copy list below is what the
 * firmware runs, not a build-time guess. */
#define CHAIN_TEMPLATE 0x033Du
#define CHAIN_END_SLOT 0x0343u
#define COPY_FIRST 0x0344u
#define COPY_RECORDS 7u
#define COPY_WORDS 4u
#define SLOT_QUERY 0x097B09u /* the algorithm's input slot, in Y:0x0342 */
#define SLOT_RESULT 0x0342u
/* The output mixer's own record fields: feed, coefficients, taps, extra taps, out. */
/* The dispatcher P:0x000119 enters a record with r6 = record + 1 and
 * r0 = Y:(record + 1), so the mixer's formula ignores the record start. */
#define MIX_ENTRY_R6 0x033Eu
#define MIX_FEED 0x01D8u
#define MIX_TAP_BASE 0x0326u  /* Y: the coefficient table, c0 first */
#define MIX_TAP_COUNT 20u
#define MIX_RETURN 0x0600u    /* a record in Y whose code is the rts stub */
#define MIXER 0x000499u       /* the output mixer's code */
#define LEVEL_CODE 0x083400u  /* the level callback that stages c0, c1 and c17/c18 */
#define OUT_LEVEL 0x097994u   /* the out-level helper that stages c19 */
#define MIX_FEED_FIELD 0x033Eu
#define MIX_COEF_FIELD 0x033Fu
#define MIX_TAP_FIELD 0x0340u
#define MIX_EXTRA_FIELD 0x0341u
#define MIX_OUT_FIELD 0x0342u

/* The routing's only consumer: P:0x0001FD walks the twenty words
 * X:0x098727..X:0x09873A into the master task's table Y:0x0326..Y:0x0339, so a
 * word only reaches the mixer when its staged twin is non-zero. */
static int routing_job(gm2_emu *emu, const char *prefix) {
  for (unsigned run = 0; run < 200u; run++) {
    gm2_set_reg(emu, DSP56300_REG_R0, JOB_PARAMS);
    gm2_set_reg(emu, DSP56300_REG_R7, GM2_DEVICE_STACK);
    if (gm2_call(emu, SMOOTH, 400000, NULL) != GM2_CALL_OK) {
      fprintf(stderr, "%s: P:0x%06X did not return\n", prefix, SMOOTH);
      return -1;
    }
  }
  if (gm2_read(emu, GM2_X, JOB_RECORD + 2u) != JOB_PARAMS ||
      gm2_read(emu, GM2_X, JOB_RECORD + 3u) != SMOOTH) {
    fprintf(stderr, "%s: the job record X:0x%06X is not the routing smoothing job\n", prefix,
            JOB_RECORD);
    return -1;
  }
  for (uint32_t i = 0; i < ROUTING_WORD_COUNT; i++) {
    const uint32_t staged = gm2_read(emu, GM2_X, ROUTING_WORDS + i);
    const uint32_t live = gm2_read(emu, GM2_Y, MIX_COEF + 2u + i);
    if ((staged == 0u) != (live == 0u)) {
      fprintf(stderr, "%s: staged X:0x%06X = 0x%06X but its mixer word is 0x%06X\n", prefix,
              ROUTING_WORDS + i, staged, live);
      return -1;
    }
  }
  return 0;
}

/* The chain's task records, which the four modes must not change: a rolling sum
 * over the linked records and the buffer pointers they carry. */
// cppcheck-suppress constParameterPointer -- gm2_read takes the writable handle
static uint32_t chain_digest(gm2_emu *emu) {
  uint32_t digest = 0;
  for (uint32_t i = 0; i < CHAIN_WORDS; i++) {
    digest = (digest << 1) ^ (digest >> 23) ^ gm2_read(emu, GM2_Y, CHAIN_TEXT + i);
    digest &= 0xFFFFFFu;
  }
  return digest;
}

/* One fresh image per mode, the first preset recalled, then P:0x09790E as the
 * recall and the preset-load path call it. */
static int routing_chain(const char *prefix) {
  for (uint32_t routing = 0; routing < 4u; routing++) {
    gm2_emu *emu = gm2_create();
    if (emu == NULL || gm2_load_application(emu, "reverse_engineering/firmware", 0) != 0 ||
        gm2_apply_init_table(emu) < 0) {
      fprintf(stderr, "%s: cannot boot the image\n", prefix);
      gm2_destroy(emu);
      return -1;
    }
    gm2_reset_regs(emu);
    if (gm2_install_rate(emu, 48000) != 0) {
      gm2_destroy(emu);
      return -1;
    }
    const uint32_t loader[3] = {0x56F400u, 0x000001u, 0x00000Cu}; /* move #1,a; rts */
    gm2_write_run(emu, GM2_P, LOADER, loader, 3);
    uint32_t record[PRESET_WORDS];
    for (uint32_t i = 0; i < PRESET_WORDS; i++) {
      record[i] = gm2_read(emu, GM2_P, PRESET_BANK + i);
    }
    gm2_write_run(emu, GM2_X, RECORD_RAM, record, PRESET_WORDS);
    gm2_set_reg(emu, DSP56300_REG_A1, 1);
    gm2_set_reg(emu, DSP56300_REG_R7, GM2_DEVICE_STACK);
    if (gm2_call(emu, RECALL, 40000000, NULL) != GM2_CALL_OK) {
      fprintf(stderr, "%s: the recall did not return\n", prefix);
      gm2_destroy(emu);
      return -1;
    }
    gm2_set_reg(emu, DSP56300_REG_A1, routing);
    gm2_set_reg(emu, DSP56300_REG_R7, GM2_DEVICE_STACK);
    if (gm2_call(emu, ROUTING_REBUILD, 20000000, NULL) != GM2_CALL_OK) {
      fprintf(stderr, "%s: P:0x%06X did not return for routing %u\n", prefix, ROUTING_REBUILD,
              routing);
      gm2_destroy(emu);
      return -1;
    }
    printf("chain routing=%u digest=%06x table=", routing, chain_digest(emu));
    for (uint32_t i = 0; i < ROUTING_WORD_COUNT; i++) {
      printf("%s%06x", i == 0u ? "" : ",", gm2_read(emu, GM2_X, ROUTING_WORDS + i));
    }
    if (routing_job(emu, prefix) != 0) {
      gm2_destroy(emu);
      return -1;
    }
    printf(" mixer=");
    for (uint32_t i = 0; i < ROUTING_WORD_COUNT; i++) {
      printf("%s%06x", i == 0u ? "" : ",", gm2_read(emu, GM2_Y, MIX_COEF + 2u + i));
    }
    printf("\n");
    gm2_destroy(emu);
  }
  return 0;
}

/* The mode's chain: P:0x08E1F1 pushes message 0xD8 | task<<4 | level for all 22
 * chain slots, with level 3 on the slot its mask selects. */
static int routing_tasks(const char *prefix) {
  for (uint32_t routing = 0; routing < 4u; routing++) {
    gm2_emu *emu = gm2_create();
    if (emu == NULL || gm2_load_application(emu, "reverse_engineering/firmware", 0) != 0 ||
        gm2_apply_init_table(emu) < 0) {
      fprintf(stderr, "%s: cannot boot the image\n", prefix);
      gm2_destroy(emu);
      return -1;
    }
    gm2_reset_regs(emu);
    if (gm2_install_rate(emu, 48000) != 0) {
      gm2_destroy(emu);
      return -1;
    }
    gm2_set_reg(emu, DSP56300_REG_A1, routing);
    gm2_set_reg(emu, DSP56300_REG_B1, 1u); /* the "changed" flag */
    gm2_set_reg(emu, DSP56300_REG_B0, 0);
    gm2_set_reg(emu, DSP56300_REG_R7, GM2_DEVICE_STACK);
    if (gm2_call(emu, ROUTING_APPLY, 400000, NULL) != GM2_CALL_OK) {
      fprintf(stderr, "%s: P:0x%06X did not return for routing %u\n", prefix, ROUTING_APPLY,
              routing);
      gm2_destroy(emu);
      return -1;
    }
    printf("mode routing=%u mask=%06x tasks=", routing,
           gm2_read(emu, GM2_X, ROUTING_MASK + routing));
    for (uint32_t i = 0; i < 22u; i++) {
      const uint32_t word = gm2_read(emu, GM2_X, ROUTING_QUEUE + i);
      if ((word & 0xFu) != 0u) {
        printf("%s%02x", i == 0u ? "" : ",", (unsigned)((word >> 4) & 0xFFu));
      }
    }
    printf("\n");
    gm2_destroy(emu);
  }
  return 0;
}

/* Each mixer coefficient against the slot pairs it reads: one coefficient at a time,
 * distinct markers on the pairs, and the destinations the routine writes. This is
 * what pins `c2..c11` to the Modulation, Delay and Reverb inputs and `c12..c16` to
 * the output sum. */
static int mixer_taps(const char *prefix) {
  static const uint32_t pairs[] = {0x01DCu, 0x01E2u, 0x01E4u, 0x01E6u, 0x01E8u, 0x01EAu};
  static const uint32_t markers[] = {0x1000u, 0x2000u, 0x4000u, 0x8000u, 0x10000u, 0x20000u};
  /* destination the coefficient must move, and the pair it must move it from */
  static const struct {
    uint32_t coef;
    uint32_t dest;
    unsigned pair;
    const char *name;
  } expected[] = {
      {1u, 0x01DEu, 0u, "Filter input"},     {2u, 0x01ECu, 1u, "Modulation input"},
      {3u, 0x01ECu, 2u, "Modulation input"}, {4u, 0x01ECu, 4u, "Modulation input"},
      {5u, 0x01EEu, 1u, "Delay input"},      {6u, 0x01EEu, 3u, "Delay input"},
      {7u, 0x01EEu, 2u, "Delay input"},      {8u, 0x01F0u, 1u, "Reverb input"},
      {9u, 0x01F0u, 2u, "Reverb input"},     {10u, 0x01F0u, 3u, "Reverb input"},
      {11u, 0x01F0u, 4u, "Reverb input"},
  };
  gm2_emu *emu = gm2_create();
  if (emu == NULL || gm2_load_application(emu, "reverse_engineering/firmware", 0) != 0 ||
      gm2_apply_init_table(emu) < 0) {
    fprintf(stderr, "%s: cannot boot the image\n", prefix);
    gm2_destroy(emu);
    return -1;
  }
  gm2_reset_regs(emu);
  if (gm2_install_rate(emu, 48000) != 0) {
    gm2_destroy(emu);
    return -1;
  }
  const uint32_t rts[1] = {0x00000Cu};
  gm2_write_run(emu, GM2_P, GM2_SCRATCH_ADDR, rts, 1);
  const uint32_t expected_count = (uint32_t)(sizeof expected / sizeof expected[0]);
  uint32_t half = 0x400000u; /* 0.5, so a marker arriving halved names its pair */
  for (uint32_t index = 0; index < expected_count; index++) {
    for (uint32_t a = 0; a < 0x0200u; a++) {
      gm2_write(emu, GM2_X, a, 0);
    }
    for (uint32_t a = 0; a < MIX_TAP_COUNT; a++) {
      gm2_write(emu, GM2_Y, MIX_TAP_BASE + a, 0);
    }
    for (uint32_t i = 0; i < 6u; i++) {
      gm2_write(emu, GM2_X, pairs[i], markers[i]);
      gm2_write(emu, GM2_X, pairs[i] + 1u, markers[i]);
    }
    gm2_write(emu, GM2_Y, MIX_TAP_BASE + expected[index].coef, half);
    gm2_write(emu, GM2_Y, MIX_RETURN, GM2_SCRATCH_ADDR);
    gm2_write(emu, GM2_Y, MIX_RETURN + 1u, 0);
    gm2_write(emu, GM2_Y, 0x0343u, MIX_RETURN);
    gm2_set_reg(emu, DSP56300_REG_R6, MIX_ENTRY_R6);
    gm2_set_reg(emu, DSP56300_REG_R0, MIX_FEED);
    gm2_set_reg(emu, DSP56300_REG_R7, GM2_DEVICE_STACK);
    if (gm2_call(emu, MIXER, 20000, NULL) != GM2_CALL_OK) {
      fprintf(stderr, "%s: the mixer did not return for c%u\n", prefix, expected[index].coef);
      gm2_destroy(emu);
      return -1;
    }
    const uint32_t want = markers[expected[index].pair] / 2u;
    const uint32_t got = gm2_read(emu, GM2_X, expected[index].dest);
    if (got != want) {
      fprintf(stderr, "%s: c%u put 0x%06X on X:0x%06X, the %s should read 0x%06X from X:0x%06X\n",
              prefix, expected[index].coef, got, expected[index].dest, expected[index].name, want,
              pairs[expected[index].pair]);
      gm2_destroy(emu);
      return -1;
    }
  }
  printf("taps checked=%u\n", expected_count);
  gm2_destroy(emu);
  return 0;
}

/* The chain's geometry, as the image holds it: the mixer's record fields, the
 * seven copy records that shift the slot lines, and each algorithm's input slot
 * from P:0x097B09. All of it is static data, so one dump per mode is enough and a
 * changed image shows up here. */
static int chain_template(const char *prefix) {
  gm2_emu *emu = gm2_create();
  if (emu == NULL || gm2_load_application(emu, "reverse_engineering/firmware", 0) != 0 ||
      gm2_apply_init_table(emu) < 0) {
    fprintf(stderr, "%s: cannot boot the image\n", prefix);
    gm2_destroy(emu);
    return -1;
  }
  gm2_reset_regs(emu);
  if (gm2_install_rate(emu, 48000) != 0) {
    gm2_destroy(emu);
    return -1;
  }
  printf("mixer record=%06x feed=%06x coefs=%06x taps=%06x extra=%06x out=%06x\n",
         gm2_read(emu, GM2_Y, CHAIN_TEMPLATE), gm2_read(emu, GM2_Y, MIX_FEED_FIELD),
         gm2_read(emu, GM2_Y, MIX_COEF_FIELD), gm2_read(emu, GM2_Y, MIX_TAP_FIELD),
         gm2_read(emu, GM2_Y, MIX_EXTRA_FIELD), gm2_read(emu, GM2_Y, MIX_OUT_FIELD));
  for (uint32_t i = 0; i < COPY_RECORDS; i++) {
    const uint32_t record = COPY_FIRST + COPY_WORDS * i;
    printf("copy index=%u src=%06x dst=%06x next=%06x\n", i, gm2_read(emu, GM2_Y, record + 1u),
           gm2_read(emu, GM2_Y, record + 2u), gm2_read(emu, GM2_Y, record + 3u));
  }
  for (uint32_t algorithm = 0; algorithm < ALGORITHMS; algorithm++) {
    /* P:0x097B09 indexes its table by (a1 - 1): a1 = the algorithm gives the slot
     * the block reads, a1 = algorithm + 1 the slot it writes. */
    uint32_t slots[2];
    for (uint32_t pass = 0; pass < 2u; pass++) {
      /* A0 and A2 too: the routine reads A as one 24-bit word, and the previous
       * call leaves its own result there. */
      gm2_set_reg(emu, DSP56300_REG_A2, 0);
      gm2_set_reg(emu, DSP56300_REG_A1, algorithm + pass);
      gm2_set_reg(emu, DSP56300_REG_A0, 0);
      gm2_set_reg(emu, DSP56300_REG_R7, GM2_DEVICE_STACK);
      if (gm2_call(emu, SLOT_QUERY, 400000, NULL) != GM2_CALL_OK) {
        fprintf(stderr, "%s: P:0x%06X did not return for algorithm %u\n", prefix, SLOT_QUERY,
                algorithm);
        gm2_destroy(emu);
        return -1;
      }
      slots[pass] = gm2_read(emu, GM2_Y, SLOT_RESULT);
    }
    printf("slot algorithm=%u in=%06x out=%06x\n", algorithm, slots[0], slots[1]);
  }
  printf("template end=%06x\n", gm2_read(emu, GM2_Y, CHAIN_END_SLOT));
  gm2_destroy(emu);
  return 0;
}

static int present_subtype(gm2_emu *emu, uint32_t algorithm, uint32_t subtype, const char *prefix) {
  int rc;
  switch (algorithm) {
  case 1u:
    rc = gm2_filter_subtype(emu, subtype);
    break;
  case 2u:
    rc = gm2_pitch_subtype(emu, subtype);
    break;
  case 3u:
    rc = gm2_mod_subtype(emu, subtype);
    break;
  case 4u:
    rc = gm2_delay_subtype(emu, subtype);
    break;
  default:
    return 0;
  }
  if (rc != 0) {
    fprintf(stderr, "%s: algorithm %u has no subtype %u\n", prefix, algorithm, subtype);
  }
  return rc;
}

static int32_t clamp_word(gm2_emu *emu, uint32_t algorithm, uint32_t index) {
  gm2_set_reg(emu, DSP56300_REG_A2, 0);
  gm2_set_reg(emu, DSP56300_REG_A1, algorithm);
  gm2_set_reg(emu, DSP56300_REG_A0, 0);
  gm2_set_reg(emu, DSP56300_REG_B2, 0);
  gm2_set_reg(emu, DSP56300_REG_B1, index);
  gm2_set_reg(emu, DSP56300_REG_B0, 0);
  if (gm2_call(emu, CLAMP, 200000, NULL) != GM2_CALL_OK) {
    return -0x40000000;
  }
  return gm2_sign24(gm2_get_reg(emu, DSP56300_REG_A1));
}

int main(int argc, char **argv) {
  const char *prefix = argc > 1 ? argv[1] : "preset";
  if (routing_tasks(prefix) != 0) {
    return 1;
  }
  if (routing_chain(prefix) != 0) {
    return 1;
  }
  if (chain_template(prefix) != 0) {
    return 1;
  }
  if (mixer_taps(prefix) != 0) {
    return 1;
  }
  unsigned checked = 0;
  unsigned clamped = 0;
  unsigned live_differs = 0;
  for (uint32_t preset = 0; preset < PRESET_COUNT; preset++) {
    gm2_emu *emu = gm2_create();
    if (emu == NULL) {
      fprintf(stderr, "%s: cannot create the emulator\n", prefix);
      return 1;
    }
    if (gm2_load_application(emu, "reverse_engineering/firmware", 0) != 0 ||
        gm2_apply_init_table(emu) < 0) {
      fprintf(stderr, "%s: cannot boot the image\n", prefix);
      gm2_destroy(emu);
      return 1;
    }
    gm2_reset_regs(emu);
    if (gm2_install_rate(emu, 48000) != 0) {
      fprintf(stderr, "%s: cannot install 48000 Hz\n", prefix);
      gm2_destroy(emu);
      return 1;
    }
    const uint32_t loader[3] = {0x56F400u, 0x000001u, 0x00000Cu}; /* move #1,a; rts */
    gm2_write_run(emu, GM2_P, LOADER, loader, 3);

    uint32_t record[PRESET_WORDS];
    const uint32_t source = PRESET_BANK + preset * PRESET_WORDS;
    for (uint32_t i = 0; i < PRESET_WORDS; i++) {
      record[i] = gm2_read(emu, GM2_P, source + i);
    }
    gm2_write_run(emu, GM2_X, RECORD_RAM, record, PRESET_WORDS);
    gm2_set_reg(emu, DSP56300_REG_A1, preset + 1u);
    gm2_set_reg(emu, DSP56300_REG_R7, GM2_DEVICE_STACK);
    if (gm2_call(emu, RECALL, 20000000, NULL) != GM2_CALL_OK) {
      fprintf(stderr, "%s: the recall P:0x%06X did not return for preset %u\n", prefix, RECALL,
              (unsigned)(preset + 1u));
      gm2_destroy(emu);
      return 1;
    }
    /* The level callback and the out-level helper, driven with the device's own inputs:
     * the out level in X:0x09861C (parameter 0x44), the block-level parameters 0x35 and
     * 0x2F, and the three flags. They stage c0, c1 and the output stage's c17/c18. */
    gm2_write(emu, GM2_X, 0x09861Cu, (record[53] >> 2) & 0x7Fu);
    gm2_write(emu, GM2_X, 0x098613u, 0);
    gm2_write(emu, GM2_X, 0x098614u, 0);
    gm2_write(emu, GM2_X, 0x098615u, 0);
    gm2_write(emu, GM2_X, 0x09861Fu, 0);
    gm2_set_reg(emu, DSP56300_REG_R7, GM2_DEVICE_STACK);
    gm2_call(emu, LEVEL_CODE, 2000000, NULL);
    gm2_set_reg(emu, DSP56300_REG_A1, 0x40u); /* the 1.0 the out-level helper is given */
    gm2_set_reg(emu, DSP56300_REG_B1, 0x80u);
    gm2_set_reg(emu, DSP56300_REG_R7, GM2_DEVICE_STACK);
    gm2_call(emu, OUT_LEVEL, 200000, NULL);
    printf("levels preset=%u c0=%06x c1=%06x c17=%06x c18=%06x c19=%06x\n", (unsigned)(preset + 1u),
           gm2_read(emu, GM2_X, 0x098727u), gm2_read(emu, GM2_X, 0x098728u),
           gm2_read(emu, GM2_X, 0x098738u), gm2_read(emu, GM2_X, 0x098739u),
           gm2_read(emu, GM2_X, 0x09873Au));
    /* The staged gain table as the recall leaves it: c0 and c1, the mode words and
     * the output stage's c17..c19, which the export turns into edge gains. */
    printf("gains preset=%u staged=", (unsigned)(preset + 1u));
    for (uint32_t i = 0; i < 20u; i++) {
      printf("%s%06x", i == 0u ? "" : ",", gm2_read(emu, GM2_X, 0x098727u + i));
    }
    printf("\n");
    const int32_t routing = gm2_sign24(gm2_read(emu, GM2_X, LIVE_ROUTING));
    const int32_t tap = gm2_sign24(gm2_read(emu, GM2_X, LIVE_TAP));
    printf("live preset=%u routing=%d tap=%d\n", (unsigned)(preset + 1u), (int)routing, (int)tap);
    if (routing != (int32_t)(record[53] & 3u) || tap != gm2_sign24(record[RECORD_TAP_WORD])) {
      live_differs++;
    }

    for (uint32_t algorithm = 0; algorithm < ALGORITHMS; algorithm++) {
      const uint32_t slot = RECORD_FIRST_BLOCK + 16u * algorithm;
      if (present_subtype(emu, algorithm, record[slot], prefix) != 0) {
        gm2_destroy(emu);
        return 1;
      }
      for (uint32_t index = 0; index < 16u; index++) {
        const int32_t stored = gm2_sign24(record[slot + index]);
        const int32_t word = clamp_word(emu, algorithm, index);
        checked++;
        if (word != stored) {
          clamped++;
          printf("clamped preset=%u algorithm=%u index=%u stored=%d firmware=%d\n",
                 (unsigned)(preset + 1u), (unsigned)algorithm, (unsigned)index, (int)stored,
                 (int)word);
        }
      }
    }
    gm2_destroy(emu);
  }
  printf("summary checked=%u clamped=%u presets=%u live_differs=%u\n", checked, clamped,
         (unsigned)PRESET_COUNT, live_differs);
  return clamped == 0u ? 0 : 2;
}
