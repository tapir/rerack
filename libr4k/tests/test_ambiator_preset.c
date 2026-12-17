/* A recorded Ambiator factory preset through the host: the setup and state
 * guards, the staged layout, the audio against the preset's aperture and the
 * live update that switches configs mid-stream.
 */
#include "r4k_ambiator_internal.h"
#include "r4k_ambiator_setup.h"
#include "r4k_diagnostics.h"
#include "r4k_dsp_math.h"
#include "r4k_fixture_audio.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"

#include <stdlib.h>
#include <string.h>

R4K_CHECK_F32(ambiator)

static bool check_word(FILE *file, const char *label, size_t index, int32_t value) {
  return r4k_fixture_check_word(file, label, index, (uint32_t)value & 0xffffffu, 0);
}

static bool check_range(FILE *file, uint32_t first, uint32_t end) {
  uint32_t word;
  return r4k_preset_read_word(file, &word) && word >= first && word < end;
}

static bool read_params(FILE *file, unsigned hz, r4k_ambiator_params *params) {
  params->half_rate = hz > 48000;
  params->sample_rate = params->half_rate ? hz / 2 : hz;
  for (size_t i = 0; i < R4K_AMBIATOR_PARAM_COUNT; ++i) {
    uint32_t word;
    if (!r4k_preset_read_word(file, &word) || word > 0xffffu) {
      return false;
    }
    params->value[i] = (int16_t)((int32_t)word - (word >= 0x8000u ? 0x10000 : 0));
  }
  return true;
}

static bool check_wet(FILE *file, const r4k_ambiator_state *state,
                      const r4k_ambiator_config *config) {
  /* The silent delay rings can start at any cursor within their allocated slot. */
  if (!check_word(file, "Ambiator input span", 0, state->input.y[1]) ||
      !check_range(file, R4K_AMBIATOR_INPUT_START, R4K_AMBIATOR_ARENA_WORDS) ||
      !check_range(file, 0, R4K_AMBIATOR_COEFS) ||
      !check_word(file, "Ambiator coefficient speed", 0, config->ramp_speed) ||
      !check_word(file, "Ambiator coefficient threshold", 0, config->ramp_threshold)) {
    return false;
  }
  for (size_t i = 0; i < R4K_AMBIATOR_LINES; ++i) {
    const r4k_ambiator_line *line = &state->lines[i];
    if (!check_word(file, "Ambiator line lag", i, (int32_t)config->lag[i])) {
      return false;
    }
    for (size_t j = 0; j < R4K_AMBIATOR_DIFFUSERS; ++j) {
      const r4k_ambiator_delay *delay = &line->allpass[j];
      if (!check_range(file, delay->start, delay->start + R4K_AMBIATOR_ALLPASS_SLOT_WORDS) ||
          !check_word(file, "Ambiator allpass length", i * R4K_AMBIATOR_DIFFUSERS + j,
                      (int32_t)config->allpass[i][j])) {
        return false;
      }
    }
  }
  for (size_t i = 0; i < R4K_AMBIATOR_COEFS; ++i) {
    if (!check_word(file, "Ambiator live coefficient", i + 0x200, state->coef[i]) ||
        !check_word(file, "Ambiator target coefficient", i + 0x200, config->coef[i])) {
      return false;
    }
  }
  return true;
}

static bool check_fir(FILE *file, const r4k_ambiator_config *config) {
  if (!check_word(file, "Ambiator FIR length", 0, (int32_t)config->fir_count)) {
    return false;
  }
  if (!config->half_rate) {
    return true;
  }
  if (!check_range(file, 0, R4K_AMBIATOR_DECIMATOR_WORDS) ||
      !check_range(file, 0, R4K_AMBIATOR_INTERPOLATOR_WORDS)) {
    return false;
  }
  for (size_t i = 0; i < config->fir_count; ++i) {
    if (!check_word(file, "Ambiator FIR coefficient", i, config->fir[i])) {
      return false;
    }
  }
  return true;
}

static bool check_gains(FILE *file, const r4k_ambiator_state *state,
                        const r4k_ambiator_config *config) {
  if (!check_range(file, 0, R4K_JOB_GAIN_WORDS) ||
      !check_word(file, "Ambiator DC filter", 0, config->dc_coefficient) ||
      !check_word(file, "Ambiator outer gain speed", 0, config->gain_speed) ||
      !check_word(file, "Ambiator outer gain threshold", 0, config->gain_threshold)) {
    return false;
  }
  for (size_t i = 0; i < R4K_JOB_GAIN_WORDS; ++i) {
    if (!check_word(file, "Ambiator live outer gain", i, state->gains.live[i]) ||
        !check_word(file, "Ambiator target outer gain", i, config->gain[i])) {
      return false;
    }
  }
  return true;
}

