#include "r4k_dsp.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#define X DSP56300_MEM_SPACE_X
#define Y DSP56300_MEM_SPACE_Y
#define P DSP56300_MEM_SPACE_P

enum {
  HOST_IO_BASE = 0x5100,
  DATA_WORDS = 0x200000,
  PROGRAM_WORDS = 0x1000,
  BOOT_IDLE = 0x160,
  BOOT_FLAGS = 0,
  BOOT_READY = 2,
  APP_READY = 8,
  APP_START = 16,
  AUDIO_VECTOR = 0x14,
  AUDIO_IRQ = AUDIO_VECTOR / 2,
  MIX_START = 0x1a2,
  STOP = 0x87,
  RUN_BLOCK = 50000,
  WORD_MASK = 0xffffff,
};

struct r4k_dsp {
  Dsp56300Jit *core;
  uint32_t x[DATA_WORDS];
  uint32_t y[DATA_WORDS];
  uint32_t p[PROGRAM_WORDS];
  uint32_t io[256];
  const r4k_dsp_input *input;
  r4k_dsp_output *output;
  size_t reads;
  size_t writes;
  bool wrong_address;
};

static Dsp56300MemoryRegion ram(uint32_t *words, uint32_t start, uint32_t end, uint32_t offset) {
  return (Dsp56300MemoryRegion){
      .start = start, .end = end, .kind = DSP56300_REGION_BUFFER, .data.buffer = {words, offset}};
}

/* Every stream has its own eight words, which the interrupt enters one word in. */
static uint32_t io_address(size_t index) {
  return HOST_IO_BASE + (uint32_t)(index - index % R4K_DSP_FRAMES + (index + 1) % R4K_DSP_FRAMES);
}

static uint32_t audio_read(void *opaque, uint32_t address) {
  r4k_dsp *dsp = opaque;
  if (dsp->input == NULL) {
    return 0;
  }
  size_t index = dsp->reads++;
  if (address != io_address(index) || index >= R4K_DSP_CHANNELS * R4K_DSP_FRAMES) {
    dsp->wrong_address = true;
    return 0;
  }
  return dsp->input->samples[index / R4K_DSP_FRAMES][index % R4K_DSP_FRAMES] & WORD_MASK;
}

static void audio_write(void *opaque, uint32_t address, uint32_t word) {
  r4k_dsp *dsp = opaque;
  if (dsp->output == NULL) {
    return;
  }
  size_t index = dsp->writes++;
  if (address != io_address(index) || index >= R4K_DSP_STREAMS * R4K_DSP_FRAMES) {
    dsp->wrong_address = true;
    return;
  }
  dsp->output->samples[index / R4K_DSP_FRAMES][index % R4K_DSP_FRAMES] = word & WORD_MASK;
}

static bool load_program(uint32_t *program, const char *path) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    return false;
  }
  size_t index = 0;
  size_t count;
  uint8_t bytes[3];
  while (index < PROGRAM_WORDS && (count = fread(bytes, 1, sizeof(bytes), file)) == sizeof(bytes)) {
    program[index++] = (uint32_t)bytes[0] << 16 | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2];
  }
  const bool end = index == PROGRAM_WORDS ? fgetc(file) == EOF : count == 0;
  const bool valid = index > BOOT_IDLE && end && !ferror(file);
  return fclose(file) == 0 && valid;
}

r4k_dsp *r4k_dsp_create(const char *path) {
  r4k_dsp *dsp = calloc(1, sizeof(*dsp));
  if (dsp == NULL) {
    return NULL;
  }
  if (!load_program(dsp->p, path)) {
    free(dsp);
    return NULL;
  }
  const Dsp56300MemoryRegion audio = {
      .start = HOST_IO_BASE,
      .end = HOST_IO_BASE + R4K_DSP_STREAMS * R4K_DSP_FRAMES,
      .kind = DSP56300_REGION_CALLBACK,
      .data.callback = {dsp, audio_read, audio_write},
  };
  const Dsp56300MemoryRegion x[] = {
      ram(dsp->x, 0, audio.start, 0),
      audio,
      ram(dsp->x, audio.end, DATA_WORDS, audio.end),
      ram(dsp->io, 0xffff00, 0x1000000, 0),
  };
  const Dsp56300MemoryRegion y[] = {ram(dsp->y, 0, DATA_WORDS, 0)};
  const Dsp56300MemoryRegion p[] = {ram(dsp->p, 0, PROGRAM_WORDS, 0)};
  const Dsp56300CreateInfo info = {.memory_map = {x, 4, y, 1, p, 1}};
  dsp->core = dsp56300_create(&info);
  if (dsp->core == NULL) {
    free(dsp);
    return NULL;
  }
  dsp56300_reset(dsp->core);
  return dsp;
}

