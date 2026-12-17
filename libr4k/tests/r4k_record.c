#include "r4k_ambiator_internal.h"
#include "r4k_dsp.h"
#include "r4k_dvr2_internal.h"
#include "r4k_dvr2_transport.h"
#include "r4k_fixture_stream.h"
#include "r4k_job.h"
#include "r4k_nonlin2_internal.h"
#include "r4k_preset_io.h"
#include "r4k_record_stage.h"
#include "r4k_reverb4_internal.h"
#include "r4k_signal.h"
#include "r4k_test_hash.h"
#include "r4k_vss3_internal.h"
#include "r4k_vss4_internal.h"
#include "r4k_vss4ts_internal.h"

#include <errno.h>
#include <inttypes.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <config.h>
#include <sim/callback.h>
#include <sim/sim-h8300.h>
#include <sim/sim.h>

enum {
  WIZ_SIZE = 0xe0300,
  ROM_BASE = 0x8000,
  TEXT_END = 0x5193c,
  INIT_ADDR = 0x21006a,
  INIT_SIZE = 5142,
  SAMPLE_RATE = 0x21f160,
  DSP_CONFIG_PTR = 0x211468,
  DSP_RUNNING = 0x21f166,
  DSP_DESCRIPTOR_PTR = 0x21f140,
  DESCRIPTOR_TABLE = 0x72694,
  DESCRIPTOR_SIZE = 0x98,
  SYSTEM_PRESET = 0x72524,
  SYSTEM_MIXER = 0x21bd82,
  SYSTEM_MIXER_SNAPSHOT = 0x21bf72,
  SYSTEM_PAGE_SIZE = 0x1f0,
  CALCULATE_TRIMS = 0x4dbe2,
  APPLY_TRIMS = 0x4dd72,
  PRESET_EDIT_BIND = 0x1c,
  PRESET_EDIT_UPDATE = 8,
  PRESET_TICK = 0x10,
  AMBIATOR_LINES_PER_TICK = 4,
  AMBIATOR_UPDATE_LINE = 0x47a42,
  AMBIATOR_FADE_WAIT_RETURN = 0x4768e,
  AMBIATOR_FADE_LAST_WAIT_RETURN = 0x476ae,
  AMBIATOR_RESIZE_WAIT_RETURN = 0x47950,
  AMBIATOR_RESIZE_LAST_WAIT_RETURN = 0x47970,
  AMBIATOR_RESTORE_WAIT_RETURN = 0x479dc,
  AMBIATOR_RESTORE_LAST_WAIT_RETURN = 0x479fc,
  NONLIN2_WAIT_RETURN = 0x452b0,
  VSS3_WAIT_RETURN = 0x3765e,
  VSS4_WAIT_RETURN = 0x2b1b6,
  H8_SLEEP = 0x9844,
  EDIT_MESSAGE = 0x21c566,
  EDIT_FRAME_DEFAULT = 128 * R4K_DSP_FRAMES,
  RECALL_BLOCK = 1024,
  RECALL_MUTE_TICKS = 20,
  RECALL_STAGE = 0x21c362,
  RECALL_PREVIOUS_EFFECT = 0x210d34,
  RECALL_SELECT_DESCRIPTOR = 0x2355c,
  RECALL_LOAD = 0x2359e,
  RECALL_MUTE = 0x4ef0a,
  RECALL_MUTE_COUNTER = 0x21f15e,
  MIXER_TASK = 0x4f200,
  MIXER_TASK_YIELD = 0x4f3f2,
  SEND_NOTIFICATION = 0x14256,
  PRESET_HEADER_OFFSET = 0x70,
  PRESET_VALUES_OFFSET = 0x20,
  PRESET_RECORD_SIZE = 0x200,
  PRESET_MAGIC = 0x23456789,
  WRITE_DSP = 0xd956,
  READ_DSP = 0xdaea,
  STACK = 0x21fffc, /* One return word below the firmware's startup SP. */
  SENTINEL = 0xf7fe,
  STEP_LIMIT = 2000000,
  WORD_MASK = 0xffffff,
};

typedef struct {
  unsigned frame;
  unsigned parameter;
  int value;
  bool active;
  bool dry;
  bool ambiator;
} preset_edit;

typedef struct {
  preset_edit change[R4K_EDITS_MAX];
  unsigned count;
  bool active;
  bool dry;
} preset_sequence;

typedef enum {
  INPUT_PRESET,
  INPUT_SIGNAL,
  INPUT_IMPULSE,
  INPUT_SILENCE,
} input_source;

typedef struct {
  FILE *file;
  r4k_dsp *dsp;
  unsigned block;
  unsigned blocks;
  bool status;
  uint32_t status_address[2];
  bool stress;
  bool accept_silence;
  input_source source;
  uint32_t input_frames;
  r4k_signal signal;
  bool nonzero;
  bool wet_nonzero;
  uint64_t wet_hash;
} audio_stream;

typedef struct {
  SIM_DESC h8;
  r4k_dsp *dsp;
  r4k_dsp *uninterleaved;
  audio_stream *stream;
  r4k_dvr2_transport transport;
  FILE *writes;
  uint32_t descriptor;
  uint32_t payload;
  uint32_t mixer;
  uint32_t recall;
  const uint8_t *rom;
  preset_edit edit;
  preset_sequence sequence;
  bool status;
  uint32_t status_address[2];
  bool editing;
  bool silent;
  bool allow_silence;
  bool writes_pc;
} bridge;

static void to_be(uint8_t bytes[4], uint32_t word) {
  for (int i = 3; i >= 0; --i) {
    bytes[i] = (uint8_t)word;
    word >>= 8;
  }
}

static uint32_t reg(SIM_DESC h8, int index) {
  uint8_t bytes[4] = {0};
  sim_fetch_register(h8, index, bytes, 4);
  return r4k_preset_be32(bytes);
}

static bool set_reg(SIM_DESC h8, int index, uint32_t word) {
  uint8_t bytes[4];
  to_be(bytes, word);
  return sim_store_register(h8, index, bytes, 4) == 4;
}

static bool store(SIM_DESC h8, uint32_t address, uint32_t word) {
  uint8_t bytes[4];
  to_be(bytes, word);
  return sim_write(h8, address, bytes, sizeof(bytes)) == sizeof(bytes);
}

static bool store_u16(SIM_DESC h8, uint32_t address, uint16_t word) {
  const uint8_t bytes[] = {(uint8_t)(word >> 8), (uint8_t)word};
  return sim_write(h8, address, bytes, sizeof bytes) == sizeof bytes;
}

static bool skip_runtime_call(uint32_t pc) {
  switch (pc) {
  case 0x89e2:
  case 0x96a2:
  case 0x96ca:
  case 0x983a:
  case H8_SLEEP:
    return true;
  default:
    return false;
  }
}

static Dsp56300MemSpace dsp_space(uint32_t kind) {
  switch (kind & 0xff) {
  case 2:
    return DSP56300_MEM_SPACE_X;
  case 4:
    return DSP56300_MEM_SPACE_Y;
  default:
    return DSP56300_MEM_SPACE_P;
  }
}

static bool advance(r4k_dsp *dsp) {
  const r4k_dsp_input silence = {0};
  r4k_dsp_output discarded;
  return r4k_dsp_block(dsp, &silence, &discarded) == 0;
}

static void mirror_preset_word(void *context, int space, uint32_t address, uint32_t word) {
  r4k_dsp_write(context, (Dsp56300MemSpace)space, address, word);
}

/* One row of the write trace, with the H8 caller when the run asks for it. */
#define WRITE_ROW "%d,%06" PRIx32 ",%06" PRIx32 "\n"
#define WRITE_ROW_CALLER "%d,%06" PRIx32 ",%06" PRIx32 ",%06" PRIx32 "\n"

static bool record_audio_block(const bridge *b, audio_stream *stream);

static bool service(bridge *b, uint32_t pc) {
  uint32_t sp = reg(b->h8, SIM_H8300_SP_REGNUM);
  uint8_t args[12];
  if (sim_read(b->h8, sp, args, sizeof(args)) != sizeof(args)) {
    fprintf(stderr, "invalid H8 stack %08" PRIx32 "\n", sp);
    return false;
  }
  const uint32_t caller = r4k_preset_be32(args);
  const bool ambiator_wait =
      (caller >= AMBIATOR_FADE_WAIT_RETURN && caller <= AMBIATOR_FADE_LAST_WAIT_RETURN) ||
      (caller >= AMBIATOR_RESIZE_WAIT_RETURN && caller <= AMBIATOR_RESIZE_LAST_WAIT_RETURN) ||
      (caller >= AMBIATOR_RESTORE_WAIT_RETURN && caller <= AMBIATOR_RESTORE_LAST_WAIT_RETURN);
  const bool edit_wait = (b->edit.ambiator && ambiator_wait) || caller == NONLIN2_WAIT_RETURN ||
                         caller == VSS3_WAIT_RETURN || caller == VSS4_WAIT_RETURN;
  if (pc == H8_SLEEP && b->editing && b->stream != NULL && edit_wait) {
    /* Use one aperture block per wait so the DSP job can progress while H8 polls. */
    if (b->stream->block >= b->stream->blocks - 1 || !record_audio_block(b, b->stream)) {
      return false;
    }
  }
  if (pc == READ_DSP || pc == WRITE_DSP) {
    Dsp56300MemSpace space = dsp_space(reg(b->h8, SIM_H8300_R6_REGNUM));
    const uint32_t address = r4k_preset_be32(args + 4);
    const uint32_t data = r4k_preset_be32(args + 8);
    if (address >= (space == DSP56300_MEM_SPACE_P ? 0x1000u : 0x200000u)) {
      fprintf(stderr, "invalid DSP address %08" PRIx32 "\n", address);
      return false;
    }
    if (pc == WRITE_DSP) {
      r4k_dsp_write(b->dsp, space, address, data);
      if (b->uninterleaved != NULL &&
          !r4k_dvr2_transport_write(&b->transport, (int)space, address, data & WORD_MASK,
                                    mirror_preset_word, b->uninterleaved)) {
        fputs("invalid DVR2 block transfer\n", stderr);
        return false;
      }
      if (b->writes != NULL && fprintf(b->writes, b->writes_pc ? WRITE_ROW_CALLER : WRITE_ROW,
                                       (int)space, address, data & WORD_MASK, caller) < 0) {
        return false;
      }
    } else if (!store(b->h8, data, r4k_dsp_read(b->dsp, space, address))) {
      fprintf(stderr, "invalid DSP read destination %08" PRIx32 "\n", data);
      return false;
    }
    /* DVR2's transport handshake runs on the control DSP, never the recorded DSP. */
    if ((!b->editing || b->uninterleaved != NULL) && !advance(b->dsp)) {
      fprintf(stderr, "DSP stalled on memory service %06" PRIx32 "\n", address);
      return false;
    }
  }
  if (!set_reg(b->h8, SIM_H8300_SP_REGNUM, sp + 4) ||
      !set_reg(b->h8, SIM_H8300_PC_REGNUM, r4k_preset_be32(args)) ||
      !set_reg(b->h8, SIM_H8300_R6_REGNUM, 1)) {
    fprintf(stderr, "could not return from H8 function %06" PRIx32 "\n", pc);
    return false;
  }
  return true;
}

