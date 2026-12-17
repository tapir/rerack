/* Factory-preset dump for reverse_engineering/export_presets.py: the effects'
 * knob tables, one effect's knob values per factory program through the
 * firmware's own load, and per program the OS's algorithm, LCD name and the
 * parameter words it still writes at rest. Firmware-only, like h35k_record.
 */
#include "h35k_effect.h"
#include "h35k_firmware.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PRESETS_MAX_KNOBS 96u
/* Quiet runs: half a second to clear a load's own start-up writes, then one second
 * counted, so a preset that only settles cannot look like a moving parameter. */
#define PRESETS_QUIET_SETTLE 22050
#define PRESETS_QUIET_WINDOW 44100

static const h35k_firmware_ops *const k_firmware[] = {
#define H35K_FIRMWARE_ENTRY(name) &h35k_firmware_##name,
    H35K_EFFECTS(H35K_FIRMWARE_ENTRY)
#undef H35K_FIRMWARE_ENTRY
};

#define FIRMWARE_COUNT (sizeof k_firmware / sizeof k_firmware[0])

static void print_table(void) {
  for (size_t effect = 0; effect < FIRMWARE_COUNT; effect++) {
    const h35k_effect *info = k_firmware[effect]->effect;
    printf("table\t%s\t%u\n", info->name, info->knobs);
    for (unsigned knob = 0; knob < info->knobs; knob++) {
      const h35k_knob *record = &info->knob[knob];
      printf("knob\t%s\t%u\t%d\t%d\t%d\t%s\n", info->name, knob, record->min, record->max,
             record->def, record->name);
    }
  }
}

static int print_values(int argc, char **argv) {
  const char *name = argv[2];
  const h35k_firmware_ops *ops = NULL;
  for (size_t i = 0; i < FIRMWARE_COUNT && ops == NULL; i++) {
    if (strcmp(k_firmware[i]->effect->name, name) == 0) {
      ops = k_firmware[i];
    }
  }
  if (ops == NULL) {
    fprintf(stderr, "no effect is called %s\n", name);
    return 2;
  }
  void *instance = ops->open();
  if (instance == NULL) {
    fprintf(stderr, "%s: the firmware did not boot\n", name);
    return 1;
  }
  int status = 0;
  for (int i = 3; i < argc; i++) {
    int32_t values[PRESETS_MAX_KNOBS] = {0};
    const int program = atoi(argv[i]);
    if (ops->load_program == NULL || ops->load_program(instance, program, values) != 0) {
      printf("fail\t%s\t%d\n", name, program);
      status = 1;
      continue;
    }
    printf("values\t%s\t%d\t%u", name, program, ops->effect->knobs);
    for (unsigned knob = 0; knob < ops->effect->knobs; knob++) {
      printf("\t%d", (int)values[knob]);
    }
    printf("\n");
    fflush(stdout);
  }
  ops->close(instance);
  return status;
}

/* One board for every program: the OS's own answer for the algorithm and the name,
 * plus the host words it writes once the load has settled and over the next second. */
static int scan(int argc, char **argv) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.instant_host = 1;
  h35k_cosim *cosim = h35k_cosim_create(&config);
  if (cosim == NULL || h35k_cosim_boot(cosim, 44100 * 30) != 0) {
    fprintf(stderr, "the firmware did not boot\n");
    h35k_cosim_destroy(cosim);
    return 1;
  }
  int status = 0;
  for (int i = 2; i < argc; i++) {
    const int program = atoi(argv[i]);
    if (h35k_cosim_load_program(cosim, program) < 0) {
      printf("fail\t%d\n", program);
      status = 1;
      continue;
    }
    /* The program page prints the number and the name; a load alone leaves the LCD
     * showing whatever page the panel was on. */
    if (h35k_cosim_press(cosim, H35K_KEY_PROGRAM) != 0) {
      printf("fail\t%d\n", program);
      status = 1;
      continue;
    }
    const char *lcd = h35k_cosim_lcd_text(cosim);
    const size_t line = strcspn(lcd, "\n");
    if (h35k_firmware_run_silence(cosim, PRESETS_QUIET_SETTLE) != 0) {
      printf("fail\t%d\n", program);
      status = 1;
      continue;
    }
    h35k_cosim_clear_host_words(cosim);
    if (h35k_firmware_run_silence(cosim, PRESETS_QUIET_WINDOW) != 0) {
      printf("fail\t%d\n", program);
      status = 1;
      continue;
    }
    printf("scan\t%d\t%u\t%.*s\t%zu\n", program, (unsigned)h35k_cosim_host_ram(cosim, 0x600A),
           (int)line, lcd, h35k_cosim_host_word_count(cosim));
    fflush(stdout);
  }
  h35k_cosim_destroy(cosim);
  return status;
}

int main(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "--table") == 0) {
    print_table();
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--values") == 0) {
    return print_values(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--scan") == 0) {
    return scan(argc, argv);
  }
  fprintf(stderr, "usage: %s --table | --values <effect> <program>... | --scan <program>...\n",
          argv[0]);
  return 2;
}
