/* Size, Shade, Diffusion, Location, Material, Levels and Position: the
 * loader H8:0x45D18..0x475B8, one setup chain for every location and material.
 *
 *   H8:0x45D18  the ramp speed and threshold, and the gain words the loader parks
 *   H8:0x45FCC  the delay lines: each line's distance, the load gate and its
 *               coefficient block
 *   H8:0x475B8  Diffusion: the three all-pass lengths of every line
 *   H8:0x20DEE  Material band 0, the type 3 cascade design
 *   H8:0x20348  Material band 1, the type 1 bell design
 *   H8:0x2125A  Material band 2, the type 4 cascade design
 *
 * The distance table at H8:0x0d6dca holds twelve distances a location, the
 * material table six rows of three bands. The System Default trims and the
 * reflections' mixing words come from the level code.
 */
#ifndef R4K_AMBIATOR_SETUP_H
#define R4K_AMBIATOR_SETUP_H

#include "r4k_ambiator.h"
#include "r4k_base.h"

#define R4K_AMBIATOR_SETUP_KNOBS(X)                                                                \
  X(size, size, "Size", 50, 200, 200)                                                              \
  X(shade, shade, "Shade", -30, 30, 0)                                                             \
  X(diffusion, diffusion, "Diff Type", 0, 3, 1)                                                    \
  X(location, location, "Type", 0, 8, 0)                                                           \
  X(material, material, "Material", 0, 5, 2)                                                       \
  X(wet_level, wet_level, "Wet Level", -100, 0, 0)                                                 \
  X(dry_level, dry_level, "Dry Level", -100, 0, 0)                                                 \
  X(position, position, "Position", -63, 63, 0)

typedef struct {
  int size;      /* 50..200 percent, 100 is 1.0 */
  int shade;     /* -30..30, 0 is neutral */
  int diffusion; /* Diff Type: 0 off, 1 normal, 2 metal, 3 smooth */
  int location;  /* Type: 0..8 */
  int material;  /* 0..5 */
  int wet_level;  /* -100..0: off at -100, half-dB steps from -80 to 0 */
  int dry_level;  /* same level code as Wet Level */
  int position;   /* -63..63, 0 is center */
  bool dry_enabled; /* false keeps the dry path muted */
} r4k_ambiator_setup_raw;

/* 0 on success; -1 for a NULL argument or a context without a rate.
 * Every raw value is clamped to its documented range. */
int r4k_ambiator_setup_config(const r4k_context *context, const r4k_ambiator_setup_raw *raw,
                              r4k_ambiator_config *config);

#endif /* R4K_AMBIATOR_SETUP_H */