static bool run_function_at(bridge *b, uint32_t entry, uint32_t stack) {
  if (entry < ROM_BASE || entry >= TEXT_END || !store(b->h8, stack, SENTINEL) ||
      !set_reg(b->h8, SIM_H8300_SP_REGNUM, stack) || !set_reg(b->h8, SIM_H8300_PC_REGNUM, entry)) {
    return false;
  }
  uint32_t pc = entry;
  for (int step = 0; step < STEP_LIMIT; ++step) {
    sim_resume(b->h8, 1, 0);
    enum sim_stop reason;
    int sig;
    sim_stop_reason(b->h8, &reason, &sig);
    pc = reg(b->h8, SIM_H8300_PC_REGNUM);
    if (reason != sim_stopped || sig != SIGTRAP) {
      fprintf(stderr, "H8 stopped: reason %d, signal %d\n", (int)reason, sig);
      break;
    }
    if (pc == SENTINEL || (entry == MIXER_TASK && pc == MIXER_TASK_YIELD)) {
      return true;
    }
    if (pc < ROM_BASE || pc >= TEXT_END) {
      break;
    }
    if ((pc == READ_DSP || pc == WRITE_DSP || skip_runtime_call(pc) ||
         (entry == RECALL_LOAD && pc == SEND_NOTIFICATION)) &&
        !service(b, pc)) {
      break;
    }
  }
  fprintf(stderr, "H8 function %06" PRIx32 " stopped at %06" PRIx32 " before returning\n", entry,
          pc);
  return false;
}

static bool run_function(bridge *b, uint32_t entry) { return run_function_at(b, entry, STACK); }

static bool load_h8(bridge *b, uint8_t *wiz, const char *path) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  const bool valid =
      fread(wiz, 1, WIZ_SIZE, file) == WIZ_SIZE && fgetc(file) == EOF && !ferror(file);
  if (fclose(file) != 0 || !valid) {
    fputs("invalid v1.11 WIZ size\n", stderr);
    return false;
  }
  return sim_write(b->h8, ROM_BASE, wiz, WIZ_SIZE) == WIZ_SIZE &&
         sim_write(b->h8, INIT_ADDR, wiz + TEXT_END - ROM_BASE, INIT_SIZE) == INIT_SIZE;
}

static bool load_preset(bridge *b, const uint8_t *wiz, uint32_t params, unsigned hz) {
  const bool dual = hz > 48000;
  if (r4k_preset_be32(wiz + params - PRESET_HEADER_OFFSET + 0x60) != PRESET_MAGIC) {
    fputs("invalid preset offset\n", stderr);
    return false;
  }
  const unsigned algorithm = (unsigned)wiz[params] << 8 | wiz[params + 1];
  if (algorithm < 2 || algorithm > 9 || algorithm == 5) {
    fprintf(stderr, "unsupported algorithm ID %u\n", algorithm);
    return false;
  }
  b->descriptor = DESCRIPTOR_TABLE + algorithm * DESCRIPTOR_SIZE;
  const uint32_t config = b->descriptor + (dual ? 0x5a : 0x24);
  const uint8_t *config_bytes = wiz + config - ROM_BASE;
  const uint32_t words = (uint32_t)config_bytes[0] << 8 | config_bytes[1];
  const uint32_t image = r4k_preset_be32(config_bytes + 2);
  if (words == 0 || words >= 0x1000 || image < ROM_BASE ||
      image - ROM_BASE > WIZ_SIZE - 3 * words) {
    fputs("invalid DSP image descriptor\n", stderr);
    return false;
  }
  for (uint32_t i = 0; i < words; ++i) {
    const uint8_t *p = wiz + image - ROM_BASE + 3 * i;
    const uint32_t expected = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
    if (r4k_dsp_read(b->dsp, DSP56300_MEM_SPACE_P, i) != expected) {
      fputs("DSP image does not match the selected preset and rate\n", stderr);
      return false;
    }
  }
  b->payload = ROM_BASE + params + PRESET_VALUES_OFFSET;
  b->mixer = r4k_preset_be32(config_bytes + 8);
  const unsigned base_rate = hz / (dual ? 20u : 10u);
  const uint8_t rate[] = {(uint8_t)(base_rate >> 8), (uint8_t)base_rate};
  const uint8_t running[] = {0, 1};
  const uint8_t dual_flags[] = {0, dual, 0, dual};
  return sim_write(b->h8, SAMPLE_RATE, rate, sizeof(rate)) == sizeof(rate) &&
         sim_write(b->h8, 0x21f152, dual_flags, sizeof(dual_flags)) == sizeof(dual_flags) &&
         sim_write(b->h8, DSP_RUNNING, running, sizeof(running)) == sizeof(running) &&
         store(b->h8, DSP_CONFIG_PTR, config) && store(b->h8, DSP_DESCRIPTOR_PTR, b->descriptor);
}

static bool configure(bridge *b, const uint8_t *wiz) {
  const uint8_t *descriptor = wiz + b->descriptor - ROM_BASE;
  const uint32_t init = r4k_preset_be32(descriptor);
  const uint32_t load = r4k_preset_be32(descriptor + 4);
  const uint32_t mute = r4k_preset_be32(descriptor + 0x18);
  const uint32_t bind = r4k_preset_be32(descriptor + 0x1c);
  return run_function(b, init) && set_reg(b->h8, SIM_H8300_R6_REGNUM, b->payload) &&
         run_function(b, bind) && run_function(b, load) && set_reg(b->h8, SIM_H8300_R6_REGNUM, 0) &&
         run_function(b, mute);
}

static bool configure_vss3(bridge *b, const uint8_t *wiz) {
  /* Latch staged filter writes without advancing the tank during host transfers. */
  const uint32_t entry = 0x2e7;
  const uint32_t latch[] = {0x66f400, 0x00005b, 0x0c05a9};
  uint32_t saved[sizeof(latch) / sizeof(*latch)];
  for (unsigned i = 0; i < sizeof(latch) / sizeof(*latch); ++i) {
    saved[i] = r4k_dsp_read(b->dsp, DSP56300_MEM_SPACE_P, entry + i);
    r4k_dsp_write(b->dsp, DSP56300_MEM_SPACE_P, entry + i, latch[i]);
  }
  const bool ok = configure(b, wiz);
  for (unsigned i = 0; i < sizeof(latch) / sizeof(*latch); ++i) {
    r4k_dsp_write(b->dsp, DSP56300_MEM_SPACE_P, entry + i, saved[i]);
  }
  return ok;
}

static bool configure_vss4(bridge *b, const uint8_t *wiz, bool dual) {
  /* Keep the coefficient latch and boot clear running without ticking the tank or its countdown. */
  const uint32_t entry = dual ? 0x395 : 0x2c6;
  const uint32_t countdown = dual ? 0x35a : 0x28b;
  const uint32_t address[] = {entry, entry + 1, entry + 2, countdown};
  const uint32_t shim[] = {0x200013, 0x20001b, 0x00000c, 0x00000c};
  uint32_t saved[sizeof(shim) / sizeof(*shim)];
  for (size_t i = 0; i < sizeof(shim) / sizeof(*shim); ++i) {
    saved[i] = r4k_dsp_read(b->dsp, DSP56300_MEM_SPACE_P, address[i]);
    r4k_dsp_write(b->dsp, DSP56300_MEM_SPACE_P, address[i], shim[i]);
  }
  const bool ok = configure(b, wiz);
  for (size_t i = 0; i < sizeof(shim) / sizeof(*shim); ++i) {
    r4k_dsp_write(b->dsp, DSP56300_MEM_SPACE_P, address[i], saved[i]);
  }
  return ok;
}

static bool apply_system_trims(bridge *b, const uint8_t *page) {
  uint8_t mixer[SYSTEM_PAGE_SIZE];
  memcpy(mixer, page, sizeof mixer);
  if (b->edit.dry || b->sequence.dry) {
    enum { KILL_DRY = 0x84 };
    mixer[KILL_DRY] = mixer[KILL_DRY + 1] = 0;
  }
  return sim_write(b->h8, SYSTEM_MIXER, mixer, sizeof mixer) == sizeof mixer &&
         sim_write(b->h8, SYSTEM_MIXER_SNAPSHOT, mixer, sizeof mixer) == sizeof mixer &&
         run_function(b, CALCULATE_TRIMS) && run_function(b, APPLY_TRIMS);
}

