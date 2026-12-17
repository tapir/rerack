#include "r4k_process.h"

#include <stdio.h>

#define FRAMES 277u

typedef struct {
  int32_t offset;
} r4k_stream_config;

typedef struct {
  r4k_chunk chunk;
} r4k_stream_state;

void r4k_stream_process_split(r4k_stream_state *state, const r4k_stream_config *config,
                              const int32_t *in_l, const int32_t *in_r, int32_t *out_l,
                              int32_t *out_r, size_t frames);
void r4k_stream_process_f32(r4k_stream_state *state, const r4k_stream_config *config,
                            const float *in_l, const float *in_r, float *out_l, float *out_r,
                            size_t frames);
void r4k_stream_process_interleaved(r4k_stream_state *state, const r4k_stream_config *config,
                                    const int32_t *in, int32_t *out, size_t frames);
void r4k_stream_process_frame(r4k_stream_state *state, const r4k_stream_config *config,
                              const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]);

static void stream_frame(r4k_stream_state *state, const r4k_stream_config *config,
                         const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]) {
  if (r4k_chunk_frame(&state->chunk, in, out)) {
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; i++) {
      state->chunk.out[i] = state->chunk.in[i] + config->offset;
    }
  }
}

R4K_PROCESS_DEFINE(stream, stream_frame)

static int check_context(void) {
  r4k_context context;
  const unsigned rates[] = {44100, 48000, 88200, 96000};
  for (size_t i = 0; i < sizeof(rates) / sizeof(*rates); i++) {
    if (r4k_context_init(&context, rates[i]) != 0 || r4k_context_rate(&context) != rates[i]) {
      return 1;
    }
  }
  const unsigned refused[] = {0, 32000, 44101, 64000, 96001, 192000};
  for (size_t i = 0; i < sizeof(refused) / sizeof(*refused); i++) {
    const r4k_context direct = {refused[i]};
    if (r4k_context_init(&context, refused[i]) != -1 || r4k_context_rate(&context) != 0 ||
        r4k_context_rate(&direct) != 0) {
      return 1;
    }
  }
  return r4k_context_init(NULL, 48000) != -1 ||
         // cppcheck-suppress knownConditionTrueFalse -- asserts the NULL context contract
         r4k_context_rate(NULL) != 0;
}

static int check_dsp_math(void) {
  const int64_t sign = INT64_C(1) << 55;
  if (r4k_acc56(sign - 1) != sign - 1 || r4k_acc56(sign) != -sign || r4k_acc56(-sign) != -sign ||
      r4k_acc56(-sign - 1) != sign - 1 || r4k_acc56((sign << 1) + 1) != 1 ||
      r4k_acc56(-(sign << 1) - 1) != -1) {
    fputs("DSP accumulator: incorrect 56-bit wrap\n", stderr);
    return 1;
  }
  const int32_t words[] = {-0x800001, -0x800000, -2, -1, 0, 1, 0x7fffff, 0x800000};
  for (size_t i = 0; i < sizeof words / sizeof *words; ++i) {
    const int32_t word = words[i];
    const int64_t half = r4k_word_acc(word) + R4K_ACC_STEP / 2;
    for (int delta = -1; delta <= 1; ++delta) {
      const int32_t rounded = word + (delta > 0 || (delta == 0 && word % 2 != 0));
      if (r4k_floor_step24(half + delta) != word || r4k_round_word(half + delta) != rounded ||
          r4k_round_store24(half + delta) != r4k_clamp_raw(rounded, -0x800000, 0x7fffff)) {
        fputs("DSP rounding: incorrect half step or saturation\n", stderr);
        return 1;
      }
    }
  }
  return 0;
}

static int check_stream(void) {
  const r4k_stream_config config = {7};
  int32_t input[FRAMES][R4K_CHANNELS];
  int32_t frame[FRAMES][R4K_CHANNELS];
  int32_t interleaved[FRAMES * R4K_CHANNELS];
  int32_t split[R4K_CHANNELS][FRAMES];
  float f32[R4K_CHANNELS][FRAMES];
  for (unsigned i = 0; i < FRAMES; i++) {
    frame[i][0] = input[i][0] = 0x7f000000 | (0x1234 * (int32_t)(i + 1u));
    frame[i][1] = input[i][1] = -(0x5678 * (int32_t)(i + 1u));
    for (unsigned channel = 0; channel < R4K_CHANNELS; channel++) {
      interleaved[R4K_CHANNELS * i + channel] = input[i][channel];
      split[channel][i] = input[i][channel];
      f32[channel][i] = (float)r4k_s24((uint32_t)input[i][channel]) * 0x1p-23f;
    }
  }

  r4k_stream_state a = {0}, b = {0}, c = {0}, d = {0};
  r4k_stream_process_interleaved(&b, &config, NULL, NULL, 0);
  r4k_stream_process_split(&c, &config, NULL, NULL, NULL, NULL, 0);
  r4k_stream_process_f32(&d, &config, NULL, NULL, NULL, NULL, 0);
  for (unsigned i = 0; i < 7; i++) {
    r4k_stream_process_frame(&a, &config, frame[i], frame[i]);
  }
  r4k_stream_process_interleaved(&b, &config, interleaved, interleaved, FRAMES);
  r4k_stream_process_split(&c, &config, split[0], split[1], split[0], split[1], FRAMES);
  r4k_stream_process_f32(&d, &config, f32[0], f32[1], f32[0], f32[1], 7);
  r4k_stream_process_f32(&d, &config, f32[0] + 7, f32[1] + 7, f32[0] + 7, f32[1] + 7, FRAMES - 7);
  for (unsigned i = 7; i < FRAMES; i++) {
    r4k_stream_process_frame(&a, &config, frame[i], frame[i]);
  }

  for (unsigned i = 0; i < FRAMES; i++) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; channel++) {
      const int32_t expected =
          i < R4K_LATENCY_FRAMES
              ? 0
              : r4k_s24((uint32_t)input[i - R4K_LATENCY_FRAMES][channel]) + config.offset;
      if (frame[i][channel] != expected || interleaved[R4K_CHANNELS * i + channel] != expected ||
          split[channel][i] != expected || f32[channel][i] != (float)expected * 0x1p-23f) {
        fprintf(stderr, "stream frame %u channel %u: expected %d\n", i, channel, expected);
        return 1;
      }
    }
  }
  return 0;
}

int main(void) {
  if (check_context()) {
    fputs("context: invalid sample rate handling\n", stderr);
    return 1;
  }
  if (check_dsp_math() || check_stream()) {
    return 1;
  }
  puts("context and process entry points: bit-exact");
  return 0;
}
