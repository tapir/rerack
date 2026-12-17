/* The front panel as a recorder drives it, for a knob value NRPN cannot carry:
 * the page doubles the NRPN word of a knob whose window passes 8191, so only
 * the keypad sets that knob's odd values.
 */
#ifndef H35K_PANEL_H
#define H35K_PANEL_H

#include "h35k_cosim.h"

#include <stdio.h>
#include <string.h>

#define H35K_PANEL_STEPS 16

/* The soft-key row's field (0..3) whose label is `label`, or -1. The row is the
 * LCD's third line: four ten-character fields, bracketed unless selected. */
static inline int h35k_panel_field(const char *lcd, const char *label) {
  const char *row = strchr(lcd, '\n');
  row = row != NULL ? strchr(row + 1, '\n') : NULL;
  if (row == NULL) {
    return -1;
  }
  row++;
  for (int field = 0; field < 4 && strlen(row) >= (size_t)(field + 1) * 10u; field++) {
    char text[11];
    size_t first = 0;
    size_t last = 10;
    for (size_t i = 0; i < 10u; i++) {
      const char c = row[(size_t)field * 10u + i];
      text[i] = c == '(' || c == ')' || c == '\t' ? ' ' : c;
    }
    while (first < last && text[first] == ' ') {
      first++;
    }
    while (last > first && text[last - 1u] == ' ') {
      last--;
    }
    text[last] = '\0';
    if (strcmp(text + first, label) == 0) {
      return field;
    }
  }
  return -1;
}

/* Walks the pages to the soft key `label`, pressing the soft key `through`
 * whenever it shows ("expert" to go down a level, "return" to come back) and
 * PARAMETER otherwise, selects it and enters `value` on the keypad in the
 * display's hundredths, a leading minus for a negative one. A press runs the
 * 6809 to idle without audio frames, as an NRPN does. The panel stays on the
 * knob's page. */
static inline int h35k_panel_enter_hundredths(h35k_cosim *cosim, const char *label,
                                              const char *through, int value) {
  int found = -1;
  for (int step = 0; step < H35K_PANEL_STEPS; step++) {
    const char *lcd = h35k_cosim_lcd_text(cosim);
    found = h35k_panel_field(lcd, label);
    if (found >= 0) {
      break;
    }
    const int enter = h35k_panel_field(lcd, through);
    if (h35k_cosim_press(cosim, enter >= 0 ? H35K_KEY_SOFT1 + enter : H35K_KEY_PARAMETER) != 0) {
      return -1;
    }
  }
  if (found < 0 || h35k_cosim_press(cosim, H35K_KEY_SOFT1 + found) != 0) {
    return -1;
  }
  const int magnitude = value < 0 ? -value : value;
  if (value < 0 && h35k_cosim_press(cosim, H35K_KEY_MINUS) != 0) {
    return -1;
  }
  char digits[16];
  (void)snprintf(digits, sizeof digits, "%d.%02d", magnitude / 100, magnitude % 100);
  for (const char *c = magnitude >= 100 ? digits : strchr(digits, '.'); *c != '\0'; c++) {
    if (h35k_cosim_press(cosim, *c == '.' ? H35K_KEY_DECIMAL : H35K_KEY_0 + (*c - '0')) != 0) {
      return -1;
    }
  }
  return h35k_cosim_press(cosim, H35K_KEY_ENTER);
}

#endif /* H35K_PANEL_H */