bool r4k_check_ambiator_layout(FILE *file, const r4k_ambiator_state *state,
                               const r4k_ambiator_config *config) {
  return check_wet(file, state, config) && check_fir(file, config) &&
         check_gains(file, state, config);
}

static bool check_audio(FILE *file, r4k_ambiator_state *state, const r4k_ambiator_config *config,
                        bool stress) {
  const size_t frames = R4K_CHUNK_FRAMES;
  for (size_t block = 0; block < R4K_AMBIATOR_BOX_BLOCKS; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    int32_t expected[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    for (size_t frame = 0; frame < frames; ++frame) {
      for (unsigned channel = 0; channel < 2; ++channel) {
        const uint32_t word =
            r4k_preset_input_word((uint32_t)(block * frames + frame), channel, stress);
        input[2 * frame + channel] = r4k_s24(word);
      }
    }
    for (size_t i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      uint32_t word;
      if (!r4k_preset_read_word(file, &word)) {
        return false;
      }
      expected[i] = r4k_s24(word);
    }
    if (!check_f32_chunk(state, config, block, r4k_test_interleaved(input),
                         r4k_test_interleaved(expected))) {
      return false;
    }
  }
  return r4k_fixture_end(file);
}

static bool check_snapshot(const r4k_ambiator_config *config) {
  r4k_ambiator_state *original = malloc(sizeof(*original));
  r4k_ambiator_state *mirror = malloc(sizeof(*mirror));
  r4k_ambiator_state *snapshot = malloc(sizeof(*snapshot));
  bool ok = original != NULL && mirror != NULL && snapshot != NULL;
  if (ok) {
    r4k_ambiator_state_init(original, config);
    r4k_ambiator_state_init(mirror, config);
  }
  int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  int32_t actual[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  int32_t expected[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  for (unsigned block = 0; ok && block < 4; ++block) {
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      input[i] = r4k_s24(0x9e3779b9u * (block * R4K_CHUNK_FRAMES * R4K_CHANNELS + i + 1u));
    }
    if (block == 2) {
      *snapshot = *original;
      /* The copy must not read the source it was taken from. */
      memset(original, 0, sizeof(*original));
    }
    r4k_ambiator_process_interleaved(block < 2 ? original : snapshot, config, input, actual,
                                     R4K_CHUNK_FRAMES);
    r4k_ambiator_process_interleaved(mirror, config, input, expected, R4K_CHUNK_FRAMES);
    ok = memcmp(actual, expected, sizeof(actual)) == 0;
  }
  free(snapshot);
  free(mirror);
  free(original);
  return ok;
}

static size_t nonzero_words(const int32_t *words, size_t count) {
  size_t nonzero = 0;
  for (size_t i = 0; i < count; ++i) {
    nonzero += words[i] != 0;
  }
  return nonzero;
}

static bool live_update(void) {
  enum { SWITCH = 128, BLOCKS = 12000 };
  const r4k_ambiator_setup_raw first = {.size = 100, .diffusion = 1, .location = 0, .material = 2};
  /* Diffusion is left alone: it runs H8:0x475b8, which stages the change behind a
   * fade the shape below does not model. diffusion_fade covers that. */
  const r4k_ambiator_setup_raw second = {
      .size = 180, .shade = -40, .diffusion = 1, .location = 5, .material = 4};
  r4k_ambiator_config a, b, wrong_rate;
  r4k_context context;
  if (r4k_context_init(&context, 48000) != 0 ||
      r4k_ambiator_setup_config(&context, &first, &a) != 0 ||
      r4k_ambiator_setup_config(&context, &second, &b) != 0 ||
      r4k_context_init(&context, 96000) != 0 ||
      r4k_ambiator_setup_config(&context, &second, &wrong_rate) != 0) {
    return false;
  }
  r4k_ambiator_state *live = malloc(sizeof(*live));
  r4k_ambiator_state *tail = malloc(sizeof(*tail));
  r4k_ambiator_state *fresh = malloc(sizeof(*fresh));
  r4k_ambiator_state *reset = malloc(sizeof(*reset));
  int32_t *before = malloc(sizeof(*before) * R4K_AMBIATOR_ARENA_WORDS);
  bool ok = live != NULL && tail != NULL && fresh != NULL && reset != NULL && before != NULL;
  if (ok) {
    r4k_ambiator_state_init(live, &a);
    r4k_ambiator_state_init(tail, &a);
    r4k_ambiator_state_init(fresh, &b);
  }
  float energy = 0.0f;
  bool differs_tail = false;
  bool differs_fresh = false;
  bool differs_reset = false;
  for (unsigned block = 0; ok && block < BLOCKS; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    int32_t out_live[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    int32_t out_tail[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    int32_t out_fresh[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    int32_t out_reset[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      input[i] = r4k_s24(0x9e3779b9u * (block * R4K_CHUNK_FRAMES * R4K_CHANNELS + i + 1u));
    }
    if (block == SWITCH) {
      memcpy(before, live->arena, sizeof(*before) * R4K_AMBIATOR_ARENA_WORDS);
      r4k_ambiator_state_init(reset, &b);
    }
    const r4k_ambiator_config *next = block < SWITCH ? &a : &b;
    if (block == SWITCH - 1) {
      next = &wrong_rate;
    }
    r4k_ambiator_process_interleaved(live, next, input, out_live, R4K_CHUNK_FRAMES);
    r4k_ambiator_process_interleaved(tail, &a, input, out_tail, R4K_CHUNK_FRAMES);
    r4k_ambiator_process_interleaved(fresh, &b, input, out_fresh, R4K_CHUNK_FRAMES);
    if (block >= SWITCH) {
      r4k_ambiator_process_interleaved(reset, &b, input, out_reset, R4K_CHUNK_FRAMES);
    }
    if (block <= SWITCH) {
      ok = memcmp(out_live, out_tail, sizeof(out_live)) == 0;
    } else {
      /* The old tail kept running, and a state reset onto the new config does not
       * sound like one that lived through the change. */
      differs_tail |= memcmp(out_live, out_tail, sizeof(out_live)) != 0;
      differs_fresh |= memcmp(out_live, out_fresh, sizeof(out_live)) != 0;
      differs_reset |= memcmp(out_live, out_reset, sizeof(out_live)) != 0;
      for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
        energy += (float)out_live[i] * (float)out_live[i];
      }
    }
    if (ok && block == SWITCH) {
      /* The geometry is applied at the boundary, the coefficients glide rather
       * than jump, and nothing the aperture owns is cleared. */
      ok = live->lines[0].lag == b.lag[0] && live->input.y[0] != 0 &&
           live->coef_next == (SWITCH + 1) * 2 * R4K_AMBIATOR_RAMP_STEP % R4K_AMBIATOR_COEFS &&
           memcmp(live->coef, b.coef, sizeof(live->coef)) != 0 &&
           nonzero_words(live->arena, R4K_AMBIATOR_ARENA_WORDS) > 0;
      for (unsigned line = 0; ok && line < R4K_AMBIATOR_LINES; ++line) {
        for (unsigned stage = 0; stage < R4K_AMBIATOR_DIFFUSERS; ++stage) {
          ok = live->lines[line].allpass[stage].words == b.allpass[line][stage];
        }
      }
      size_t kept = 0;
      for (size_t i = 0; ok && i < R4K_AMBIATOR_ARENA_WORDS; ++i) {
        kept += before[i] != 0 && live->arena[i] == before[i];
      }
      ok = kept > 0;
    }
  }
  ok = ok && differs_tail && differs_fresh && differs_reset && energy > 0.0f &&
       memcmp(live->coef, b.coef, sizeof(live->coef)) == 0 &&
       memcmp(live->gains.live, b.gain, sizeof(live->gains.live)) == 0;
  free(before);
  free(reset);
  free(fresh);
  free(tail);
  free(live);
  return ok;
}

typedef enum {
  KNOB_SIZE,
  KNOB_SHADE,
  KNOB_MATERIAL,
  KNOB_LOCATION,
  KNOB_DIFFUSION,
  KNOB_WET,
  KNOB_DRY,
  KNOB_POSITION
} knob;

static void set_knob(r4k_ambiator_setup_raw *raw, knob which, int value) {
  switch (which) {
  case KNOB_SIZE:
    raw->size = value;
    break;
  case KNOB_SHADE:
    raw->shade = value;
    break;
  case KNOB_MATERIAL:
    raw->material = value;
    break;
  case KNOB_LOCATION:
    raw->location = value;
    break;
  case KNOB_DIFFUSION:
    raw->diffusion = value;
    break;
  case KNOB_WET:
    raw->wet_level = value;
    break;
  case KNOB_DRY:
    raw->dry_level = value;
    break;
  case KNOB_POSITION:
    raw->position = value;
    break;
  }
}

/* The H8 stages one knob at a time: Size rewrites the twelve distances, Shade
 * and Material rewrite the line blocks, Type adds the tap mixes and the per-line
 * tap gain, Diffusion rewrites the all-pass lengths, and the levels and Position
 * rewrite the tap mixes. Every path leaves the other groups alone, which is what
 * keeps a live edit from disturbing them. */
static bool staged_paths(unsigned hz) {
  const r4k_ambiator_setup_raw base = {.size = 100,
                                       .shade = 0,
                                       .diffusion = 1,
                                       .location = 0,
                                       .material = 2,
                                       .wet_level = 0,
                                       .dry_level = 0,
                                       .position = 0,
                                       .dry_enabled = true};
  static const struct {
    knob which;
    int value;
    bool coef;
    bool lag;
    bool allpass;
  } cases[] = {
      {KNOB_SIZE, 150, false, true, false},    {KNOB_SHADE, -20, true, false, false},
      {KNOB_MATERIAL, 4, true, false, false},  {KNOB_LOCATION, 5, true, true, false},
      {KNOB_DIFFUSION, 3, false, false, true}, {KNOB_WET, -18, true, false, false},
      {KNOB_DRY, -18, true, false, false},     {KNOB_POSITION, 30, true, false, false},
  };
  r4k_context context;
  r4k_ambiator_config first;
  if (r4k_context_init(&context, hz) != 0 ||
      r4k_ambiator_setup_config(&context, &base, &first) != 0) {
    return false;
  }
  for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
    r4k_ambiator_setup_raw raw = base;
    set_knob(&raw, cases[i].which, cases[i].value);
    r4k_ambiator_config edited;
    if (r4k_ambiator_setup_config(&context, &raw, &edited) != 0) {
      return false;
    }
    const bool coef = memcmp(first.coef, edited.coef, sizeof first.coef) != 0;
    const bool lag = memcmp(first.lag, edited.lag, sizeof first.lag) != 0;
    const bool allpass = memcmp(first.allpass, edited.allpass, sizeof first.allpass) != 0;
    if (coef != cases[i].coef || lag != cases[i].lag || allpass != cases[i].allpass ||
        memcmp(first.gain, edited.gain, sizeof first.gain) != 0 ||
        first.ramp_speed != edited.ramp_speed || first.ramp_threshold != edited.ramp_threshold) {
      fprintf(stderr, "Ambiator staged path %zu does not match the H8 dispatch\n", i);
      return false;
    }
  }
  return true;
}

/* H8:0x475b8 owns a Diffusion change: the line levels fade to zero at the fast
 * ramp, the host waits on line 11's live level, the all-pass lengths land, two
 * five-block sleeps lift the levels through 0x0ccccc, and the config's line
 * blocks follow last. A knob that leaves the lengths alone lands on the
 * boundary instead. */
static bool diffusion_fade(unsigned hz) {
  enum { WARM = 64, AFTER = 1200 };
  const r4k_ambiator_setup_raw base = {
      .size = 200, .diffusion = 1, .location = 0, .material = 2, .dry_enabled = false};
  r4k_ambiator_setup_raw smooth = base;
  smooth.diffusion = 3;
  r4k_ambiator_setup_raw shade = base;
  shade.shade = -20;
  r4k_context context;
  r4k_ambiator_config first, second, shaded;
  if (r4k_context_init(&context, hz) != 0 ||
      r4k_ambiator_setup_config(&context, &base, &first) != 0 ||
      r4k_ambiator_setup_config(&context, &smooth, &second) != 0 ||
      r4k_ambiator_setup_config(&context, &shade, &shaded) != 0) {
    return false;
  }
  static r4k_ambiator_state state;
  static r4k_ambiator_state plain;
  r4k_ambiator_state_init(&state, &first);
  r4k_ambiator_state_init(&plain, &first);
  int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  int32_t output[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  double quiet = 0.0;
  double louder = 0.0;
  uint32_t seed = 0x9e3779b9u;
  for (unsigned block = 0; block < WARM; ++block) {
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      seed = seed * UINT32_C(1664525) + UINT32_C(1013904223);
      input[i] = r4k_s24(seed >> 8);
    }
    r4k_ambiator_process_interleaved(&state, &first, input, output, R4K_CHUNK_FRAMES);
    r4k_ambiator_process_interleaved(&plain, &first, input, output, R4K_CHUNK_FRAMES);
  }
  bool held = false;
  bool landed = false;
  int32_t low = 0x7fffffff;
  int32_t last = 0;
  for (unsigned block = 0; block < AFTER; ++block) {
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      seed = seed * UINT32_C(1664525) + UINT32_C(1013904223);
      input[i] = r4k_s24(seed >> 8);
    }
    /* The caller keeps handing over the same config for the whole wait. */
    r4k_ambiator_process_interleaved(&state, &second, input, output, R4K_CHUNK_FRAMES);
    if (block < WARM / 2) {
      for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
        quiet += (double)output[i] * (double)output[i];
      }
    }
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      louder += (double)output[i] * (double)output[i];
    }
    const int32_t level =
        state
            .coef[R4K_AMBIATOR_COEF_LINES + R4K_AMBIATOR_LINE_GAINS * 11 + R4K_AMBIATOR_LINE_LEVEL];
    low = level < low ? level : low;
    last = level;
    /* The lengths stay where they were until the host's wait is over. */
    if (block + 1 < AFTER / 4) {
      held |= memcmp(state.applied.allpass, first.allpass, sizeof first.allpass) == 0;
    }
    landed |= memcmp(state.applied.allpass, second.allpass, sizeof second.allpass) == 0;
  }
  if (!held || !landed || low > R4K_AMBIATOR_FADE_LEVEL || last <= 4 * R4K_AMBIATOR_FADE_LEVEL ||
      state.stage != R4K_AMBIATOR_STAGE_NONE) {
    fputs("Ambiator Diffusion transition did not follow the host's wait\n", stderr);
    return false;
  }
  if (!(quiet * 4.0 < louder) || louder <= 0.0) {
    fprintf(stderr, "Ambiator fade is not audible: %.3g of %.3g\n", quiet, louder);
    return false;
  }
  /* A knob that leaves the lengths alone lands on the boundary. */
  r4k_ambiator_process_interleaved(&plain, &shaded, input, output, R4K_CHUNK_FRAMES);
  if (plain.stage != R4K_AMBIATOR_STAGE_NONE ||
      memcmp(plain.applied.coef, shaded.coef, sizeof shaded.coef) != 0) {
    fputs("Ambiator Shade edit did not land on the boundary\n", stderr);
    return false;
  }
  /* The delay memory the lines rang before the change keeps its content. */
  return nonzero_words(plain.arena, R4K_AMBIATOR_ARENA_WORDS) > 0;
}