void r4k_dsp_destroy(r4k_dsp *dsp) {
  if (dsp != NULL) {
    dsp56300_destroy(dsp->core);
    free(dsp);
  }
}

uint32_t r4k_dsp_read(const r4k_dsp *dsp, Dsp56300MemSpace space, uint32_t address) {
  return dsp56300_read_memory(dsp->core, space, address);
}

void r4k_dsp_write(r4k_dsp *dsp, Dsp56300MemSpace space, uint32_t address, uint32_t word) {
  dsp56300_write_memory(dsp->core, space, address, word & WORD_MASK);
}

static bool wait_for_flag(r4k_dsp *dsp, uint32_t flag) {
  for (int i = 0; i < 128; ++i) {
    dsp56300_run(dsp->core, RUN_BLOCK);
    if ((r4k_dsp_read(dsp, Y, BOOT_FLAGS) & flag) != 0) {
      return true;
    }
  }
  return false;
}

int r4k_dsp_boot(r4k_dsp *dsp) {
  if (!wait_for_flag(dsp, BOOT_READY)) {
    return -1;
  }
  /* The host releases the bootstrap after the overlay has been uploaded. */
  r4k_dsp_write(dsp, P, BOOT_IDLE, 0);
  return wait_for_flag(dsp, APP_READY) ? 0 : -1;
}

int r4k_dsp_start(r4k_dsp *dsp) {
  if ((r4k_dsp_read(dsp, Y, BOOT_FLAGS) & APP_READY) == 0) {
    return -1;
  }
  r4k_dsp_write(dsp, Y, BOOT_FLAGS, r4k_dsp_read(dsp, Y, BOOT_FLAGS) | APP_START);
  dsp56300_run(dsp->core, RUN_BLOCK);
  uint32_t handler = r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1);
  return r4k_dsp_read(dsp, P, AUDIO_VECTOR) == 0x0bf080 && handler != 0 && handler < PROGRAM_WORDS
             ? 0
             : -1;
}

static void trigger_audio(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_output *output) {
  Dsp56300State state;
  dsp->input = input;
  dsp->output = output;
  dsp->reads = 0;
  dsp->writes = 0;
  dsp->wrong_address = false;
  dsp56300_get_state(dsp->core, &state);
  state.interrupts.pending_bits[0] |= UINT64_C(1) << AUDIO_IRQ;
  state.interrupts.ipl[AUDIO_IRQ] = 0;
  dsp56300_set_state(dsp->core, &state);
}

static int finish_audio(r4k_dsp *dsp, size_t output_words) {
  dsp->input = NULL;
  dsp->output = NULL;
  return !dsp->wrong_address && dsp->reads == R4K_DSP_CHANNELS * R4K_DSP_FRAMES &&
                 dsp->writes == output_words
             ? 0
             : -1;
}

int r4k_dsp_block(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_output *output) {
  trigger_audio(dsp, input, output);
  dsp56300_run(dsp->core, RUN_BLOCK);
  return finish_audio(dsp, R4K_DSP_STREAMS * R4K_DSP_FRAMES);
}

