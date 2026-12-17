enum { RR_H35K_LOW_NOTE = RR_CUSTOM };

static double rr_unit_value(const rr_param *p, int raw, int linked) {
  if (p->unit == RR_H35K_LOW_NOTE)
    return 16.3516 * pow(2.0, (raw + 12.0 * linked - 10) / 12.0);
  return raw;
}

static int rr_unit_text(const rr_param *p, int raw, int linked, double v, char *out, size_t size) {
  if (p->unit != RR_H35K_LOW_NOTE)
    return snprintf(out, size, "%d", raw);
  int64_t note = raw + 12 * (int64_t)linked - 10;
  if (note < 0)
    return rr_decimal(out, size, v, 1, "Hz", 0);
  static const char letters[] = "CCDDEFFGGAAB";
  int i = (int)(note % 12);
  return snprintf(out, size, "%c%lld%s", letters[i], (long long)(note / 12),
                  i && letters[i] == letters[i - 1] ? "#" : "");
}

static int rr_unit_parse(const rr_param *p, const char *text, int linked, double *target,
                         int *raw) {
  (void)target;
  if (p->unit != RR_H35K_LOW_NOTE)
    return 0;
  while (*text == ' ')
    ++text;
  int letter = rr_lower(*text);
  if (letter < 'a' || letter > 'g')
    return 0;
  static const int semitone[] = {9, 11, 0, 2, 4, 5, 7};
  int octave = -1, sharp = 0;
  for (++text; *text; ++text) {
    if (*text == '#' && !sharp)
      sharp = 1;
    else if (*text >= '0' && *text <= '9' && octave < 0)
      octave = *text - '0';
    else if (*text != ' ')
      return 0;
  }
  if (octave < 0)
    return 0;
  int64_t note = 10 + semitone[letter - 'a'] + sharp + 12 * (octave - (int64_t)linked);
  *raw = note < p->min ? p->min : note > p->max ? p->max : (int)note;
  return 1;
}