static bool same_config(const r4k_ambiator_config *a, const r4k_ambiator_config *b) {
  bool same = memcmp(a->coef, b->coef, sizeof(a->coef)) == 0 &&
              memcmp(a->gain, b->gain, sizeof(a->gain)) == 0 &&
              memcmp(a->lag, b->lag, sizeof(a->lag)) == 0 &&
              memcmp(a->allpass, b->allpass, sizeof(a->allpass)) == 0 &&
              a->ramp_speed == b->ramp_speed && a->ramp_threshold == b->ramp_threshold &&
              a->gain_speed == b->gain_speed && a->gain_threshold == b->gain_threshold &&
              a->dc_coefficient == b->dc_coefficient && a->fir_count == b->fir_count &&
              a->half_rate == b->half_rate;
  for (unsigned i = 0; same && i < a->fir_count; ++i) {
    same = a->fir[i] == b->fir[i];
  }
  return same;
}

static bool guards(void) {
  r4k_context context;
  r4k_context unsupported;
  const r4k_ambiator_setup_raw raw = {.size = 100, .diffusion = 1, .material = 2};
  r4k_ambiator_config config;
  static r4k_ambiator_state state;
  if (r4k_context_init(&context, 48000) != 0 || r4k_context_init(&unsupported, 32000) != -1 ||
      r4k_ambiator_setup_config(&context, &raw, &config) != 0 ||
      r4k_ambiator_setup_config(NULL, &raw, &config) != -1 ||
      r4k_ambiator_setup_config(&unsupported, &raw, &config) != -1 ||
      r4k_ambiator_setup_config(&context, NULL, &config) != -1 ||
      r4k_ambiator_setup_config(&context, &raw, NULL) != -1) {
    return false;
  }
  /* Every knob is forced into its window, as the firmware's accessor does. */
  static const struct {
    r4k_ambiator_setup_raw in;
    r4k_ambiator_setup_raw out;
  } clamped[] = {
      {{.size = 49}, {.size = 50}},
      {{.size = 201}, {.size = 200}},
      {{.size = 100, .shade = -31}, {.size = 100, .shade = -30}},
      {{.size = 100, .shade = 31}, {.size = 100, .shade = 30}},
      {{.size = 100, .diffusion = -1}, {.size = 100, .diffusion = 0}},
      {{.size = 100, .diffusion = 4}, {.size = 100, .diffusion = 3}},
      {{.size = 100, .location = -1}, {.size = 100, .location = 0}},
      {{.size = 100, .location = 9}, {.size = 100, .location = 8}},
      {{.size = 100, .material = -1}, {.size = 100, .material = 0}},
      {{.size = 100, .material = 6}, {.size = 100, .material = 5}},
      {{.size = 100, .position = -64}, {.size = 100, .position = -63}},
      {{.size = 100, .position = 64}, {.size = 100, .position = 63}},
  };
  for (size_t i = 0; i < sizeof(clamped) / sizeof(*clamped); ++i) {
    r4k_ambiator_config forced;
    r4k_ambiator_config window;
    if (r4k_ambiator_setup_config(&context, &clamped[i].in, &forced) != 0 ||
        r4k_ambiator_setup_config(&context, &clamped[i].out, &window) != 0 ||
        !same_config(&forced, &window)) {
      return false;
    }
  }
  r4k_ambiator_state_init(&state, &config);
  return live_update();
}

