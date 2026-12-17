#ifndef RR_VALUE_H
#define RR_VALUE_H

#include "rr_device.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline void rr_fill(const rr_effect *effect, const int *values, void *raw, size_t size) {
  for (int i = 0; i < effect->knobCount; ++i) {
    size_t off = effect->knobs[i].rawOffset;
    if (off < size && size - off >= sizeof(int))
      memcpy((unsigned char *)raw + off, values + i, sizeof(int));
  }
}

static int rr_bound(const rr_param *p, int raw) {
  return raw < p->min ? p->min : raw > p->max ? p->max : raw;
}

static inline int rr_blend_init(const rr_device *d, int effect, const int *values, rr_blend *out) {
  if (!values || !out || effect < 0 || effect >= d->effectCount)
    return 0;
  *out = (rr_blend){.wet = 1.0};
  return 1;
}

static inline int rr_fixed_index(const rr_effect *e, const char *field) {
  for (int i = 0; i < e->knobCount; ++i)
    if (e->knobs[i].fixed && strcmp(e->knobs[i].field, field) == 0)
      return i;
  return -1;
}

static inline int rr_fixed(const rr_effect *e, const int *values, const char *field, int fallback) {
  int i = rr_fixed_index(e, field);
  return i < 0 ? fallback : rr_bound(&e->knobs[i], values[i]);
}

static inline void rr_split(rr_blend *out, const rr_effect *e, const int *values,
                            enum rr_route_kind kind, const char *left, const char *right) {
  int a = rr_fixed_index(e, left), b = rr_fixed_index(e, right);
  if (a >= 0 && b >= 0 && rr_bound(&e->knobs[a], values[a]) != rr_bound(&e->knobs[b], values[b]))
    out->routes[out->routeCount++] = (rr_route){kind, a, b, NULL};
}

static int rr_lower(int c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }

static int rr_match(const char *text, const char *word, int exact) {
  do {
    size_t i = 0;
    while (word[i] && rr_lower(text[i]) == rr_lower(word[i]))
      ++i;
    if (!word[i] && (!exact || !text[i]))
      return 1;
  } while (!exact && *text++);
  return 0;
}

/* Decimal text is part of the interchange format, independent of the host locale. */
static int rr_decimal(char *out, size_t size, double value, int digits, const char *unit,
                      int sign) {
  char number[96];
  int n = snprintf(number, sizeof number, "%.*f", digits, value);
  if (n < 0 || (size_t)n >= sizeof number)
    return -1;
  if (digits > 0 && n > digits) {
    size_t i = strspn(number, "-0123456789");
    if (i < (size_t)(n - digits)) {
      number[i] = '.';
      memmove(number + i + 1, number + n - digits, (size_t)digits + 1);
    }
  }
  return snprintf(out, size, "%s%s%s%s", sign && value > 0 ? "+" : "", number,
                  unit && *unit ? " " : "", unit ? unit : "");
}

static double rr_number(const char *s) {
  s += strcspn(s, "0123456789+-.");
  int negative = *s == '-';
  if (*s == '+' || negative)
    ++s;
  double value = 0;
  while (*s >= '0' && *s <= '9')
    value = value * 10 + (*s++ - '0');
  if (*s == '.') {
    ++s;
    double scale = 1;
    while (*s >= '0' && *s <= '9') {
      scale *= 10;
      value += (*s++ - '0') / scale;
    }
  }
  if ((*s == 'e' || *s == 'E') && value != 0)
    value *= pow(10.0, strtod(s + 1, NULL));
  return negative ? -value : value;
}

#ifdef RR_CUSTOM_UNITS
#include "rr_units.inc"
#endif

static double rr_value(const rr_param *p, int raw, int linked) {
  raw = rr_bound(p, raw);
  if (p->unit == RR_FIXED)
    return raw / pow(10.0, p->decimals);
#ifdef RR_CUSTOM_UNITS
  return rr_unit_value(p, raw, linked);
#else
  (void)linked;
  return raw;
#endif
}

static double rr_milliseconds(const rr_param *p, int raw, int linked) {
  if (p->choices && p->device->role && p->device->role(p) == RR_TIME_CHOICE)
    return rr_number(p->choices->items[rr_bound(p, raw) - p->min]);
  switch ((int)p->unit) {
  case RR_MILLISECONDS:
    return rr_value(p, raw, linked);
  case RR_FIXED:
    if (p->suffix && strcmp(p->suffix, "ms") == 0)
      return rr_value(p, raw, linked);
    if (p->suffix && strcmp(p->suffix, "s") == 0)
      return 1000.0 * rr_value(p, raw, linked);
    break;
#ifdef RR_CUSTOM_TIME_UNITS
  default:
    if (p->unit >= RR_CUSTOM)
      return rr_time_scale(p->unit) * rr_value(p, raw, linked);
#endif
  }
  return nan("");
}