static bool settle(r4k_dsp *dsp, uint32_t mixer) {
  for (unsigned block = 0; block < 512; ++block) {
    if (!advance(dsp)) {
      return false;
    }
  }
  if (r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, mixer) == 0) {
    fputs("DSP input gain did not advance; check the xemu modulo patch\n", stderr);
    return false;
  }
  return true;
}

static bool ambiator_settled(r4k_dsp *dsp) {
  enum { BANK = 0x200, BANK_SWEEPS = 300 };
  const unsigned blocks = (BANK_SWEEPS * R4K_AMBIATOR_COEFS + 2 * R4K_AMBIATOR_RAMP_STEP - 1) /
                          (2 * R4K_AMBIATOR_RAMP_STEP);
  for (unsigned block = 0; block < blocks; ++block) {
    if (!advance(dsp)) {
      return false;
    }
  }
  for (uint32_t slot = BANK; slot < BANK + R4K_AMBIATOR_COEFS; ++slot) {
    if (r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, slot) !=
        r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, slot)) {
      fprintf(stderr, "Ambiator coefficient %03" PRIx32 " did not settle\n", slot);
      return false;
    }
  }
  return true;
}

static bool render(r4k_dsp *dsp) {
  size_t nonzero = 0;
  size_t wet_nonzero = 0;
  puts("frame,left24,right24,wet_left24,wet_right24");
  for (int block = 0; block < 4096; ++block) {
    r4k_dsp_input input = {0};
    if (block == 0) {
      input.samples[0][0] = R4K_PRESET_IMPULSE;
      input.samples[1][1] = R4K_PRESET_IMPULSE;
    }
    r4k_dsp_input wet;
    r4k_dsp_output output;
    if (r4k_dsp_capture_wet(dsp, &input, &wet, &output) != 0) {
      return false;
    }
    for (int i = 0; i < R4K_DSP_FRAMES; ++i) {
      const uint32_t left = output.samples[0][i];
      const uint32_t right = output.samples[1][i];
      const uint32_t wet_left = wet.samples[0][i];
      const uint32_t wet_right = wet.samples[1][i];
      nonzero += left != 0 || right != 0;
      wet_nonzero += wet_left != 0 || wet_right != 0;
      printf("%d,%06" PRIx32 ",%06" PRIx32 ",%06" PRIx32 ",%06" PRIx32 "\n",
             block * R4K_DSP_FRAMES + i, left, right, wet_left, wet_right);
    }
  }
  fprintf(stderr, "%zu nonzero aperture frames, %zu nonzero wet frames\n", nonzero, wet_nonzero);
  return wet_nonzero != 0 && fflush(stdout) == 0;
}

static bool preset_layout(const r4k_dsp *dsp, FILE *file) {
  const Dsp56300MemSpace x = DSP56300_MEM_SPACE_X;
  const Dsp56300MemSpace y = DSP56300_MEM_SPACE_Y;
  enum { BASE = R4K_AMBIATOR_BOX_BASE, ARENA = R4K_AMBIATOR_BOX_ARENA, BANK = 0x200 };
  const uint32_t span = r4k_dsp_read(dsp, y, 0x101);
  const uint32_t cursor = r4k_dsp_read(dsp, y, 0x100);
  const uint32_t ramp = r4k_dsp_read(dsp, y, 0xb);
  if (r4k_dsp_read(dsp, x, 9) > 1 || r4k_dsp_read(dsp, x, 4) != 0 ||
      r4k_dsp_read(dsp, x, 0x100) != 1 || r4k_dsp_read(dsp, x, 0x101) != BASE + ARENA - 1 ||
      r4k_dsp_read(dsp, y, 0xa) != R4K_AMBIATOR_COEFS - 1 || !span || span > ARENA ||
      cursor < BASE + ARENA - span || cursor >= BASE + ARENA || ramp < BANK ||
      ramp >= BANK + R4K_AMBIATOR_COEFS) {
    fputs("unexpected Ambiator preset graph layout\n", stderr);
    return false;
  }
  for (uint32_t i = BASE; i < BASE + ARENA; ++i) {
    if (r4k_dsp_read(dsp, x, i) != 0) {
      fputs("Ambiator preset delay arena is not silent\n", stderr);
      return false;
    }
  }
  for (uint32_t i = 0x102; i <= 0x10c; ++i) {
    if (r4k_dsp_read(dsp, x, i) || (i < 0x10c && r4k_dsp_read(dsp, y, i))) {
      fputs("Ambiator preset filter history is not silent\n", stderr);
      return false;
    }
  }
  const uint32_t settings[] = {span, cursor - BASE, ramp - BANK, r4k_dsp_read(dsp, x, 0xa),
                               r4k_dsp_read(dsp, x, 0xb)};
  for (size_t i = 0; i < sizeof(settings) / sizeof(*settings); ++i) {
    if (!r4k_preset_write_word(file, settings[i])) {
      return false;
    }
  }
  for (uint32_t line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    const uint32_t entry = 0x10d + 15 * line;
    if (r4k_dsp_read(dsp, x, entry + 1) != BASE + ARENA - span ||
        r4k_dsp_read(dsp, y, entry + 1) != span ||
        !r4k_preset_write_word(file, r4k_dsp_read(dsp, x, entry))) {
      return false;
    }
    for (uint32_t stage = 0; stage < 3; ++stage) {
      const uint32_t address = entry + 2 + stage;
      const uint32_t tap = r4k_dsp_read(dsp, x, address);
      const uint32_t words = r4k_dsp_read(dsp, y, address) + 1;
      if (tap < BASE || tap >= BASE + ARENA || !r4k_preset_write_word(file, tap - BASE) ||
          !r4k_preset_write_word(file, words)) {
        return false;
      }
    }
    for (uint32_t i = entry + 5; i < entry + 15; ++i) {
      if (r4k_dsp_read(dsp, x, i) || r4k_dsp_read(dsp, y, i)) {
        fputs("Ambiator preset line history is not silent\n", stderr);
        return false;
      }
    }
  }
  for (uint32_t i = BANK; i < BANK + R4K_AMBIATOR_COEFS; ++i) {
    if (!r4k_preset_write_word(file, r4k_dsp_read(dsp, y, i)) ||
        !r4k_preset_write_word(file, r4k_dsp_read(dsp, x, i))) {
      return false;
    }
  }
  return true;
}

static bool preset_resampler(const r4k_dsp *dsp, FILE *file) {
  const Dsp56300MemSpace x = DSP56300_MEM_SPACE_X;
  const Dsp56300MemSpace y = DSP56300_MEM_SPACE_Y;
  enum {
    DEC_HIST = 0x400,
    INT_LEFT = 0x480,
    INT_RIGHT = 0x500,
    DEC_TAPS = 0x394,
    INT_TAPS = 0x4c8
  };
  if (r4k_dsp_read(dsp, x, 9) == 0) {
    return r4k_preset_write_word(file, 0);
  }
  const uint32_t count = r4k_dsp_read(dsp, y, DEC_TAPS);
  const uint32_t dec = r4k_dsp_read(dsp, x, 0xc) - DEC_HIST;
  const uint32_t interp = r4k_dsp_read(dsp, x, 0xd) - INT_LEFT;
  if (count < 2 || count > R4K_AMBIATOR_DECIMATOR_WORDS || count % 2 != 0 ||
      r4k_dsp_read(dsp, x, INT_TAPS) != count / 2 || dec >= R4K_AMBIATOR_DECIMATOR_WORDS ||
      interp >= R4K_AMBIATOR_INTERPOLATOR_WORDS ||
      r4k_dsp_read(dsp, x, 0xe) != INT_RIGHT + interp) {
    fputs("unexpected Ambiator FIR layout\n", stderr);
    return false;
  }
  for (uint32_t i = 0; i < R4K_AMBIATOR_DECIMATOR_WORDS; ++i) {
    if (r4k_dsp_read(dsp, x, DEC_HIST + i) != 0) {
      fputs("Ambiator decimator history is not silent\n", stderr);
      return false;
    }
  }
  for (uint32_t i = 0; i < R4K_AMBIATOR_INTERPOLATOR_WORDS; ++i) {
    if (r4k_dsp_read(dsp, y, INT_LEFT + i) != 0 || r4k_dsp_read(dsp, y, INT_RIGHT + i) != 0) {
      fputs("Ambiator interpolator history is not silent\n", stderr);
      return false;
    }
  }
  if (!r4k_preset_write_word(file, count) || !r4k_preset_write_word(file, dec) ||
      !r4k_preset_write_word(file, interp)) {
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t tap = r4k_dsp_read(dsp, y, DEC_TAPS + 1 + i);
    if (r4k_dsp_read(dsp, x, INT_TAPS + 1 + i) != tap || !r4k_preset_write_word(file, tap)) {
      fputs("Ambiator FIR tap banks differ\n", stderr);
      return false;
    }
  }
  return true;
}

static bool edit_ambiator_lines(bridge *b) {
  const uint8_t *descriptor = b->rom + b->descriptor - ROM_BASE;
  const uint32_t tick = r4k_preset_be32(descriptor + PRESET_TICK);
  /* Drain a full scan without a DSP interrupt so edits share one aperture boundary. */
  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; line += AMBIATOR_LINES_PER_TICK) {
    if (!set_reg(b->h8, SIM_H8300_R6_REGNUM, EDIT_MESSAGE + 4) || !run_function(b, tick)) {
      return false;
    }
  }
  return true;
}

