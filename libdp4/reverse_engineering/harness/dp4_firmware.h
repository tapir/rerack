/* The recorder's device adapter: the DP/4 OS image on the harness board computes
 * every host write, a fresh ESP core replays them and runs the audio. One
 * implementation covers every algorithm, driven by the dp4_effect description, so a
 * per-effect tests/firmware_<name>.c is a single DP4_FIRMWARE_GENERIC line.
 *
 * The OS image directory comes from DP4_FIRMWARE_DIR, defaulting to
 * "../firmware" as the other harness tools use it.
 */
#ifndef HARNESS_DP4_FIRMWARE_H
#define HARNESS_DP4_FIRMWARE_H

#pragma once

/* The dp4_firmware_ops entry points, the DP4_FIRMWARE_GENERIC macro and
 * dp4_firmware_generic_open()'s declaration all live in tests/dp4_record.h, which
 * is what a per-effect firmware file includes.
 *
 * tests/dp4_effect.h is C, not C++: it builds its segment list with compound
 * literals, which ISO C++ does not have. This is the only place the harness
 * compiles it, so the suppression stays here. */
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#include "dp4_record.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#endif /* HARNESS_DP4_FIRMWARE_H */