int r4k_dsp_set_dry_gains(r4k_dsp *dsp, const uint32_t dry[2], const uint32_t input_trim[2],
                          const uint32_t output_trim[2]) {
  const uint32_t mix = r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) + MIX_START;
  if (mix >= PROGRAM_WORDS || r4k_dsp_read(dsp, P, mix - 4) != 0x66f400) {
    return -1;
  }
  const uint32_t base = r4k_dsp_read(dsp, P, mix - 3);
  if (base < 2 || base > 0x700) {
    return -1;
  }
  /* The unconfigured 96 kHz VSS4 image leaves nonzero trim and wet gains. */
  const uint32_t gains[] = {
      0,
      0,
      0,
      dry[0],
      0,
      dry[1],
      0,
      0,
      input_trim[0],
      input_trim[1],
      output_trim[0],
      output_trim[1],
  };
  for (uint32_t i = 0; i < sizeof(gains) / sizeof(*gains); ++i) {
    r4k_dsp_write(dsp, Y, base - 2 + i, gains[i]);
    r4k_dsp_write(dsp, Y, base - 2 + 0x10 + i, gains[i]);
  }
  return 0;
}

static int capture_audio(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_input *stage,
                         r4k_dsp_output *output, uint32_t stop, uint32_t buffer) {
  const uint32_t original = r4k_dsp_read(dsp, P, stop);
  r4k_dsp_write(dsp, P, stop, STOP);
  trigger_audio(dsp, input, output);
  dsp56300_run(dsp->core, RUN_BLOCK);
  Dsp56300State state;
  dsp56300_get_state(dsp->core, &state);
  r4k_dsp_write(dsp, P, stop, original);
  if (state.pc != stop + 1 || state.power_state == 0 ||
      dsp->reads != R4K_DSP_FRAMES * R4K_DSP_CHANNELS) {
    dsp->input = NULL;
    dsp->output = NULL;
    return -1;
  }
  for (uint32_t channel = 0; channel < R4K_DSP_CHANNELS; ++channel) {
    for (uint32_t frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
      stage->samples[channel][frame] = r4k_dsp_read(dsp, X, buffer + frame * 8 + channel);
    }
  }
  state.pc = stop;
  state.power_state = 0;
  state.halt_requested = false;
  dsp56300_set_state(dsp->core, &state);
  dsp56300_run(dsp->core, RUN_BLOCK);
  return finish_audio(dsp, R4K_DSP_STREAMS * R4K_DSP_FRAMES);
}

int r4k_dsp_capture_input(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_input *filtered,
                          r4k_dsp_output *output) {
  enum { DC_FILTER_END = 0x90 };
  const uint32_t stop = r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) + DC_FILTER_END;
  if (stop >= PROGRAM_WORDS || r4k_dsp_read(dsp, P, stop - 1) != 0x446000) {
    return -1;
  }
  return capture_audio(dsp, input, filtered, output, stop, 0x740);
}

int r4k_dsp_capture_wet(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_input *wet,
                        r4k_dsp_output *output) {
  enum { MIX_SETUP = 0x199 };
  const uint32_t stop = r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) + MIX_SETUP;
  if (stop >= PROGRAM_WORDS || r4k_dsp_read(dsp, P, stop) != 0x61f000) {
    return -1;
  }
  return capture_audio(dsp, input, wet, output, stop, 0x700);
}

/* STOP gives a boundary even when the previous instruction closes a hardware loop. */
static bool run_fragment(r4k_dsp *dsp, Dsp56300State *state, const Dsp56300State *saved,
                         uint32_t stop) {
  const uint32_t original = r4k_dsp_read(dsp, P, stop);
  r4k_dsp_write(dsp, P, stop, STOP);
  dsp56300_set_state(dsp->core, state);
  dsp56300_run(dsp->core, RUN_BLOCK);
  dsp56300_get_state(dsp->core, state);
  r4k_dsp_write(dsp, P, stop, original);
  dsp56300_set_state(dsp->core, saved);
  return state->pc == stop + 1 && state->power_state != 0;
}

void r4k_dsp_get_state(r4k_dsp *dsp, Dsp56300State *state) { dsp56300_get_state(dsp->core, state); }

int r4k_dsp_fragment(r4k_dsp *dsp, Dsp56300State *state, uint32_t stop) {
  if (state->pc >= PROGRAM_WORDS || stop >= PROGRAM_WORDS) {
    return -1;
  }
  Dsp56300State saved;
  r4k_dsp_get_state(dsp, &saved);
  return run_fragment(dsp, state, &saved, stop) ? 0 : -1;
}