static bool record_change(bridge *b, unsigned parameter, int value) {
  const uint8_t *descriptor = b->rom + b->descriptor - ROM_BASE;
  const unsigned word = (uint16_t)value;
  const uint8_t message[] = {(uint8_t)parameter, (uint8_t)(parameter >> 8), (uint8_t)word,
                             (uint8_t)(word >> 8)};
  b->editing = true;
  const bool ok = sim_write(b->h8, EDIT_MESSAGE, message, sizeof message) == sizeof message &&
                  set_reg(b->h8, SIM_H8300_R6_REGNUM, EDIT_MESSAGE) &&
                  run_function(b, r4k_preset_be32(descriptor + PRESET_EDIT_BIND)) &&
                  run_function(b, r4k_preset_be32(descriptor + PRESET_EDIT_UPDATE)) &&
                  (!b->edit.ambiator || edit_ambiator_lines(b));
  b->editing = false;
  return ok;
}

static bool record_edit(bridge *b) { return record_change(b, b->edit.parameter, b->edit.value); }

static bool edit_header(FILE *file, const bridge *b) {
  if (b->sequence.active) {
    const char *magic =
        b->sequence.dry ? R4K_AUTOMATION_SEQUENCE_DRY_MAGIC : R4K_AUTOMATION_SEQUENCE_MAGIC;
    if (fwrite(magic, 1, 8, file) != 8 || !r4k_preset_write_word(file, b->sequence.count)) {
      return false;
    }
    for (unsigned i = 0; i < b->sequence.count; ++i) {
      const preset_edit *change = &b->sequence.change[i];
      if (!r4k_preset_write_word(file, change->frame) ||
          !r4k_preset_write_word(file, change->parameter) ||
          !r4k_preset_write_word(file, (uint16_t)change->value)) {
        return false;
      }
    }
    return true;
  }
  if (!b->edit.active) {
    return !b->edit.dry || fwrite(R4K_PRESET_DRY_MAGIC, 1, 8, file) == 8;
  }
  const char *magic = b->edit.dry ? R4K_AUTOMATION_DRY_MAGIC : R4K_AUTOMATION_MAGIC;
  return fwrite(magic, 1, 8, file) == 8 && r4k_preset_write_word(file, b->edit.frame) &&
         r4k_preset_write_word(file, b->edit.parameter) &&
         r4k_preset_write_word(file, (uint16_t)b->edit.value);
}

static bool status_header(FILE *file, const bridge *b) {
  return !b->status || fwrite(R4K_STATUS_MAGIC, 1, 8, file) == 8;
}

static bool record_recall_load(bridge *b) {
  const uint8_t *preset = b->rom + b->recall - PRESET_HEADER_OFFSET;
  const uint8_t *effect_bytes = preset + PRESET_HEADER_OFFSET;
  const uint16_t effect = (uint16_t)((uint16_t)effect_bytes[0] << 8 | effect_bytes[1]);
  /* The cold setup shim sets the image-change flag, which suppresses unmute. */
  if (!store_u16(b->h8, DSP_RUNNING, 0) ||
      sim_write(b->h8, RECALL_STAGE, preset, PRESET_RECORD_SIZE) != PRESET_RECORD_SIZE ||
      !store_u16(b->h8, RECALL_PREVIOUS_EFFECT, effect) ||
      !run_function(b, RECALL_SELECT_DESCRIPTOR) || !set_reg(b->h8, SIM_H8300_R6_REGNUM, 1) ||
      !run_function(b, RECALL_MUTE) || !run_function(b, RECALL_LOAD)) {
    return false;
  }
  for (int tick = 0; tick <= RECALL_MUTE_TICKS; ++tick) {
    uint8_t count[2];
    const uint16_t expected = (uint16_t)(tick - RECALL_MUTE_TICKS);
    if (sim_read(b->h8, RECALL_MUTE_COUNTER, count, sizeof count) != sizeof count ||
        ((uint16_t)count[0] << 8 | count[1]) != expected) {
      fprintf(stderr, "unexpected recall mute countdown at tick %d\n", tick);
      return false;
    }
    if (tick < RECALL_MUTE_TICKS && !run_function(b, MIXER_TASK)) {
      return false;
    }
  }
  return true;
}

static bool record_audio_block(const bridge *b, audio_stream *stream) {
  r4k_dsp_input input = {0};
  if (!b->silent || (b->recall != 0 && stream->block >= RECALL_BLOCK)) {
    for (unsigned frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
      const uint32_t index = stream->block * R4K_DSP_FRAMES + frame;
      uint32_t words[R4K_DSP_CHANNELS] = {0, 0};
      if (stream->source == INPUT_SIGNAL) {
        r4k_signal_next(&stream->signal, &words[0], &words[1]);
      }
      const bool live = stream->source == INPUT_PRESET ||
                        (stream->source != INPUT_SILENCE && index < stream->input_frames);
      for (unsigned channel = 0; channel < R4K_DSP_CHANNELS; ++channel) {
        input.samples[channel][frame] =
            !live                            ? 0
            : stream->source == INPUT_PRESET ? r4k_preset_input_word(index, channel, stream->stress)
            : stream->source == INPUT_SIGNAL ? words[channel]
                                             : r4k_preset_input_word(index, channel, false);
      }
    }
  }
  uint32_t pending[2][R4K_DSP_FRAMES] = {{0}};
  if (stream->status && stream->status_address[0] != 0) {
    for (unsigned frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
      pending[0][frame] =
          r4k_dsp_read(stream->dsp, DSP56300_MEM_SPACE_Y, stream->status_address[0] + frame);
      pending[1][frame] =
          r4k_dsp_read(stream->dsp, DSP56300_MEM_SPACE_Y, stream->status_address[1] + frame);
    }
  }
  /* The wet tap sits before the mixer, so it stays live when either level is off. */
  r4k_dsp_input wet;
  r4k_dsp_output output;
  if (r4k_dsp_capture_wet(stream->dsp, &input, &wet, &output) != 0) {
    fputs("DSP image does not expose the wet capture point\n", stderr);
    return false;
  }
  for (unsigned frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
    const uint32_t left = output.samples[0][frame];
    const uint32_t right = output.samples[1][frame];
    const bool wet_frame = wet.samples[0][frame] != 0 || wet.samples[1][frame] != 0;
    stream->nonzero |= left != 0 || right != 0;
    stream->wet_nonzero |= wet_frame;
    for (unsigned channel = 0; channel < R4K_DSP_CHANNELS; ++channel) {
      stream->wet_hash = (stream->wet_hash ^ wet.samples[channel][frame]) * UINT64_C(0x100000001b3);
    }
    const uint32_t status0 =
        stream->status_address[0] != 0 ? pending[0][frame] : output.samples[2][frame];
    const uint32_t status1 =
        stream->status_address[1] != 0 ? pending[1][frame] : output.samples[3][frame];
    if (!r4k_preset_write_word(stream->file, left) || !r4k_preset_write_word(stream->file, right) ||
        (stream->status && (!r4k_preset_write_word(stream->file, status0) ||
                            !r4k_preset_write_word(stream->file, status1)))) {
      return false;
    }
  }
  ++stream->block;
  return true;
}

static bool record_aperture_input(bridge *b, FILE *file, unsigned blocks, bool status, bool stress,
                                  input_source source, uint32_t input_frames,
                                  const r4k_signal *signal, bool accept_silence) {
  audio_stream stream = {
      .file = file,
      .dsp = b->uninterleaved == NULL ? b->dsp : b->uninterleaved,
      .blocks = blocks,
      .status = status,
      .stress = stress,
      .accept_silence = accept_silence,
      .source = source,
      .input_frames = input_frames,
      .wet_hash = R4K_TEST_HASH_SEED,
  };
  if (signal != NULL) {
    stream.signal = *signal;
  }
  stream.status_address[0] = b->status_address[0];
  stream.status_address[1] = b->status_address[1];
  while (stream.block < blocks) {
    if (b->sequence.active) {
      const unsigned block = stream.block;
      for (unsigned i = 0; i < b->sequence.count; ++i) {
        const preset_edit *change = &b->sequence.change[i];
        if (change->frame / R4K_DSP_FRAMES != block) {
          continue;
        }
        b->stream = &stream;
        const bool ok = record_change(b, change->parameter, change->value);
        b->stream = NULL;
        if (!ok) {
          return false;
        }
        // cppcheck-suppress knownConditionTrueFalse -- a waiting knob records audio blocks
        if (stream.block != block) {
          fputs("sequence edit advanced the capture\n", stderr);
          return false;
        }
      }
    } else if (b->edit.active && stream.block == b->edit.frame / R4K_DSP_FRAMES) {
      b->stream = &stream;
      const bool ok = record_edit(b);
      b->stream = NULL;
      if (!ok) {
        return false;
      }
    }
    if ((b->recall != 0 && stream.block == RECALL_BLOCK && !record_recall_load(b)) ||
        !record_audio_block(b, &stream)) {
      return false;
    }
  }
  printf("wet hash %016" PRIx64 "\n", stream.wet_hash);
  if (b->silent || b->allow_silence || stream.accept_silence) {
    return true;
  }
  if (!stream.nonzero) {
    fputs("DSP audio output is silent\n", stderr);
    return false;
  }
  if (!stream.wet_nonzero) {
    fputs("DSP wet output is silent\n", stderr);
    return false;
  }
  return true;
}

static bool record_aperture(bridge *b, FILE *file, unsigned blocks, bool status, bool stress) {
  return record_aperture_input(b, file, blocks, status, stress, INPUT_PRESET,
                               blocks * R4K_DSP_FRAMES, NULL, false);
}

