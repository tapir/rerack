enum {
  RR_IFX_LEVEL6 = RR_CUSTOM,
  RR_IFX_LEVEL0,
  RR_IFX_THRESHOLD,
  RR_IFX_HUSH_RELEASE,
  RR_IFX_DUCKER_RELEASE,
  RR_IFX_PAN,
  RR_IFX_PITCH,
  RR_IFX_FINE,
  RR_IFX_VOICE_DELAY,
  RR_IFX_DELAY_TIME
};

#define RR_CUSTOM_TIME_UNITS
static double rr_time_scale(int unit) {
  if (unit == RR_IFX_VOICE_DELAY || unit == RR_IFX_DELAY_TIME || unit == RR_IFX_HUSH_RELEASE)
    return 1.0;
  if (unit == RR_IFX_DUCKER_RELEASE)
    return 1000.0;
  return nan("");
}

static double rr_unit_value(const rr_param *p, int raw, int linked) {
  static const int coarse[] = {-48, -42, -38, -36, -34, -32};
  static const int hush_ms[] = {25, 50, 75, 100, 150, 200, 300, 400, 600, 800};
  static const double ducker_s[] = {0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0, 1.2,
                                    1.4, 1.6, 1.8, 2.0, 2.4, 2.8, 3.4, 4.0, 6.0, 9.0};
  switch ((int)p->unit) {
  case RR_IFX_LEVEL6:
  case RR_IFX_LEVEL0: {
    if (raw <= 0)
      return -HUGE_VAL;
    double db = raw <= 6 ? coarse[raw - 1] : raw <= 18 ? raw - 38 : -20 + 0.5 * (raw - 18);
    return p->unit == RR_IFX_LEVEL6 ? db + 6 : db;
  }
  case RR_IFX_THRESHOLD:
    return -92.0 + 3.0 * raw;
  case RR_IFX_HUSH_RELEASE:
    return hush_ms[raw];
  case RR_IFX_DUCKER_RELEASE:
    return ducker_s[raw];
  case RR_IFX_PITCH:
    return (raw - 120) * 20.0;
  case RR_IFX_FINE:
    return raw - 20.0;
  case RR_IFX_VOICE_DELAY:
    return 2.0 * raw;
  case RR_IFX_DELAY_TIME:
    return raw * (linked == 2 ? 10.0 : 5.0);
  default:
    return raw;
  }
}

static int rr_unit_text(const rr_param *p, int raw, int linked, double v, char *out, size_t size) {
  (void)linked;
  switch ((int)p->unit) {
  case RR_IFX_LEVEL6:
  case RR_IFX_LEVEL0:
    if (!raw)
      return snprintf(out, size, "-inf dB");
    return rr_decimal(out, size, v, raw > 18, "dB", raw > 18);
  case RR_IFX_DUCKER_RELEASE:
    return rr_decimal(out, size, v, 1, "s", 0);
  case RR_IFX_PITCH:
  case RR_IFX_FINE:
    return rr_decimal(out, size, v, 0, "cents", 1);
  case RR_IFX_PAN:
    return snprintf(out, size, "%s%d%s", raw <= 50 ? "<" : "", raw, raw >= 50 ? ">" : "");
  case RR_IFX_THRESHOLD:
    return rr_decimal(out, size, v, 0, "dB", 0);
  case RR_IFX_HUSH_RELEASE:
  case RR_IFX_VOICE_DELAY:
  case RR_IFX_DELAY_TIME:
    return rr_decimal(out, size, v, 0, "ms", 0);
  default:
    return snprintf(out, size, "%d", raw);
  }
}

static int rr_unit_parse(const rr_param *p, const char *text, int linked, double *target,
                         int *raw) {
  (void)linked;
  (void)target;
  *raw = 0;
  return (p->unit == RR_IFX_LEVEL6 || p->unit == RR_IFX_LEVEL0) &&
         (rr_match(text, "inf", 0) || rr_match(text, "off", 0));
}
