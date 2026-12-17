// license:BSD-3-Clause
// copyright-holders:libdp4 harness

#include "esp_chain.h"

#include <utility>

namespace dp4 {
namespace {

void write_pair(esp_replay &core, int first, std::pair<s16, s16> value) {
  core.device().ser_w(first, value.first);
  core.device().ser_w(first + 1, value.second);
}

std::pair<s16, s16> read_pair(esp_replay &core, int first) {
  return {s16(core.device().ser_r(first)), s16(core.device().ser_r(first + 1))};
}

using samples = std::pair<int32_t, int32_t>;

s16 clamp_sample(int32_t sample) {
  return s16(sample > 0x7fff ? 0x7fff : sample < -0x8000 ? -0x8000 : sample);
}

std::pair<s16, s16> clamp_pair(samples value) {
  return {clamp_sample(value.first), clamp_sample(value.second)};
}

} // namespace

esp_chain::esp_chain(serial_rule rule) : m_rule(std::move(rule)) {}

serial_rule esp_chain::board_rule(std::span<const int> units, board_state state) {
  serial_rule rule;
  rule.units.assign(units.begin(), units.end());
  rule.out_ser1 = true;
  rule.out_ser3 = false;
  rule.board = state;
  rule.ser2.assign(units.size(), serial_source{SERIAL_SILENCE, SER1_LEFT});
  for (size_t index = 0; index < units.size(); ++index) {
    // The units pair up from A: B reads A's SER3 and A reads B's, so one delay can
    // run through both memories and its regeneration can close the loop.
    int const partner = units[index] ^ 1;
    for (size_t other = 0; other < units.size(); ++other) {
      if (units[other] == partner)
        rule.ser2[index] = serial_source{int(other), SER_OUT_LEFT};
    }
  }
  return rule;
}

serial_rule esp_chain::effect_rule(std::span<const int> units) {
  serial_rule rule = board_rule(units);
  rule.out_ser3 = true;
  return rule;
}

void esp_chain::load(std::span<const std::vector<esp_host_write>> logs) {
  if (m_rule.units.empty()) {
    m_rule.units.clear();
    for (size_t unit = 0; unit < logs.size(); ++unit)
      m_rule.units.push_back(int(unit));
  }
  if (m_rule.ser2.empty())
    m_rule.ser2.assign(logs.size(), serial_source{SERIAL_SILENCE, SER1_LEFT});
  m_cores.clear();
  for (const std::vector<esp_host_write> &log : logs) {
    std::unique_ptr<esp_replay> core(new esp_replay);
    core->load(log);
    m_cores.push_back(std::move(core));
  }
  m_ser1.assign(m_cores.size(), std::pair<s16, s16>(0, 0));
  m_ser3.assign(m_cores.size(), std::pair<s16, s16>(0, 0));
  m_cd_input = {0, 0};
  m_out_left = 0;
  m_out_right = 0;
}

void esp_chain::apply(size_t unit, std::span<const esp_host_write> writes) {
  if (unit < m_cores.size())
    m_cores[unit]->apply(writes);
}

bool esp_chain::executable() {
  for (std::unique_ptr<esp_replay> const &core : m_cores) {
    if (!core->executable())
      return false;
  }
  return !m_cores.empty();
}

s16 esp_chain::left(size_t unit, int pair) {
  return unit < m_cores.size() ? read_pair(*m_cores[unit], pair).first : s16(0);
}

s16 esp_chain::right(size_t unit, int pair) {
  return unit < m_cores.size() ? read_pair(*m_cores[unit], pair).second : s16(0);
}

void esp_chain::frame(s16 in_left, s16 in_right) {
  size_t const count = m_cores.size();
  std::pair<s16, s16> const converter(in_left, in_right);
  std::vector<std::pair<s16, s16>> ser1(m_ser1);
  std::vector<std::pair<s16, s16>> ser3(m_ser3);

  auto const physical = [&](size_t unit) {
    return (unit < m_rule.units.size()) ? m_rule.units[unit] : int(unit);
  };
  auto const halted = [&](int unit) { return ((m_rule.board.halted >> unit) & 1u) != 0u; };
  auto const core_of = [&](int unit) {
    for (size_t index = 0; index < count; ++index) {
      if (physical(index) == unit)
        return int(index);
    }
    return -1;
  };
  // U50: the pair's second unit answers, or its first while the second is halted or
  // holds no unit. A pair with no second unit has no SER1 path on the board, so there
  // the lone unit's own output pair answers: a first-unit window writes SER3.
  auto const pair_out = [&](int pair) {
    int const second = core_of((2 * pair) + 1);
    int const first = core_of(2 * pair);
    bool const paired = (second >= 0) && !halted((2 * pair) + 1);
    int const chosen = paired ? second : (((first >= 0) && !halted(2 * pair)) ? first : -1);
    if (chosen < 0)
      return samples(0, 0);
    samples out(0, 0);
    if (m_rule.out_ser1) {
      out.first += ser1[size_t(chosen)].first;
      out.second += ser1[size_t(chosen)].second;
    }
    if (m_rule.out_ser3 || !paired) {
      out.first += ser3[size_t(chosen)].first;
      out.second += ser3[size_t(chosen)].second;
    }
    return out;
  };
  // The serial words cross at the frame boundary: a receiver reads the pair the
  // sender had registered on the pass before.
  auto const resolve = [&](serial_source const &source) {
    if (source.unit == SERIAL_CONVERTER)
      return converter;
    if ((source.unit < 0) || (size_t(source.unit) >= count))
      return std::pair<s16, s16>(0, 0);
    return ((source.pair == SER1_LEFT) ? m_ser1 : m_ser3)[size_t(source.unit)];
  };

  int const select =
      (m_rule.board.select < 0) ? 0 : (m_rule.board.select > 3 ? 3 : m_rule.board.select);
  std::pair<s16, s16> const cd_in = (select == 0) ? m_cd_input : converter;
  for (size_t unit = 0; unit < count; ++unit) {
    int const phys = physical(unit);
    if (halted(phys))
      continue;
    esp_replay &core = *m_cores[unit];
    // U32: SER0 of unit A and B is net A/D_1_2, SER0 of C and D is the mux output.
    std::pair<s16, s16> const ser0 =
        (phys < 2) ? converter : ((select == 3) ? std::pair<s16, s16>(0, 0) : cd_in);
    write_pair(core, SER2_LEFT,
               (unit < m_rule.ser2.size()) ? resolve(m_rule.ser2[unit])
                                           : std::pair<s16, s16>(0, 0));
    // esp_replay::frame() feeds SER0L/SER0R.
    core.frame(ser0.first, ser0.second);
    ser1[unit] = read_pair(core, SER1_LEFT);
    ser3[unit] = read_pair(core, SER_OUT_LEFT);
  }
  m_ser1 = ser1;
  m_ser3 = ser3;

  // U32/B: index 1 and 2 put AB on output jacks 1/2, index 0 and 3 leave them at
  // ground. The CD pair always reaches jacks 3/4 through U50's second output.
  samples const ab = pair_out(0);
  samples const cd = pair_out(1);
  m_cd_input = clamp_pair(ab);
  bool const ab_on_jacks = (select == 1) || (select == 2);
  m_out_left = clamp_sample((ab_on_jacks ? ab.first : 0) + cd.first);
  m_out_right = clamp_sample((ab_on_jacks ? ab.second : 0) + cd.second);
}

} // namespace dp4