static enum rr_sync rr_sync_kind(const rr_param *p) {
  enum rr_role role = p->device->role ? p->device->role(p) : RR_NORMAL;
  if (p->fixed || role == RR_TEMPO_TARGET)
    return RR_SYNC_NONE;
  if (p->kind == RR_CHOICE)
    return role == RR_TIME_CHOICE ? RR_SYNC_LENGTH : RR_SYNC_NONE;
  /* Signed time windows describe modulation depth rather than duration. */
  if (p->min < 0)
    return RR_SYNC_NONE;
  if (p->rateHz || role == RR_LFO)
    return RR_SYNC_RATE;
  return isfinite(rr_milliseconds(p, p->def, 0)) ? RR_SYNC_LENGTH : RR_SYNC_NONE;
}

static int rr_text(const rr_param *p, int raw, int linked, char *out, size_t size) {
  if (p->label && raw == p->labelRaw)
    return snprintf(out, size, "%s", p->label);
  if (p->choices)
    return snprintf(out, size, "%s", p->choices->items[raw - p->min]);
  double v = rr_value(p, raw, linked);
  switch ((int)p->unit) {
  case RR_FIXED:
    return rr_decimal(out, size, v, p->decimals, p->suffix, 0);
  case RR_PERCENT:
    return snprintf(out, size, "%d %%", raw);
  case RR_DECIBELS:
    return snprintf(out, size, "%d dB", raw);
  case RR_MILLISECONDS:
    return snprintf(out, size, "%d ms", raw);
  case RR_CENTS:
    return snprintf(out, size, "%d cents", raw);
  case RR_DECIBELS_PER_SECOND:
    return snprintf(out, size, "%d dB/s", raw);
#ifdef RR_CUSTOM_UNITS
  default:
    return rr_unit_text(p, raw, linked, v, out, size);
#else
  default:
    return snprintf(out, size, "%d", raw);
#endif
  }
}

static int rr_format_short(const rr_param *p, int raw, int linked, char *out, size_t size) {
  raw = rr_bound(p, raw);
  if (p->rateHz) {
    double hz = p->rateHz(raw, linked);
    if (isfinite(hz))
      return rr_decimal(out, size, hz, hz < 1 ? 3 : 2, "Hz", 0);
  }
  return rr_text(p, raw, linked, out, size);
}

static int rr_format(const rr_param *p, int raw, int linked, char *out, size_t size) {
  raw = rr_bound(p, raw);
  if (p->rateHz) {
    double hz = p->rateHz(raw, linked);
    if (isfinite(hz)) {
      char rate[96], text[96];
      int n = rr_decimal(rate, sizeof rate, hz, hz < 1 ? 3 : 2, "Hz", 0);
      int m = rr_text(p, raw, linked, text, sizeof text);
      if (n < 0 || m < 0 || (size_t)n >= sizeof rate || (size_t)m >= sizeof text)
        return -1;
      return snprintf(out, size, "%s (%s)", rate, text);
    }
  }
  return rr_text(p, raw, linked, out, size);
}

static int rr_parse(const rr_param *p, const char *text, int linked) {
  if (!text)
    return p->def;
  if (p->rateHz) {
    const char *open = strchr(text, '(');
    if (open && strchr(open, ')')) {
      text = open + 1;
    } else if (rr_match(text, "hz", 0)) {
      double target = rr_number(text), distance = HUGE_VAL;
      int best = p->min;
      for (int raw = p->min;; ++raw) {
        double delta = fabs(p->rateHz(raw, linked) - target);
        if (delta < distance) {
          best = raw;
          distance = delta;
        }
        if (raw == p->max)
          return best;
      }
    }
  }
  if (p->label && *p->label && rr_match(text, p->label, 0))
    return p->labelRaw;
  if (p->choices)
    for (int i = 0; i < p->choices->count; ++i)
      if (rr_match(text, p->choices->items[i], 1))
        return p->min + i;
  double target = rr_number(text);
#ifdef RR_CUSTOM_UNITS
  int special = 0;
  if (rr_unit_parse(p, text, linked, &target, &special))
    return rr_bound(p, special);
#endif
  int low = p->min, high = p->max;
  while (low < high) {
    int mid = low + (int)(((int64_t)high - low) / 2);
    if (rr_value(p, mid, linked) < target)
      low = mid + 1;
    else
      high = mid;
  }
  double upper = rr_value(p, low, linked);
  if (low == p->min || target >= upper)
    return low;
  return target - rr_value(p, low - 1, linked) <= upper - target ? low - 1 : low;
}

#endif