static bool preset_input_words(const r4k_dsp *dsp, FILE *file) {
  const Dsp56300MemSpace x = DSP56300_MEM_SPACE_X;
  const Dsp56300MemSpace y = DSP56300_MEM_SPACE_Y;
  if (r4k_dsp_read(dsp, DSP56300_MEM_SPACE_P, 0x6a9) != 0 || r4k_dsp_read(dsp, x, 0x781) ||
      r4k_dsp_read(dsp, y, 0x781) || r4k_dsp_read(dsp, x, 0x782) || r4k_dsp_read(dsp, y, 0x782)) {
    fputs("Ambiator preset input path is not in its reference state\n", stderr);
    return false;
  }
  enum { LIVE = 0x580, TARGET = LIVE + R4K_JOB_GAIN_WORDS };
  const uint32_t cursor = r4k_dsp_read(dsp, x, 0x15) - LIVE;
  if (cursor >= R4K_JOB_GAIN_WORDS || !r4k_preset_write_word(file, cursor) ||
      !r4k_preset_write_word(file, r4k_dsp_read(dsp, y, 5)) ||
      !r4k_preset_write_word(file, r4k_dsp_read(dsp, x, TARGET)) ||
      !r4k_preset_write_word(file, r4k_dsp_read(dsp, x, TARGET + 1))) {
    return false;
  }
  for (uint32_t i = 0; i < R4K_JOB_GAIN_WORDS; ++i) {
    if (!r4k_preset_write_word(file, r4k_dsp_read(dsp, y, LIVE + i)) ||
        !r4k_preset_write_word(file, r4k_dsp_read(dsp, y, TARGET + i))) {
      return false;
    }
  }
  return true;
}

static bool preset_audio(bridge *b, FILE *file, bool stress) {
  return preset_input_words(b->dsp, file) &&
         record_aperture(b, file, R4K_AMBIATOR_BOX_BLOCKS, b->status, stress);
}

typedef enum {
  SNAPSHOT_NONE,
  SNAPSHOT_XY,
  SNAPSHOT_ARENA,
  SNAPSHOT_PROGRAM,
  SNAPSHOT_TAPS
} snapshot_kind;

static bool record_taps(bridge *b, const char *path) {
  /* The VSS4 tap table the firmware copies into its FIR bank. */
  enum { VSS4_TAPS = 0x21d8aa, VSS4_TAP_BYTES = 240 };
  FILE *file = fopen(path, "wb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  uint8_t bytes[VSS4_TAP_BYTES];
  const bool ok = sim_read(b->h8, VSS4_TAPS, bytes, sizeof bytes) == sizeof bytes &&
                  fwrite(bytes, 1, sizeof bytes, file) == sizeof bytes;
  return fclose(file) == 0 && ok;
}

static bool record_state(const r4k_dsp *dsp, const char *path, snapshot_kind kind) {
  FILE *file = fopen(path, "wb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  if (kind == SNAPSHOT_PROGRAM) {
    bool ok = true;
    for (uint32_t address = 0; ok && address < 0x1000; ++address) {
      ok = r4k_preset_write_word(file, r4k_dsp_read(dsp, DSP56300_MEM_SPACE_P, address));
    }
    return fclose(file) == 0 && ok;
  }
  bool ok = fwrite(kind == SNAPSHOT_ARENA ? "R4KXY002" : "R4KXY001", 1, 8, file) == 8;
  const Dsp56300MemSpace banks[] = {DSP56300_MEM_SPACE_X, DSP56300_MEM_SPACE_Y};
  for (size_t bank = 0; bank < sizeof(banks) / sizeof(*banks); ++bank) {
    for (uint32_t address = 0; ok && address < 0x800; ++address) {
      ok = r4k_preset_write_word(file, r4k_dsp_read(dsp, banks[bank], address));
    }
  }
  if (kind == SNAPSHOT_ARENA) {
    for (size_t bank = 0; bank < sizeof(banks) / sizeof(*banks); ++bank) {
      for (uint32_t address = 0x180000; ok && address < 0x200000; ++address) {
        ok = r4k_preset_write_word(file, r4k_dsp_read(dsp, banks[bank], address));
      }
    }
  }
  return fclose(file) == 0 && ok;
}

static bool record_params(FILE *file, const uint8_t *words) {
  for (size_t i = 0; i < R4K_AMBIATOR_PARAM_COUNT; ++i) {
    if (!r4k_preset_write_word(file, (uint32_t)words[2 * i] << 8 | words[2 * i + 1])) {
      return false;
    }
  }
  return true;
}

static bool record_audio(bridge *b, const char *path, unsigned hz, const uint8_t *words,
                         bool stress) {
  FILE *file = fopen(path, "wb");
  if (!file) {
    perror(path);
    return false;
  }
  const bool ok = status_header(file, b) && edit_header(file, b) &&
                  fwrite(R4K_AMBIATOR_BOX_MAGIC, 1, 8, file) == 8 &&
                  r4k_preset_write_rate(file, hz, stress) && record_params(file, words) &&
                  preset_layout(b->dsp, file) && preset_resampler(b->dsp, file) &&
                  preset_audio(b, file, stress);
  return fclose(file) == 0 && ok;
}

enum {
  VSS4_ID = 2,
  VSS4TS_ID = 3,
  VSS3_ID = 4,
  REVERB4_ID = 6,
  DVR2_ID = 7,
  NONLIN2_ID = 8,
  AMBIATOR_ID = 9,
};

static bool settle_dvr2(r4k_dsp *dsp) {
  for (unsigned block = 0; block < R4K_DVR2_STARTUP_BLOCKS; ++block) {
    if (!advance(dsp)) {
      return false;
    }
  }
  return true;
}

static bool record_preset_audio(bridge *b, const char *path, unsigned hz, const uint8_t *words,
                                unsigned algorithm, bool stress) {
  const bool vss3 = algorithm == VSS3_ID;
  const bool dvr2 = algorithm == DVR2_ID;
  bool sequence_pan = false;
  for (unsigned i = 0; b->sequence.active && i < b->sequence.count; ++i) {
    sequence_pan |= b->sequence.change[i].parameter == 33;
  }
  const bool extended =
      algorithm == VSS4_ID && (b->edit.dry || (b->edit.active && b->edit.parameter == 33) ||
                               (b->sequence.active && (b->sequence.dry || sequence_pan)));
  const char *magic = vss3       ? R4K_VSS3_PRESET_MAGIC
                      : dvr2     ? R4K_DVR2_PRESET_MAGIC
                      : extended ? R4K_VSS4_PAN_MAGIC
                                 : R4K_VSS4_PRESET_MAGIC;
  const size_t size = vss3   ? R4K_VSS3_VALUE_BYTES
                      : dvr2 ? R4K_DVR2_PAYLOAD_BYTES
                             : R4K_VSS4_PAYLOAD_BYTES + 2u * (unsigned)extended;
  FILE *file = fopen(path, "wb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  const bool ok = status_header(file, b) && edit_header(file, b) &&
                  fwrite(magic, 1, 8, file) == 8 && r4k_preset_write_word(file, hz) &&
                  r4k_preset_write_word(file, stress) && fwrite(words, 1, size, file) == size &&
                  record_aperture(b, file, R4K_PRESET_BLOCKS, true, stress);
  return fclose(file) == 0 && ok;
}

static bool settle_direct_audio(r4k_dsp *dsp, unsigned algorithm) {
  const uint32_t live = algorithm == VSS4TS_ID ? 0x580 : algorithm == NONLIN2_ID ? 0x500 : 0x400;
  for (uint32_t slot = 0; slot < 16; ++slot) {
    if (r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, live + slot) !=
        r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, live + 16 + slot)) {
      fputs("DSP mixer did not settle\n", stderr);
      return false;
    }
  }
  if (algorithm == REVERB4_ID) {
    /* Remove modulation phase accrued during the bridge's silent setup blocks. */
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x2ce, 0);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x2d7, 0);
  } else if (algorithm == VSS4TS_ID) {
    /* The bridge runs the delay and FIR rings while loading the preset. */
    static const uint32_t address[] = {0x14, 0x15, 0x16, 0x17, 0x44, 0x49, 0x4a, 0x4c};
    static const uint32_t initial[] = {0x400,    0x500,    0x480,    0x500,
                                       0x180000, 0x190000, 0x198000, 0x1a0000};
    for (size_t i = 0; i < sizeof(address) / sizeof(*address); ++i) {
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, address[i], initial[i]);
    }
  }
  return true;
}

static bool record_direct_audio(bridge *b, const char *path, unsigned hz, const uint8_t *words,
                                unsigned algorithm, bool stress) {
  if (!settle_direct_audio(b->dsp, algorithm)) {
    return false;
  }
  FILE *file = fopen(path, "wb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  const char *magic = algorithm == VSS4TS_ID    ? R4K_VSS4TS_PRESET_MAGIC
                      : algorithm == NONLIN2_ID ? R4K_NONLIN2_PRESET_MAGIC
                                                : R4K_REVERB4_PRESET_MAGIC;
  const size_t size = algorithm == VSS4TS_ID    ? R4K_VSS4TS_PAYLOAD_BYTES
                      : algorithm == NONLIN2_ID ? R4K_NONLIN2_PAYLOAD_BYTES
                                                : 2 * R4K_REVERB4_PRESET_WORDS;
  const bool ok = status_header(file, b) && edit_header(file, b) &&
                  fwrite(magic, 1, 8, file) == 8 && r4k_preset_write_rate(file, hz, stress) &&
                  fwrite(words, 1, size, file) == size &&
                  record_aperture(b, file, R4K_PRESET_BLOCKS, b->status, stress);
  return fclose(file) == 0 && ok;
}

static bool verify_swf(bridge *b, const char *path) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  const uint32_t entry[] = {0x126f8, 0x1267c, 0x4fcc8, 0x4fe4e, 0x51096, 0x12802};
  uint8_t data[8];
  bool ok = r4k_fixture_header(file, "R4KHM003");
  for (size_t op = 0; ok && op < sizeof(entry) / sizeof(*entry); ++op) {
    for (unsigned i = 0; ok && i < 64; ++i) {
      ok = fread(data, 1, sizeof(data), file) == sizeof(data) &&
           set_reg(b->h8, SIM_H8300_R6_REGNUM, r4k_preset_be32(data)) && run_function(b, entry[op]);
      if (ok) {
        const uint32_t actual = reg(b->h8, SIM_H8300_R6_REGNUM);
        const uint32_t expected = r4k_preset_be32(data + 4);
        if (actual != expected) {
          fprintf(stderr,
                  "H8 function %06" PRIx32 " trial %u: expected %08" PRIx32 ", got %08" PRIx32 "\n",
                  entry[op], i, expected, actual);
          ok = false;
        }
      }
    }
  }
  ok = ok && fgetc(file) == EOF && !ferror(file);
  return fclose(file) == 0 && ok;
}