int r4k_dsp_capture_mix(r4k_dsp *dsp, const r4k_dsp_input *wet, const r4k_dsp_input *dry,
                        const uint32_t gains[4], r4k_dsp_input *mixed) {
  enum { MIX_WORDS = 7, WET = 0x3000, DRY = 0x3040, GAINS = 0x3000 };
  uint32_t mix = r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) + MIX_START;
  uint32_t stop = mix + R4K_DSP_FRAMES * MIX_WORDS;
  if (stop >= PROGRAM_WORDS || r4k_dsp_read(dsp, P, mix) != 0xf0d900 ||
      r4k_dsp_read(dsp, P, stop - 1) != 0x574900) {
    return -1;
  }
  for (uint32_t frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
    for (uint32_t channel = 0; channel < R4K_DSP_CHANNELS; ++channel) {
      r4k_dsp_write(dsp, X, WET + frame * 8 + channel, wet->samples[channel][frame]);
      r4k_dsp_write(dsp, X, DRY + frame * 2 + channel, dry->samples[channel][frame]);
    }
  }
  for (uint32_t i = 0; i < 4; ++i) {
    r4k_dsp_write(dsp, Y, GAINS + i, gains[i]);
  }
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = mix;
  state.registers[DSP56300_REG_R1] = WET;
  state.registers[DSP56300_REG_R0] = DRY;
  state.registers[DSP56300_REG_R6] = GAINS;
  state.registers[DSP56300_REG_N1] = 7;
  state.registers[DSP56300_REG_N6] = 0xfffffd;
  state.registers[DSP56300_REG_M0] = WORD_MASK;
  state.registers[DSP56300_REG_M1] = WORD_MASK;
  state.registers[DSP56300_REG_M6] = WORD_MASK;
  if (!run_fragment(dsp, &state, &saved, stop)) {
    return -1;
  }
  for (uint32_t frame = 0; frame < R4K_DSP_FRAMES; ++frame) {
    for (uint32_t channel = 0; channel < R4K_DSP_CHANNELS; ++channel) {
      mixed->samples[channel][frame] = r4k_dsp_read(dsp, X, WET + frame * 8 + channel);
    }
  }
  return 0;
}

int r4k_dsp_capture_ramp(r4k_dsp *dsp, uint32_t live[4], const uint32_t target[4], uint32_t speed,
                         uint32_t threshold) {
  enum { RAMP_START = 0x272, RAMP_WORDS = 11, LIVE = 0x3000, TARGET = 0x3010, SPEED = 0x3000 };
  uint32_t ramp = r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) + RAMP_START;
  uint32_t stop = ramp + RAMP_WORDS;
  if (stop >= PROGRAM_WORDS || r4k_dsp_read(dsp, P, ramp) != 0x060480 ||
      r4k_dsp_read(dsp, P, stop - 1) != 0x5f5900) {
    return -1;
  }
  for (uint32_t i = 0; i < 4; ++i) {
    r4k_dsp_write(dsp, Y, LIVE + i, live[i]);
    r4k_dsp_write(dsp, Y, TARGET + i, target[i]);
  }
  r4k_dsp_write(dsp, X, SPEED, speed);
  r4k_dsp_write(dsp, X, SPEED + 1, threshold);
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = ramp;
  state.registers[DSP56300_REG_R1] = LIVE;
  state.registers[DSP56300_REG_R5] = SPEED;
  state.registers[DSP56300_REG_N1] = 16;
  state.registers[DSP56300_REG_M1] = WORD_MASK;
  state.registers[DSP56300_REG_M5] = WORD_MASK;
  if (!run_fragment(dsp, &state, &saved, stop)) {
    return -1;
  }
  for (uint32_t i = 0; i < 4; ++i) {
    live[i] = r4k_dsp_read(dsp, Y, LIVE + i);
  }
  return 0;
}

