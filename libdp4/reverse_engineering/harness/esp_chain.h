// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Several ESP units exchanging audio over the board's serial links: one fresh core
// per unit, a frame that runs every unit exactly one pass, and the transfer of the
// serial words at the frame boundary. The wiring is the schematic's (sheet 2, U32,
// U50 and U57), so esp_chain::frame() is the single place that applies it and
// multiunit_wiring scores the alternatives against what the algorithms do.

#ifndef HARNESS_ESP_CHAIN_H
#define HARNESS_ESP_CHAIN_H

#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "esp_replay.h"
#include "os_session.h"

namespace dp4 {

// ser_r()/ser_w() channel offsets. esp_replay names SER0L/R and SER3L/R because a
// single-unit program uses that pair; the host's serial control $18 = $6B makes
// SER0 and SER2 the unit's inputs and SER1 and SER3 its outputs, so a chain needs
// all four.
constexpr int SER1_LEFT = 2;
constexpr int SER1_RIGHT = 3;
constexpr int SER2_LEFT = 4;
constexpr int SER2_RIGHT = 5;

// Where one input pair of a unit comes from.
constexpr int SERIAL_SILENCE = -1;
constexpr int SERIAL_CONVERTER = -2;

struct serial_source {
  // SERIAL_SILENCE, SERIAL_CONVERTER, or the index of the core whose output pair
  // `pair` this receiver reads.
  int unit = SERIAL_SILENCE;
  int pair = SER1_LEFT;
};

// The board's own select for one preset, as the OS leaves it: U32's ESPSEL index
// (port 1 bits 2/3) and the four HALT pins (U57's high nibble).
struct board_state {
  // 0 feeds the CD pair from AB's output, 1 from the converters, 2 from input jacks
  // 3/4, 3 from ground; 1 and 2 also put AB on output jacks 1/2.
  int select = 1;
  // One bit per physical unit: a halted unit runs no pass and its pair partner
  // answers U50 for the pair.
  unsigned halted = 0;
};

// Which unit's output each unit's input pairs carry, and which pairs the jack pairs
// hear. multiunit_wiring scores the alternatives against the algorithms' documented
// behaviour; esp_chain::board_rule() is the schematic's own rule.
struct serial_rule {
  // Per core: where its SER2 pair comes from. Empty builds the board's own wiring in
  // esp_chain::load(), which is what every caller but the wiring search wants.
  std::vector<serial_source> ser2;
  // The physical unit each core is, in load order. Empty reads as core i = unit i.
  std::vector<int> units;
  // Which of a pair's two output pairs its jack pair carries.
  bool out_ser1 = true;
  bool out_ser3 = false;
  board_state board;
};

class esp_chain {
public:
  explicit esp_chain(serial_rule rule = serial_rule());

  // One fresh core per unit, each from that unit's own host-write log, released
  // where the OS released it: at slot 0 with the load's state and no pass run.
  void load(std::span<const std::vector<esp_host_write>> logs);

  // Later host writes, applied to one unit between frames the way the OS makes them.
  void apply(size_t unit, std::span<const esp_host_write> writes);

  // Every unit runs exactly one pass. The serial words cross at the frame boundary,
  // so a receiver sees the sender's previous pass: every unit's HALT is latched on
  // the same L/RCLK, which clocks the passes together and makes the transfer one
  // frame late. The muxes are transparent at that instant, so the converter and AB
  // paths cross the boundary alike.
  void frame(s16 in_left, s16 in_right);

  // What the output jacks carry, summed and saturated: the two stereo pairs are one
  // combination at the converters until a cable reaches output 3, which sums 3/4
  // into 1/2 (manual, page 19).
  s16 left() const { return m_out_left; }
  s16 right() const { return m_out_right; }
  // What one unit's output pair carries this pass.
  s16 left(size_t unit, int pair);
  s16 right(size_t unit, int pair);

  size_t units() const { return m_cores.size(); }
  esp_replay &core(size_t unit) { return *m_cores.at(unit); }
  const serial_rule &rule() const { return m_rule; }

  // Every unit has an END the core can stop on.
  bool executable();

  // The schematic's wiring for the units a preset occupies, in unit order, and the
  // board state the OS leaves that preset in: converters to SER0 of unit A and B
  // (net A/D_1_2), U32 into SER0 of C and D, SER3 of a unit into its partner's SER2,
  // and U50 taking SER1 of a pair's second unit, or of its first when the second is
  // halted, to the pair's jack.
  static serial_rule board_rule(std::span<const int> units, board_state state = board_state());

  // The rule a recorded fixture compares against: a multi-unit kernel's frame entry
  // points report their pair as SER1 plus SER3, so the harness sums both output pairs
  // of each pair's last unit. A fixture records an effect's output, not a jack.
  static serial_rule effect_rule(std::span<const int> units);

private:
  serial_rule m_rule;
  std::vector<std::unique_ptr<esp_replay>> m_cores;
  // The two output pairs each unit wrote on the pass before this one.
  std::vector<std::pair<s16, s16>> m_ser1;
  std::vector<std::pair<s16, s16>> m_ser3;
  // U32 index 0 feeds the AB pair's output to CD, from the pass before.
  std::pair<s16, s16> m_cd_input;
  s16 m_out_left = 0;
  s16 m_out_right = 0;
};

} // namespace dp4

#endif // HARNESS_ESP_CHAIN_H