static unsigned parse_rate(const char *text) {
  if (strcmp(text, "44.1") == 0) {
    return 44100;
  }
  if (strcmp(text, "48") == 0) {
    return 48000;
  }
  if (strcmp(text, "88.2") == 0) {
    return 88200;
  }
  return strcmp(text, "96") == 0 ? 96000 : 0;
}

static bool parse_edit(const char *parameter, const char *value, preset_edit *edit) {
  char *end;
  errno = 0;
  const unsigned long slot = strtoul(parameter, &end, 10);
  if (errno != 0 || end == parameter || *end != '\0' || slot >= 81) {
    return false;
  }
  const long word = strtol(value, &end, 10);
  if (errno != 0 || end == value || *end != '\0' || word < INT16_MIN || word > INT16_MAX) {
    return false;
  }
  *edit = (preset_edit){.parameter = (unsigned)slot, .value = (int)word, .active = true};
  return true;
}

static unsigned algorithm_words(unsigned algorithm) {
  /* Preset payload sizes, as the fixture readers take them. */
  switch (algorithm) {
  case AMBIATOR_ID:
    return 9;
  case REVERB4_ID:
    return 14;
  case NONLIN2_ID:
    return 15;
  case DVR2_ID:
    return 35;
  case VSS3_ID:
    return 52;
  case VSS4_ID:
    return 34;
  default:
    return 81;
  }
}

/* NULL when the edit changes the payload. A value the firmware clamps back to the current knob is
 * not detectable here. */
static const char *edit_error(const preset_edit *edit, unsigned algorithm, const uint8_t *values) {
  if (edit->parameter >= algorithm_words(algorithm)) {
    return "edit parameter is outside the preset";
  }
  const uint8_t *word = values + 2 * edit->parameter;
  return ((uint32_t)word[0] << 8 | word[1]) == (uint16_t)edit->value
             ? "edit value matches the preset value"
             : NULL;
}

static unsigned preset_words(unsigned algorithm) {
  /* The preset words a coverage fixture holds, without VSS4's optional Dry Pan word. */
  switch (algorithm) {
  case AMBIATOR_ID:
    return 9;
  case REVERB4_ID:
    return 14;
  case NONLIN2_ID:
    return 15;
  case DVR2_ID:
    return 35;
  case VSS3_ID:
    return 52;
  case VSS4_ID:
    return 33;
  default:
    return 81;
  }
}