int r4k_dsp_capture_gain_bank(r4k_dsp *dsp, uint32_t live[16], const uint32_t target[16],
                              uint32_t *next, uint32_t speed, uint32_t threshold) {
  enum { OFFSET = 0x26c, LENGTH = 18, WORDS = 16 };
  const uint32_t handler = r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1);
  const uint32_t start = handler + OFFSET;
  if (start + LENGTH >= PROGRAM_WORDS || *next >= WORDS) {
    return -1;
  }
  const uint32_t move = r4k_dsp_read(dsp, P, start);
  const uint32_t base = r4k_dsp_read(dsp, P, handler + MIX_START - 3) - 2;
  const uint32_t settings = r4k_dsp_read(dsp, P, start + 2);
  if ((move & 0xffc0ffu) != 0x618000 || r4k_dsp_read(dsp, P, start + 1) != 0x65f400 ||
      r4k_dsp_read(dsp, P, start + 16) != 0x5f5900 || base > 0x800 - 2 * WORDS ||
      base % WORDS != 0 || settings >= 0x7ff) {
    return -1;
  }
  const uint32_t cursor = (move >> 8) & 0x3f;
  r4k_dsp_write(dsp, X, cursor, base + *next);
  r4k_dsp_write(dsp, X, settings, speed);
  r4k_dsp_write(dsp, X, settings + 1, threshold);
  for (uint32_t i = 0; i < WORDS; ++i) {
    r4k_dsp_write(dsp, Y, base + i, live[i]);
    r4k_dsp_write(dsp, Y, base + WORDS + i, target[i]);
  }
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = start;
  if (!run_fragment(dsp, &state, &saved, start + LENGTH)) {
    return -1;
  }
  *next = r4k_dsp_read(dsp, X, cursor) - base;
  if (*next >= WORDS) {
    return -1;
  }
  for (uint32_t i = 0; i < WORDS; ++i) {
    live[i] = r4k_dsp_read(dsp, Y, base + i);
  }
  return 0;
}

int r4k_dsp_run_ambiator_ramp(r4k_dsp *dsp) {
  enum { START = 0x1fb, END = 0x22f };
  if (r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) != 0x562 || r4k_dsp_read(dsp, P, START) != 0x65f400 ||
      r4k_dsp_read(dsp, P, END - 1) != 0x6e6500) {
    return -1;
  }
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = START;
  state.registers[DSP56300_REG_M3] = WORD_MASK;
  state.registers[DSP56300_REG_M5] = WORD_MASK;
  return run_fragment(dsp, &state, &saved, END) ? 0 : -1;
}

static int run_ambiator_fir(r4k_dsp *dsp, uint32_t start, uint32_t stop, uint32_t opcode) {
  if (r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) != 0x562 || r4k_dsp_read(dsp, P, start) != opcode) {
    return -1;
  }
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = start;
  state.registers[DSP56300_REG_M4] = WORD_MASK;
  return run_fragment(dsp, &state, &saved, stop) ? 0 : -1;
}

int r4k_dsp_run_ambiator_decimator(r4k_dsp *dsp) {
  return run_ambiator_fir(dsp, 0x332, 0x353, 0x71f400);
}

int r4k_dsp_run_ambiator_interpolator(r4k_dsp *dsp) {
  return run_ambiator_fir(dsp, 0x355, 0x386, 0x60f000);
}

int r4k_dsp_run_ambiator_diffuser(r4k_dsp *dsp, uint32_t acc[3]) {
  enum { START = 0x277, END = 0x289 };
  if (r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) != 0x562 || r4k_dsp_read(dsp, P, START) != 0xf08200) {
    return -1;
  }
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = START;
  state.registers[DSP56300_REG_R0] = 0x110;
  state.registers[DSP56300_REG_R1] = r4k_dsp_read(dsp, X, 0x10f);
  state.registers[DSP56300_REG_R2] = 0x189000;
  state.registers[DSP56300_REG_R4] = 0x218;
  state.registers[DSP56300_REG_N0] = 0xfffffe;
  state.registers[DSP56300_REG_M0] = WORD_MASK;
  state.registers[DSP56300_REG_M1] = 0x1df;
  state.registers[DSP56300_REG_M4] = WORD_MASK;
  if (!run_fragment(dsp, &state, &saved, END)) {
    return -1;
  }
  acc[0] = state.registers[DSP56300_REG_A0];
  acc[1] = state.registers[DSP56300_REG_A1];
  acc[2] = state.registers[DSP56300_REG_A2] & 0xff;
  return 0;
}

