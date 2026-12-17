// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// A fresh ES5510 core that starts where the OS's load left the real unit and
// then runs audio: one pass per frame, SER0L/SER0R in, SER3L/SER3R out. The OS
// board is never in this path.

#ifndef HARNESS_ESP_REPLAY_H
#define HARNESS_ESP_REPLAY_H

#pragma once

#include <cstdint>
#include <span>

#include "os_session.h"

namespace dp4 {

// Serial channels of the core's own ser_r()/ser_w(): 0/1 are SER0L/SER0R, 6/7
// SER3L/SER3R, the pair the DP/4 serial-I/O tail reads and writes.
constexpr int SER_IN_LEFT = 0;
constexpr int SER_IN_RIGHT = 1;
constexpr int SER_OUT_LEFT = 6;
constexpr int SER_OUT_RIGHT = 7;

class esp_replay {
public:
  esp_replay();

  // Replays a captured log into a virgin core and hands it its HALT release,
  // so the program starts at slot 0 exactly as the OS board's unit does.
  void load(std::span<const esp_host_write> writes);
  // Takes a device core's observable state - instruction memory, GPRs, host
  // registers, delay memory - and starts this core at slot 0 with it. The check
  // uses it to line a replay up with the OS board's unit; the recorder never does,
  // it starts from a virgin core.
  void adopt(esp_unit &source);

  // Later writes, applied between frames the way the OS makes them.
  void apply(std::span<const esp_host_write> writes);

  // Feeds the serial inputs and runs one pass, to the instruction after END.
  void frame(s16 in_left, s16 in_right);

  s16 left() { return m_unit.device().ser_r(SER_OUT_LEFT); }
  s16 right() { return m_unit.device().ser_r(SER_OUT_RIGHT); }

  int passes() const { return m_unit.ends(); }
  int period() const { return m_unit.period(); }
  bool executable() { return m_unit.executable(); }
  bool running() const { return !m_unit.halted(); }

  s32 gpr(int reg) { return m_unit.device().read_reg(u8(reg)); }
  esp_state state() { return capture_esp_state(m_unit); }
  es5510_device &device() { return m_unit.device(); }
  esp_unit &unit() { return m_unit; }

private:
  void release();

  esp_unit m_unit;
};

} // namespace dp4

#endif // HARNESS_ESP_REPLAY_H