static bool record_coverage_audio(bridge *b, const char *path, unsigned hz, const uint8_t *words,
                                  unsigned algorithm, unsigned mode, unsigned input_blocks,
                                  unsigned tail_blocks) {
  const unsigned blocks = input_blocks + tail_blocks;
  const bool base_status = algorithm == VSS3_ID || algorithm == VSS4_ID || algorithm == DVR2_ID;
  const bool status = base_status || b->status;
  const input_source source = mode == R4K_AUDIO_SIGNAL    ? INPUT_SIGNAL
                              : mode == R4K_AUDIO_IMPULSE ? INPUT_IMPULSE
                                                          : INPUT_SILENCE;
  if (algorithm != AMBIATOR_ID && !base_status && !settle_direct_audio(b->dsp, algorithm)) {
    return false;
  }
  r4k_signal signal;
  r4k_signal_init(&signal, hz);
  FILE *file = fopen(path, "wb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  const size_t size = 2u * preset_words(algorithm);
  bool ok = status_header(file, b) && fwrite(R4K_AUDIO_MAGIC, 1, 8, file) == 8 &&
            r4k_preset_write_word(file, algorithm) && r4k_preset_write_word(file, mode) &&
            r4k_preset_write_word(file, input_blocks) && r4k_preset_write_word(file, tail_blocks) &&
            r4k_preset_write_rate(file, hz, false) && fwrite(words, 1, size, file) == size;
  if (ok && algorithm == AMBIATOR_ID) {
    ok = preset_layout(b->dsp, file) && preset_resampler(b->dsp, file) &&
         preset_input_words(b->dsp, file);
  }
  ok = ok &&
       record_aperture_input(b, file, blocks, status, false, source, input_blocks * R4K_DSP_FRAMES,
                             &signal, mode == R4K_AUDIO_SILENCE);
  return fclose(file) == 0 && ok;
}

static bool record_recall(bridge *b, const char *path) {
  FILE *file = fopen(path, "wb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  const bool ok = record_aperture(b, file, 2 * RECALL_BLOCK, false, true);
  return fclose(file) == 0 && ok;
}

static bool verify_design_case(bridge *b, FILE *file) {
  enum { GAIN_ROWS = 0xd7564, ROW_SIZE = 0x22, CASE_STACK = STACK - 0x14, DESIGN = 0x21ee60 };
  uint8_t input[76];
  if (fread(input, 1, sizeof input, file) != sizeof input || input[0] > 8 || input[1] > 7 ||
      input[2] > 60 || input[3] > 3) {
    return false;
  }
  unsigned row;
  for (row = 0; row < 6; ++row) {
    const uint8_t *gain = b->rom + GAIN_ROWS - ROM_BASE + row * ROW_SIZE;
    if (memcmp(gain, input + 4, 4) == 0 && memcmp(gain + 10, input + 8, 4) == 0 &&
        memcmp(gain + 22, input + 12, 4) == 0) {
      break;
    }
  }
  if (row == 6 || !store_u16(b->h8, SAMPLE_RATE, 0x12c0) || !store_u16(b->h8, DSP_RUNNING, 1) ||
      !store(b->h8, 0x21ef60, DESIGN) || !store_u16(b->h8, DESIGN + 2, (uint16_t)(input[2] - 30)) ||
      !store_u16(b->h8, DESIGN + 8, input[3]) || !store_u16(b->h8, DESIGN + 10, input[0]) ||
      !store_u16(b->h8, DESIGN + 12, (uint16_t)row) || !store(b->h8, CASE_STACK + 4, 0) ||
      !store(b->h8, CASE_STACK + 8, 0)) {
    return false;
  }
  for (unsigned i = 0; i < 15; ++i) {
    if (!store(b->h8, 0x21ef12 + 4 * i, r4k_preset_be32(input + 16 + 4 * i))) {
      return false;
    }
  }
  const uint32_t base = 0x215 + 24u * input[1];
  uint32_t expected[18];
  for (unsigned i = 0; i < 18; ++i) {
    if (!r4k_preset_read_word(file, &expected[i])) {
      return false;
    }
    r4k_dsp_write(b->dsp, DSP56300_MEM_SPACE_X, base + (i + 3) % 18, expected[i] ^ 1u);
  }
  if (!set_reg(b->h8, SIM_H8300_R6_REGNUM, input[1]) ||
      !run_function_at(b, AMBIATOR_UPDATE_LINE, CASE_STACK)) {
    return false;
  }
  for (unsigned i = 0; i < 18; ++i) {
    const uint32_t address = base + (i + 3) % 18;
    if (expected[i] != r4k_dsp_read(b->dsp, DSP56300_MEM_SPACE_X, address)) {
      fprintf(stderr, "H8 Ambiator line %u: write to X:%03x differs\n", input[1], address);
      return false;
    }
  }
  return true;
}

static bool verify_design(bridge *b, const char *path) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  bool ok = r4k_fixture_header(file, "R4KAC001");
  for (unsigned i = 0; ok && i < 64; ++i) {
    ok = verify_design_case(b, file);
    if (!ok) {
      fprintf(stderr, "%s: H8 design case %u failed\n", path, i);
    }
  }
  ok = ok && fgetc(file) == EOF && !ferror(file);
  return fclose(file) == 0 && ok;
}

static int record_stage(int argc, char **argv) {
#define R4K_RECORD_DISPATCH(name)                                                                  \
  if (strcmp(argv[0], #name) == 0) {                                                               \
    return r4k_record_##name(argc, argv);                                                          \
  }
  R4K_RECORD_STAGES(R4K_RECORD_DISPATCH)
#undef R4K_RECORD_DISPATCH
  fprintf(stderr, "unknown DSP stage: %s\n", argv[0]);
  return EXIT_FAILURE;
}

int main(int argc, char **argv) {
  if (argc >= 3 && strcmp(argv[1], "--stage") == 0) {
    return record_stage(argc - 2, argv + 2);
  }
  char program[] = "r4k_record";
  char machine[] = "--h8300h";
  char *sim_args[] = {program, machine, NULL};
  static uint8_t wiz[WIZ_SIZE];
  if (argc == 4 && strcmp(argv[1], "--swf") == 0) {
    default_callback.init(&default_callback);
    bridge b = {.h8 = sim_open(SIM_OPEN_STANDALONE, &default_callback, NULL, sim_args)};
    const bool ok = b.h8 != NULL && load_h8(&b, wiz, argv[2]) && verify_swf(&b, argv[3]);
    if (b.h8 != NULL) {
      sim_close(b.h8, 0);
    }
    puts(ok ? "H8 math fixture: 384 firmware calls match" : "H8 math fixture verification failed");
    return ok ? 0 : 1;
  }
  if (argc == 5 && strcmp(argv[1], "--ambiator-design") == 0) {
    default_callback.init(&default_callback);
    bridge b = {.h8 = sim_open(SIM_OPEN_STANDALONE, &default_callback, NULL, sim_args),
                .dsp = r4k_dsp_create(argv[3]),
                .writes = tmpfile(),
                .rom = wiz,
                .editing = true};
    const bool ok = b.h8 != NULL && b.dsp != NULL && b.writes != NULL &&
                    load_h8(&b, wiz, argv[2]) && verify_design(&b, argv[4]);
    if (b.h8 != NULL) {
      sim_close(b.h8, 0);
    }
    r4k_dsp_destroy(b.dsp);
    if (b.writes != NULL) {
      fclose(b.writes);
    }
    puts(ok ? "Ambiator line design: 64 H8 cases match" : "H8 line design verification failed");
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  snapshot_kind snapshot = SNAPSHOT_NONE;
  bool silent = false;
  bool allow_silence = false;
  bool dry = false;
  bool status = false;
  bool writes_pc = false;
  preset_edit initial[R4K_VSS4TS_PAYLOAD_BYTES / 2u];
  unsigned initial_count = 0;
  preset_sequence sequence = {0};
  bool coverage = false;
  unsigned coverage_mode = 0;
  unsigned coverage_input = 0;
  unsigned coverage_tail = 0;
  unsigned edit_frame = 0;
  for (int i = 6; i < argc; ++i) {
    if (strcmp(argv[i], "--edit-at") == 0) {
      if (i > argc - 4) {
        fputs("--edit-at needs a frame, a parameter and a value\n", stderr);
        return 1;
      }
      if (sequence.count >= R4K_EDITS_MAX) {
        fputs("too many --edit-at edits\n", stderr);
        return 1;
      }
      char *end;
      errno = 0;
      const unsigned long frame = strtoul(argv[i + 1], &end, 10);
      preset_edit change;
      if (errno != 0 || end == argv[i + 1] || *end != '\0' || frame > (unsigned long)WORD_MASK ||
          !parse_edit(argv[i + 2], argv[i + 3], &change)) {
        fputs("invalid --edit-at frame, parameter or value\n", stderr);
        return 1;
      }
      change.frame = (unsigned)frame;
      sequence.change[sequence.count++] = change;
      sequence.active = true;
      memmove(argv + i, argv + i + 4, (size_t)(argc - i - 4) * sizeof *argv);
      argc -= 4;
      --i;
      continue;
    }
    if (strcmp(argv[i], "--edit-frame") == 0) {
      if (edit_frame != 0 || i > argc - 2) {
        fputs("--edit-frame requires one frame number\n", stderr);
        return 1;
      }
      char *end;
      errno = 0;
      const unsigned long frame = strtoul(argv[i + 1], &end, 10);
      if (errno != 0 || end == argv[i + 1] || *end != '\0' || frame == 0 ||
          frame >= R4K_PRESET_BLOCKS * R4K_DSP_FRAMES) {
        fputs("invalid edit frame\n", stderr);
        return 1;
      }
      edit_frame = (unsigned)frame;
      memmove(argv + i, argv + i + 2, (size_t)(argc - i - 2) * sizeof *argv);
      argc -= 2;
      --i;
      continue;
    }
    if (strcmp(argv[i], "--audio") == 0) {
      if (coverage) {
        fputs("--audio is given twice\n", stderr);
        return 1;
      }
      if (i > argc - 4) {
        fputs("--audio needs a mode, an input block count and a tail block count\n", stderr);
        return 1;
      }
      char *end;
      errno = 0;
      const unsigned long input = strtoul(argv[i + 2], &end, 10);
      if (errno != 0 || end == argv[i + 2] || *end != '\0' || input == 0 ||
          input > R4K_AUDIO_BLOCKS_MAX) {
        fputs("invalid audio input block count\n", stderr);
        return 1;
      }
      errno = 0;
      const unsigned long tail = strtoul(argv[i + 3], &end, 10);
      if (errno != 0 || end == argv[i + 3] || *end != '\0' || tail > R4K_AUDIO_BLOCKS_MAX ||
          input + tail > R4K_AUDIO_BLOCKS_MAX) {
        fputs("invalid audio tail block count\n", stderr);
        return 1;
      }
      const char *mode = argv[i + 1];
      coverage_mode = strcmp(mode, "signal") == 0    ? R4K_AUDIO_SIGNAL
                      : strcmp(mode, "impulse") == 0 ? R4K_AUDIO_IMPULSE
                      : strcmp(mode, "silence") == 0 ? R4K_AUDIO_SILENCE
                                                     : R4K_AUDIO_MODE_COUNT;
      if (coverage_mode == R4K_AUDIO_MODE_COUNT) {
        fputs("audio input must be signal, impulse or silence\n", stderr);
        return 1;
      }
      coverage = true;
      coverage_input = (unsigned)input;
      coverage_tail = (unsigned)tail;
      memmove(argv + i, argv + i + 4, (size_t)(argc - i - 4) * sizeof *argv);
      argc -= 4;
      --i;
      continue;
    }
    if (strcmp(argv[i], "--set") == 0) {
      if (initial_count >= sizeof initial / sizeof *initial || i > argc - 3 ||
          !parse_edit(argv[i + 1], argv[i + 2], &initial[initial_count])) {
        fputs("invalid initial preset word\n", stderr);
        return 1;
      }
      ++initial_count;
      memmove(argv + i, argv + i + 3, (size_t)(argc - i - 3) * sizeof *argv);
      argc -= 3;
      --i;
      continue;
    }
    if (strcmp(argv[i], "--silent") == 0 || strcmp(argv[i], "--dry") == 0 ||
        strcmp(argv[i], "--allow-silence") == 0 || strcmp(argv[i], "--status") == 0 ||
        strcmp(argv[i], "--writes-pc") == 0) {
      writes_pc |= strcmp(argv[i], "--writes-pc") == 0;
      allow_silence |= strcmp(argv[i], "--allow-silence") == 0;
      silent |= strcmp(argv[i], "--silent") == 0;
      dry |= strcmp(argv[i], "--dry") == 0;
      status |= strcmp(argv[i], "--status") == 0;
      memmove(argv + i, argv + i + 1, (size_t)(argc - i - 1) * sizeof *argv);
      --argc;
      --i;
    }
  }
  const char *aperture = argc == 7 ? argv[6] : NULL;
  bool settled = false;
  bool stress = false;
  uint32_t recall = 0;
  preset_edit edit = {0};
  if (argc == 9 && strcmp(argv[6], "--recall") == 0) {
    char *end;
    errno = 0;
    const unsigned long target = strtoul(argv[7], &end, 0);
    if (errno != 0 || end == argv[7] || *end != '\0' || target < PRESET_HEADER_OFFSET ||
        target > WIZ_SIZE - (PRESET_RECORD_SIZE - PRESET_HEADER_OFFSET)) {
      fputs("invalid recall preset offset\n", stderr);
      return 1;
    }
    recall = (uint32_t)target;
    aperture = argv[8];
  }
  if (argc == 10 && (strcmp(argv[6], "--edit") == 0 || strcmp(argv[6], "--edit-dry") == 0) &&
      parse_edit(argv[7], argv[8], &edit)) {
    edit.dry = strcmp(argv[6], "--edit-dry") == 0;
    aperture = argv[9];
    settled = true;
    stress = true;
  }
  if (argc == 8) {
    if (strcmp(argv[6], "--snapshot") == 0) {
      snapshot = SNAPSHOT_XY;
    } else if (strcmp(argv[6], "--snapshot-arena") == 0) {
      snapshot = SNAPSHOT_ARENA;
    } else if (strcmp(argv[6], "--snapshot-program") == 0) {
      snapshot = SNAPSHOT_PROGRAM;
    } else if (strcmp(argv[6], "--snapshot-taps") == 0) {
      snapshot = SNAPSHOT_TAPS;
    } else if (strcmp(argv[6], "--settled") == 0) {
      aperture = argv[7];
      settled = true;
    } else if (strcmp(argv[6], "--stress") == 0) {
      aperture = argv[7];
      settled = true;
      stress = true;
    }
  }
  edit.dry |= dry;
  sequence.dry = dry;
  edit.frame = edit_frame == 0 ? EDIT_FRAME_DEFAULT : edit_frame;
  if (edit_frame != 0 && !edit.active && !sequence.active) {
    fputs("--edit-frame requires --edit or --edit-dry\n", stderr);
    return 1;
  }
  if (sequence.active && (edit.active || edit_frame != 0 || coverage || recall != 0 ||
                          snapshot != SNAPSHOT_NONE || silent || argc != 7)) {
    fputs("--edit-at does not take another recording form\n", stderr);
    return 1;
  }
  if (sequence.active) {
    settled = true;
    stress = true;
  }
  if (coverage && (silent || dry || argc != 7)) {
    fputs("--audio does not take --silent, --dry or another recording form\n", stderr);
    return 1;
  }
  if (status && (silent || recall != 0 || snapshot != SNAPSHOT_NONE)) {
    fputs("--status does not take --silent, a recall or a snapshot\n", stderr);
    return 1;
  }
  if (argc != 6 && aperture == NULL && snapshot == SNAPSHOT_NONE) {
    fprintf(
        stderr,
        "usage: %s v111.wiz dsp.be24.bin preset_offset 44.1|48|88.2|96 writes.csv "
        "[preset.u24be | --settled preset.u24be | --stress preset.u24be | --snapshot xy.u24be | "
        "--snapshot-arena xy.u24be | --snapshot-program p.be24.bin | --snapshot-taps taps.bin | "
        "--edit[-dry] parameter value preset.u24be | --recall preset_offset stereo.be24 | "
        "--audio signal|impulse|silence input_blocks tail_blocks coverage.u24be | "
        "--edit-at frame parameter value [--edit-at frame parameter value ...] sequence.u24be] "
        "[--set parameter value] [--edit-frame frame] [--dry] [--silent] [--allow-silence] "
        "[--status]\n",
        argv[0]);
    return 1;
  }
  char *end;
  errno = 0;
  const unsigned long params = strtoul(argv[3], &end, 0);
  const unsigned hz = parse_rate(argv[4]);
  if (errno != 0 || end == argv[3] || *end != '\0' || params < PRESET_HEADER_OFFSET ||
      params > WIZ_SIZE - (PRESET_RECORD_SIZE - PRESET_HEADER_OFFSET) || hz == 0) {
    fputs("invalid preset offset or sample rate\n", stderr);
    return 1;
  }
  default_callback.init(&default_callback);
  bridge b = {
      .h8 = sim_open(SIM_OPEN_STANDALONE, &default_callback, NULL, sim_args),
      .dsp = r4k_dsp_create(argv[2]),
      .rom = wiz,
      .edit = edit,
      .sequence = sequence,
      .status = status,
      .recall = recall,
      .silent = silent,
      .allow_silence = allow_silence,
      .writes_pc = writes_pc,
  };
  bool ok = b.h8 != NULL && b.dsp != NULL && load_h8(&b, wiz, argv[1]);
  if (ok && recall != 0 &&
      (r4k_preset_be32(wiz + recall - PRESET_HEADER_OFFSET + 0x60) != PRESET_MAGIC ||
       memcmp(wiz + params, wiz + recall, 2) != 0)) {
    fputs("recall requires a valid preset of the same effect\n", stderr);
    ok = false;
  }
  const unsigned algorithm = wiz[params + 1];
  const unsigned preset_count = coverage ? preset_words(algorithm) : algorithm_words(algorithm);
  for (unsigned i = 0; ok && i < initial_count; ++i) {
    const preset_edit *change = &initial[i];
    if (change->parameter >= preset_count) {
      fputs("initial parameter is outside the preset\n", stderr);
      ok = false;
    } else {
      const uint32_t offset = (uint32_t)params + PRESET_VALUES_OFFSET + 2u * change->parameter;
      uint8_t *word = wiz + offset;
      const uint16_t value = (uint16_t)change->value;
      word[0] = (uint8_t)(value >> 8);
      word[1] = (uint8_t)value;
      ok = sim_write(b.h8, ROM_BASE + offset, word, 2) == 2;
    }
  }
  ok = ok && load_preset(&b, wiz, (uint32_t)params, hz) && r4k_dsp_boot(b.dsp) == 0 &&
       r4k_dsp_start(b.dsp) == 0;
  if (ok && edit.active) {
    const char *error = edit_error(&edit, algorithm, wiz + params + PRESET_VALUES_OFFSET);
    if (error != NULL) {
      fprintf(stderr, "%s\n", error);
      ok = false;
    }
  }
  const bool ambiator = algorithm == AMBIATOR_ID;
  if (ok && status) {
    if (algorithm == NONLIN2_ID) {
      b.status_address[0] = 0x524;
      b.status_address[1] = 0x52c;
    } else if (algorithm == VSS4TS_ID || algorithm == AMBIATOR_ID) {
      b.status_address[0] = 0x5a4;
      b.status_address[1] = 0x5ac;
    } else if (algorithm != REVERB4_ID) {
      fputs("status streams are not supported for this effect\n", stderr);
      ok = false;
    }
  }
  if (ok && edit.active && ambiator && edit.frame >= R4K_AMBIATOR_BOX_BLOCKS * R4K_DSP_FRAMES) {
    fputs("edit frame is outside the Ambiator capture\n", stderr);
    ok = false;
  }
  if (ok && sequence.active) {
    const unsigned words = algorithm_words(algorithm);
    const unsigned capture =
        (ambiator ? R4K_AMBIATOR_BOX_BLOCKS : R4K_PRESET_BLOCKS) * R4K_DSP_FRAMES;
    for (unsigned i = 0; i < sequence.count; ++i) {
      const preset_edit *change = &sequence.change[i];
      if (change->parameter >= words || change->frame >= capture) {
        fprintf(stderr, "sequence edit %u is outside the preset or capture\n", i);
        ok = false;
      } else if (ambiator && change->parameter == R4K_AMBIATOR_PARAM_DIFFUSION) {
        fputs("Ambiator Diffusion edits are not supported in a sequence\n", stderr);
        ok = false;
      }
    }
  }
  b.edit.ambiator = ambiator;
  const bool status_streams = algorithm == VSS3_ID || algorithm == VSS4_ID || algorithm == DVR2_ID;
  const bool vss3_preset = aperture != NULL && algorithm == VSS3_ID;
  const bool vss4_preset = aperture != NULL && algorithm == VSS4_ID;
  if (ok && aperture != NULL && algorithm == DVR2_ID) {
    /* The host still gets readbacks from the running DSP. The second DSP receives
     * resolved writes without audio blocks between transfers. */
    b.uninterleaved = r4k_dsp_create(argv[2]);
    ok = b.uninterleaved != NULL && r4k_dsp_boot(b.uninterleaved) == 0 &&
         r4k_dsp_start(b.uninterleaved) == 0;
  }
  if (ok && aperture != NULL && !ambiator && !status_streams && algorithm != NONLIN2_ID &&
      algorithm != REVERB4_ID && algorithm != VSS4TS_ID) {
    fputs("unsupported aperture fixture algorithm\n", stderr);
    ok = false;
  }
  if (ok) {
    b.writes = fopen(argv[5], "w");
    ok = b.writes != NULL &&
         fputs(writes_pc ? "space,address,word,caller\n" : "space,address,word\n", b.writes) >= 0 &&
         apply_system_trims(&b, wiz + SYSTEM_PRESET - ROM_BASE) &&
         (vss3_preset   ? configure_vss3(&b, wiz)
          : vss4_preset ? configure_vss4(&b, wiz, hz > 48000)
                        : configure(&b, wiz)) &&
         (b.uninterleaved == NULL ? settle(b.dsp, b.mixer) : settle_dvr2(b.uninterleaved)) &&
         (snapshot == SNAPSHOT_NONE ||
          (snapshot == SNAPSHOT_TAPS ? record_taps(&b, argv[7])
                                     : record_state(b.dsp, argv[7], snapshot)));
    if (ok && aperture != NULL) {
      const uint8_t *values = wiz + params + PRESET_VALUES_OFFSET;
      if (recall != 0) {
        ok = (!ambiator || ambiator_settled(b.dsp)) && record_recall(&b, aperture);
      } else if (coverage) {
        ok = (!ambiator || ambiator_settled(b.dsp)) &&
             record_coverage_audio(&b, aperture, hz, values, algorithm, coverage_mode,
                                   coverage_input, coverage_tail);
      } else if (ambiator) {
        ok = !settled || ambiator_settled(b.dsp);
        if (edit.active || sequence.active) {
          /* Align the free-running jobs with native initialization before any audio enters. */
          r4k_dsp_write(b.dsp, DSP56300_MEM_SPACE_Y, 0x0b, 0x200);
          r4k_dsp_write(b.dsp, DSP56300_MEM_SPACE_X, 0x15, 0x580);
          if (edit.active && edit.parameter == R4K_AMBIATOR_PARAM_DIFFUSION) {
            /* Changing the modulo exposes the initial rotation of the silent rings. */
            for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
              for (unsigned stage = 0; stage < R4K_AMBIATOR_DIFFUSERS; ++stage) {
                const unsigned slot = line * R4K_AMBIATOR_DIFFUSERS + stage;
                r4k_dsp_write(b.dsp, DSP56300_MEM_SPACE_X, 0x10f + 15 * line + stage,
                              R4K_AMBIATOR_BOX_BASE + R4K_AMBIATOR_ALLPASS_SLOT_WORDS * slot);
              }
            }
          }
        }
        ok = ok && record_audio(&b, aperture, hz, values, stress);
      } else if (status_streams) {
        if ((edit.active || sequence.active) && algorithm == VSS3_ID) {
          /* Use the native gain-job phase after the variable-length H8 load. */
          r4k_dsp_write(b.dsp, DSP56300_MEM_SPACE_X, 0x20, 0x480);
        }
        ok = record_preset_audio(&b, aperture, hz, values, algorithm, stress);
      } else {
        if ((edit.active || sequence.active) && algorithm == NONLIN2_ID) {
          r4k_dsp_write(b.dsp, DSP56300_MEM_SPACE_X, 0x14, 0x500);
        } else if ((edit.active || sequence.active) && algorithm == REVERB4_ID) {
          r4k_dsp_write(b.dsp, DSP56300_MEM_SPACE_X, 0x19, 0x400);
        } else if ((edit.active || sequence.active) && algorithm == VSS4TS_ID) {
          r4k_dsp_write(b.dsp, DSP56300_MEM_SPACE_X, 0x1e, 0x580);
        }
        ok = record_direct_audio(&b, aperture, hz, values, algorithm, stress);
      }
    } else if (ok && snapshot != SNAPSHOT_TAPS) {
      ok = render(b.dsp);
    }
    if (b.writes != NULL && fclose(b.writes) != 0) {
      ok = false;
    }
  }
  if (b.h8 != NULL) {
    sim_close(b.h8, 0);
  }
  r4k_dsp_destroy(b.uninterleaved);
  r4k_dsp_destroy(b.dsp);
  if (!ok) {
    fputs("Preset reference capture failed\n", stderr);
  }
  return ok ? 0 : 1;
}
