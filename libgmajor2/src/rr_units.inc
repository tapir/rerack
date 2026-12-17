enum {
  RR_SPEED = RR_CUSTOM,
  RR_CUT,
  RR_EQ_FREQ,
  RR_EQ_WIDTH,
  RR_ADV_DELAY_MS,
  RR_REVERB_DECAY,
  RR_UNIVIBE_SECONDS,
  RR_GATE_THRESHOLD
};

#define RR_CUSTOM_TIME_UNITS
static double rr_time_scale(int unit) {
  if (unit == RR_ADV_DELAY_MS)
    return 1.0;
  if (unit == RR_REVERB_DECAY || unit == RR_UNIVIBE_SECONDS)
    return 1000.0;
  return nan("");
}

static double rr_unit_value(const rr_param *p, int raw, int linked) {
  (void)linked;
  switch ((int)p->unit) {
  case RR_SPEED:
    return 0.05 * pow(10.0, raw / 80.0);
  case RR_CUT:
    return 20.0 * pow(10.0, raw / 20.0);
  case RR_EQ_FREQ:
    return pow(10.0, 1.0 + (raw + 24.0) / 80.0);
  case RR_EQ_WIDTH:
    return pow(2.0, (raw - 10.0) / 3.0);
  case RR_ADV_DELAY_MS:
  case RR_REVERB_DECAY:
    return raw / 10.0;
  case RR_UNIVIBE_SECONDS:
    return raw * 0.05;
  default:
    return raw;
  }
}

static int rr_unit_text(const rr_param *p, int raw, int linked, double v, char *out, size_t size) {
  (void)linked;
  switch ((int)p->unit) {
  case RR_SPEED:
    if (p->min == 37 && raw == 37)
      return snprintf(out, size, "Stop");
    return rr_decimal(out, size, v, v < 1 ? 3 : 2, "Hz", 0);
  case RR_CUT:
  case RR_EQ_FREQ:
    if (p->unit == RR_EQ_FREQ && raw == 241)
      return snprintf(out, size, "Off");
    if (v < 100)
      return rr_decimal(out, size, v, 1, "Hz", 0);
    if (v < 1000)
      return snprintf(out, size, "%ld Hz", lround(v));
    return rr_decimal(out, size, v / 1000, 2, "kHz", 0);
  case RR_EQ_WIDTH:
    return rr_decimal(out, size, v, 2, "oct", 0);
  case RR_ADV_DELAY_MS:
    return rr_decimal(out, size, v, 1, "ms", 0);
  case RR_REVERB_DECAY:
    return rr_decimal(out, size, v, 1, "s", 0);
  case RR_UNIVIBE_SECONDS:
    return rr_decimal(out, size, v, 2, "s", 0);
  case RR_GATE_THRESHOLD:
    if (raw == -61)
      return snprintf(out, size, "Off");
    return snprintf(out, size, "%d dB", raw);
  default:
    return snprintf(out, size, "%d", raw);
  }
}

static int rr_unit_parse(const rr_param *p, const char *text, int linked, double *target,
                         int *raw) {
  (void)linked;
  if ((p->unit == RR_EQ_FREQ || p->unit == RR_GATE_THRESHOLD) && rr_match(text, "off", 0)) {
    *raw = p->unit == RR_EQ_FREQ ? 241 : -61;
    return 1;
  }
  if (p->unit == RR_SPEED && p->min == 37 && rr_match(text, "stop", 0)) {
    *raw = 37;
    return 1;
  }
  if ((p->unit == RR_CUT || p->unit == RR_EQ_FREQ) && rr_match(text, "khz", 0))
    *target *= 1000;
  return 0;
}