static bool check(FILE *file, uint32_t *hz) {
  r4k_ambiator_params params;
  bool stress;
  if (!r4k_fixture_header(file, R4K_AMBIATOR_BOX_MAGIC) ||
      !r4k_preset_read_rate(file, hz, &stress) ||
      (*hz != 44100 && *hz != 48000 && *hz != 88200 && *hz != 96000) ||
      !read_params(file, *hz, &params)) {
    return false;
  }
  if (params.value[8] != 0) {
    fputs("Ambiator preset sets the unmodeled slot 8\n", stderr);
    return false;
  }
  const r4k_ambiator_setup_raw raw = {
      .size = params.value[R4K_AMBIATOR_PARAM_SIZE],
      .shade = params.value[R4K_AMBIATOR_PARAM_SHADE],
      .diffusion = params.value[R4K_AMBIATOR_PARAM_DIFFUSION],
      .location = params.value[R4K_AMBIATOR_PARAM_LOCATION],
      .material = params.value[R4K_AMBIATOR_PARAM_MATERIAL],
      .wet_level = params.value[R4K_AMBIATOR_PARAM_WET_LEVEL],
      .position = params.value[R4K_AMBIATOR_PARAM_POSITION],
  };
  r4k_context context;
  r4k_ambiator_config config;
  static r4k_ambiator_state state;
  const bool ok = r4k_context_init(&context, *hz) == 0 &&
                  r4k_ambiator_setup_config(&context, &raw, &config) == 0;
  if (!ok) {
    return false;
  }
  r4k_ambiator_state_init(&state, &config);
  if (!staged_paths(*hz) || !diffusion_fade(*hz)) {
    return false;
  }
  return r4k_check_ambiator_layout(file, &state, &config) && check_snapshot(&config) &&
         check_audio(file, &state, &config, stress);
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s preset.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  if (!guards()) {
    fputs("Ambiator host setup guard failed\n", stderr);
    return EXIT_FAILURE;
  }
  FILE *file = fopen(argv[1], "rb");
  if (file == NULL) {
    perror(argv[1]);
    return EXIT_FAILURE;
  }
  uint32_t hz = 0;
  const bool ok = check(file, &hz);
  if (fclose(file) != 0 || !ok) {
    fprintf(stderr, "%s: Ambiator preset fixture failed\n", argv[1]);
    return EXIT_FAILURE;
  }
  printf("%s: 16,384 stereo aperture frames and the host stream match (%" PRIu32 " Hz)\n", argv[1],
         hz);
  return EXIT_SUCCESS;
}