int r4k_dsp_run_ambiator_tap_mix(r4k_dsp *dsp) {
  enum { START = 0x2a8, END = 0x32a };
  if (r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) != 0x562 || r4k_dsp_read(dsp, P, START) != 0x63f400) {
    return -1;
  }
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = START;
  state.registers[DSP56300_REG_R4] = 0x334;
  state.registers[DSP56300_REG_R6] = 0x189000;
  state.registers[DSP56300_REG_R7] = 0x0d;
  state.registers[DSP56300_REG_M0] = WORD_MASK;
  state.registers[DSP56300_REG_M2] = WORD_MASK;
  state.registers[DSP56300_REG_M3] = WORD_MASK;
  state.registers[DSP56300_REG_M4] = WORD_MASK;
  state.registers[DSP56300_REG_M7] = WORD_MASK;
  return run_fragment(dsp, &state, &saved, END) ? 0 : -1;
}

int r4k_dsp_run_ambiator_filter(r4k_dsp *dsp, uint32_t left, uint32_t right) {
  enum { START = 0x235, END = 0x26e };
  if (r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) != 0x562 || r4k_dsp_read(dsp, P, START) != 0x200010) {
    return -1;
  }
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = START;
  state.registers[DSP56300_REG_A0] = 0;
  state.registers[DSP56300_REG_A1] = left & WORD_MASK;
  state.registers[DSP56300_REG_A2] = left & 0x800000 ? 0xff : 0;
  state.registers[DSP56300_REG_B0] = 0;
  state.registers[DSP56300_REG_B1] = right & WORD_MASK;
  state.registers[DSP56300_REG_B2] = right & 0x800000 ? 0xff : 0;
  state.registers[DSP56300_REG_R5] = 0x100;
  state.registers[DSP56300_REG_M0] = WORD_MASK;
  state.registers[DSP56300_REG_M4] = WORD_MASK;
  state.registers[DSP56300_REG_M6] = WORD_MASK;
  state.registers[DSP56300_REG_M7] = WORD_MASK;
  return run_fragment(dsp, &state, &saved, END) ? 0 : -1;
}

int r4k_dsp_run_ambiator_wet(r4k_dsp *dsp) {
  enum { START = 0x17d, END = 0x234 };
  if (r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) != 0x562 || r4k_dsp_read(dsp, P, START) != 0x05f420) {
    return -1;
  }
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = START;
  return run_fragment(dsp, &state, &saved, END) ? 0 : -1;
}

int r4k_dsp_run_dvr2_front(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_output *output) {
  enum { START = 0x876, END = 0xa07 };
  if (r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) != 0x872 || r4k_dsp_read(dsp, P, START) != 0x601b00 ||
      r4k_dsp_read(dsp, P, END - 1) != 0x574800) {
    return -1;
  }
  dsp->input = input;
  dsp->output = output;
  dsp->reads = 0;
  dsp->writes = 0;
  dsp->wrong_address = false;
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = START;
  const bool ok = run_fragment(dsp, &state, &saved, END);
  dsp->input = NULL;
  dsp->output = NULL;
  return ok && !dsp->wrong_address && dsp->reads == R4K_DSP_CHANNELS * R4K_DSP_FRAMES &&
                 dsp->writes == R4K_DSP_STREAMS * R4K_DSP_FRAMES
             ? 0
             : -1;
}

int r4k_dsp_run_dvr2_tail(r4k_dsp *dsp) {
  enum { START = 0xa0b, END = 0xab8 };
  if (r4k_dsp_read(dsp, P, AUDIO_VECTOR + 1) != 0x872 || r4k_dsp_read(dsp, P, START) != 0x61f000 ||
      r4k_dsp_read(dsp, P, END - 1) != 0x574900) {
    return -1;
  }
  Dsp56300State saved;
  dsp56300_get_state(dsp->core, &saved);
  Dsp56300State state = saved;
  state.pc = START;
  return run_fragment(dsp, &state, &saved, END) ? 0 : -1;
}
