#include "r4k_diagnostics.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int r4k_check_diagnostic(int argc, char **argv) {
  static const struct {
    const char *name;
    int (*run)(void);
  } no_args[] = {
#define R4K_DIAGNOSTIC_ENTRY(name) {#name, r4k_check_##name},
      R4K_DIAGNOSTIC_VOID(R4K_DIAGNOSTIC_ENTRY)
#undef R4K_DIAGNOSTIC_ENTRY
  };
  static const struct {
    const char *name;
    int (*run)(int, char **);
  } with_args[] = {
#define R4K_DIAGNOSTIC_ENTRY(name) {#name, r4k_check_##name},
      R4K_DIAGNOSTIC_ARGS(R4K_DIAGNOSTIC_ENTRY)
#undef R4K_DIAGNOSTIC_ENTRY
  };
  for (size_t i = 0; i < sizeof no_args / sizeof *no_args; ++i) {
    if (strcmp(argv[0], no_args[i].name) == 0) {
      return argc == 1 ? no_args[i].run() : EXIT_FAILURE;
    }
  }
  for (size_t i = 0; i < sizeof with_args / sizeof *with_args; ++i) {
    if (strcmp(argv[0], with_args[i].name) == 0) {
      return with_args[i].run(argc, argv);
    }
  }
  fprintf(stderr, "unknown diagnostic: %s\n", argv[0]);
  return EXIT_FAILURE;
}
