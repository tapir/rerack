#include <rr_limits.h>
#include <rr_registry.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr)                                                                          \
  do {                                                                                       \
    if (!(expr)) {                                                                           \
      fprintf(stderr, "%s:%d: %s: %s\n", __FILE__, __LINE__, key, #expr);                    \
      return EXIT_FAILURE;                                                                   \
    }                                                                                        \
  } while (0)

static int valid_channels(const rr_channels *c) {
  if (!c || !c->detail || !*c->detail || c->input < RR_IN_AVERAGE || c->input > RR_IN_MONO ||
      c->output < RR_OUT_MONO || c->output > RR_OUT_RIGHT || c->left < RR_CH_AUDIO ||
      c->left > RR_CH_CONTROL || c->right < RR_CH_AUDIO || c->right > RR_CH_CONTROL)
    return 0;
  if (c->layout == RR_INPUT_GENERATOR)
    return c->left == RR_CH_UNUSED && c->right == RR_CH_UNUSED && !c->supportedModes &&
           c->defaultMode == RR_MODE_NONE;
  if (!(c->supportedModes & c->defaultMode) || (c->defaultMode & (c->defaultMode - 1)) ||
      (c->supportedModes & ~(uint32_t)(RR_MODE_STEREO | RR_MODE_SWAP | RR_SINGLE_MODES)))
    return 0;
  if (c->layout == RR_INPUT_MONO)
    return !(c->supportedModes & ~(uint32_t)RR_SINGLE_MODES) &&
           ((c->input == RR_IN_RIGHT && c->left == RR_CH_UNUSED && c->right == RR_CH_AUDIO) ||
            ((c->input == RR_IN_LEFT || c->input == RR_IN_MONO) && c->left == RR_CH_AUDIO &&
             c->right == RR_CH_UNUSED));
  if (c->layout == RR_INPUT_SPECIALIZED)
    return c->input == RR_IN_ROLES && c->left != RR_CH_UNUSED && c->right != RR_CH_UNUSED &&
           c->left != c->right && (c->supportedModes & RR_SINGLE_MODES);
  return c->layout == RR_INPUT_STEREO && c->left == RR_CH_AUDIO && c->right == RR_CH_AUDIO &&
         c->input != RR_IN_ROLES && c->input != RR_IN_MONO && c->input != RR_IN_LEFT &&
         c->input != RR_IN_RIGHT;
}

int main(void) {
  int effect_count = 0, param_count = 0;
  int routes = 0;
  const char *key = "categories";
  CHECK(rr_family_index(NULL) == -1 && rr_family_index("") == -1);
  for (size_t i = 0; i < sizeof rr_families / sizeof rr_families[0]; ++i)
    CHECK(rr_family_index(rr_families[i]) == (int)i);

  for (size_t i = 0; i < RR_DEVICE_COUNT; ++i) {
    const rr_device *d = rr_devices[i]();
    key = "device";
    CHECK(d && d->name && d->effects && d->effectCount > 0 && d->format && d->formatShort &&
          d->parse && d->value && d->milliseconds && d->blend && d->syncKind);
    CHECK(d->resolutionBits > 0 && d->deviceRate && d->deviceRate(48000.0) > 0);
    CHECK(d->channels && !d->channels(-1, NULL, 48000) && !d->channels(d->effectCount, NULL, 48000));
    rr_blend b;
    int values[RR_MAX_KNOBS] = {0};
    CHECK(!d->blend(-1, values, &b) && !d->blend(d->effectCount, values, &b));
    CHECK(!d->blend(0, NULL, &b) && !d->blend(0, values, NULL));
    for (int j = 0; j < d->effectCount; ++j) {
      const rr_effect *e = &d->effects[j];
      CHECK(e->key && e->name && e->knobs && e->knobCount > 0);
      key = e->key;
      CHECK(rr_family_index(e->family) >= 0);
      ++effect_count;
      CHECK(e->bpmKnob >= -1 && e->bpmKnob < e->knobCount);
      for (int k = 0; k < e->pageCount; ++k) {
        CHECK(e->pages && e->pages[k].name && e->pages[k].knobs);
        for (int n = 0; n < e->pages[k].knobCount; ++n)
          CHECK(e->pages[k].knobs[n] >= 0 && e->pages[k].knobs[n] < e->knobCount);
      }
      const rr_engine *api = e->engine;
      CHECK(api && api->bytes && api->configure && api->reset && api->copy && api->process &&
            api->sleepFrames && api->sleepFrames(d->deviceRate(48000.0)) >= 0);
      CHECK(api->glideSeconds >= 0 && api->fadeSeconds > 0);
      for (int k = 0; k < e->knobCount; ++k) {
        const rr_param *p = &e->knobs[k];
        ++param_count;
        CHECK(p->device == d && p->name && p->field);
        CHECK(p->min <= p->def && p->def <= p->max);
        CHECK(p->link >= -1 && p->link < e->knobCount && p->link != k);
        CHECK((p->kind == RR_CHOICE) == (p->choices != NULL));
        int linked = p->link < 0 ? 0 : e->knobs[p->link].def;
        if (p->choices) {
          CHECK(p->choices->count == p->max - p->min + 1);
          for (int n = 0; n < p->choices->count; ++n) {
            const char *item = p->choices->items[n];
            CHECK(item && d->parse(p, item, linked) == p->min + n);
          }
        }
        char small[2] = {'x', 'x'};
        int len = d->format(p, p->def, linked, NULL, 0);
        CHECK(len > 0 && d->format(p, p->def, linked, small, sizeof small) == len);
        CHECK(small[1] == '\0');
        int compact = d->formatShort(p, p->def, linked, NULL, 0);
        CHECK(compact > 0 && compact <= len);
        CHECK(d->formatShort(p, p->def, linked, small, sizeof small) == compact);
        CHECK(small[1] == '\0');
        enum rr_sync sync = d->syncKind(p);
        CHECK(sync >= RR_SYNC_NONE && sync <= RR_SYNC_RATE);
        CHECK(!p->fixed || sync == RR_SYNC_NONE);
      }
      CHECK((size_t)e->knobCount <= sizeof values / sizeof values[0]);
      const unsigned rate = (unsigned)lround(d->deviceRate(48000.0));
      for (int k = 0; k < e->knobCount; ++k)
        values[k] = e->knobs[k].fixed ? e->knobs[k].fixedRaw : e->knobs[k].def;
      const rr_channels *defaults = d->channels(j, NULL, rate);
      const rr_channels *active = d->channels(j, values, rate);
      CHECK(valid_channels(defaults) && valid_channels(active));
      CHECK(defaults->input == active->input && defaults->output == active->output &&
            defaults->left == active->left && defaults->right == active->right &&
            defaults->layout == active->layout && defaults->defaultMode == active->defaultMode &&
            defaults->supportedModes == active->supportedModes && !strcmp(defaults->detail, active->detail));
      for (int k = 0; k < e->knobCount; ++k) {
        const rr_param *p = e->knobs + k;
        if (p->fixed) continue;
        values[k] = p->min;
        CHECK(valid_channels(d->channels(j, values, rate)));
        values[k] = p->max;
        CHECK(valid_channels(d->channels(j, values, rate)));
        values[k] = p->def;
      }
      void *live = calloc(1, api->bytes);
      void *copy = calloc(1, api->bytes);
      CHECK(live && copy && api->configure(live, e, rate, values, NAN));
      api->reset(live);
      float in[256] = {0.5f}, a[2][256], bcopy[2][256];
      api->process(live, in, in, a[0], a[1], 256);
      api->copy(copy, live);
      CHECK(!api->configure(live, e, rate, NULL, NAN));
      api->process(live, in, in, a[0], a[1], 256);
      api->process(copy, in, in, bcopy[0], bcopy[1], 256);
      CHECK(memcmp(a, bcopy, sizeof a) == 0);
      free(copy);
      free(live);
      if (d->conversionDelay) {
        const double delay = d->conversionDelay(j, rate);
        CHECK(isfinite(delay) && delay >= 0);
      }
      CHECK(e->deviceLatency[0] >= 0 && e->deviceLatency[1] >= 0);
      CHECK(e->nativeDryDelay[0] >= 0 && e->nativeDryDelay[1] >= 0);
      for (int low = -1; low < e->knobCount; ++low) {
        if (low >= 0 && !e->knobs[low].fixed)
          continue;
        for (int k = 0; k < e->knobCount; ++k)
          values[k] = k == low ? e->knobs[k].min : e->knobs[k].max;
        CHECK(d->blend(j, values, &b));
        CHECK(isfinite(b.wet) && isfinite(b.dry) && !isnan(b.inputDb) && !isnan(b.outputDb));
        CHECK(b.routeCount >= 0 &&
              (size_t)b.routeCount <= sizeof b.routes / sizeof b.routes[0]);
        for (int n = 0; n < b.routeCount; ++n) {
          const rr_route *r = &b.routes[n];
          CHECK(r->first >= 0 && r->first < e->knobCount && e->knobs[r->first].fixed);
          CHECK(r->kind >= RR_SPLIT_CHANNELS && r->kind <= RR_PANNED_DRY);
          routes |= 1 << r->kind;
          if (r->kind == RR_SPLIT_CHANNELS || r->kind == RR_SPLIT_ENGINES) {
            CHECK(r->second >= 0 && r->second < e->knobCount && e->knobs[r->second].fixed);
            CHECK(values[r->first] != values[r->second]);
          } else {
            CHECK(r->second == -1 && b.dry > 0.0 && values[r->first] != 0);
            CHECK(r->kind != RR_GATED_DRY || (r->processor && *r->processor));
          }
        }
      }
    }
  }
  key = "routing";
  CHECK(routes == ((1 << RR_SPLIT_CHANNELS) | (1 << RR_SPLIT_ENGINES) | (1 << RR_GATED_DRY) |
                   (1 << RR_PANNED_DRY)));
  printf("device_test: %d effects, %d parameters\n", effect_count, param_count);
  return EXIT_SUCCESS;
}
