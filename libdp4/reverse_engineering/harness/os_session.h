// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// One OS session: the OS image on the board, a factory preset recalled onto the
// units its class occupies, and every ESP host write the OS made, kept per unit
// as a list a fresh core can replay. The OS is used only to compute those
// writes; the audio path is esp_replay's, never this board's cores.

#ifndef HARNESS_OS_SESSION_H
#define HARNESS_OS_SESSION_H

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "hd6303_board.h"

namespace dp4 {

// One host-window write as the OS issued it. The HALT pin decides whether a
// DADR transfer reaches the delay memory and whether $1F halts the core.
struct esp_host_write {
  u8 offset;
  u8 data;
  bool halt;
};

// The 34-byte value array the OS keeps per unit, pointed at by unit record
// +$1E..$1F: byte 0 is the algorithm number, bytes 1.. the knob values, Volume
// at 32 and Mix at 33.
constexpr int VM_VALUE_BYTES = 34;
constexpr int VM_ALGORITHM = 0;
constexpr int VM_VOLUME = 32;
constexpr int VM_MIX = 33;

constexpr offs_t VM_UNIT_RECORD = 0x510d;
constexpr offs_t VM_UNIT_STRIDE = 0x3c;
constexpr offs_t VM_UNIT_RECORD_FLAGS = 0x00;
constexpr offs_t VM_UNIT_ALGORITHM = 0x06;
constexpr offs_t VM_UNIT_DESCRIPTOR = 0x07;
constexpr offs_t VM_UNIT_PARAM_LIST = 0x09;
constexpr offs_t VM_UNIT_PARAM_COUNT = 0x0b;
constexpr offs_t VM_UNIT_VALUES = 0x1e;
constexpr offs_t VM_UNIT_WINDOW = 0x24;
constexpr offs_t VM_UNIT_INDEX = 0x21;
constexpr offs_t VM_UNIT_TAIL_VARIANT = 0x22;

// A recall that selects an algorithm instead of loading a factory preset. It
// drives unit A, the unit a one-unit preset's class occupies.
constexpr u8 RECALL_SELECT_ALGORITHM = 0xff;
// The one-unit ROM preset the selector path starts from when it has no reason to
// prefer another: preset 50 is the first of the ROM's one-unit presets.
constexpr u8 RECALL_BASE_PRESET = 50;
// Unit record flags: $08 is set while a load is in progress, $10 while the OS
// holds the unit's HALT pin.
constexpr u8 VM_FLAG_LOADING = 0x08;
constexpr u8 VM_FLAG_HALTED = 0x10;

inline offs_t vm_unit_record(int unit) { return VM_UNIT_RECORD + offs_t(unit) * VM_UNIT_STRIDE; }

// The byte offset of the parameter record's value inside the value array; the
// record's bytecode program starts eight bytes into it.
constexpr offs_t VM_PARAM_VALUE_OFFSET = 0x04;

// OS entry points. $8A48 is what the front panel calls; $C200/$C247/$C938 are
// the stages of $8878's unit task body and $89B7 is the per-unit loop of the
// task, which the scheduler here never dispatches on its own.
constexpr u16 OS_PRESET_RECALL = 0x8a48;
constexpr u16 OS_SEND_ALL_PARAMS = 0xcc08;
constexpr u16 OS_SEND_ONE_PARAM = 0xcbbd;
// The same load stages as separate calls, which is how the OS's own service
// screens load a unit: $C200 walks the descriptor's stream, $C247 installs the
// tail window named by unit record +$22, the descriptor's +0 handler sends every
// parameter and $C938 writes the descriptor's table block.
constexpr u16 OS_LOAD_STREAM = 0xc200;
constexpr u16 OS_LOAD_TAIL = 0xc247;
constexpr u16 OS_LOAD_TABLE = 0xc938;
// $8919 halts every unit with its preset staging suppressed: $507D holds, so
// $89F6 is skipped and both the unit records and the value arrays keep what they
// had. $8928 releases them again.
constexpr u16 OS_HALT_UNITS = 0x8919;
constexpr u16 OS_RELEASE_UNITS = 0x8928;
// The main loop's mixer step: $507A | $507B are the units it sweeps.
constexpr u16 OS_MIXER_SWEEP = 0x8948;
constexpr offs_t OS_DECLICK_MASK = 0x507a;
// $8CA1 installs an algorithm in a unit record: +6 algorithm, +7 descriptor.
constexpr u16 OS_SET_ALGORITHM = 0x8ca1;
// $B033 is what the front panel calls for one detent of the data entry knob.
constexpr u16 OS_EDIT_STEP = 0xb033;
// The single store that clears a HALT bit, which is the instant a load hands a
// unit back to its core.
constexpr u16 OS_RELEASE_HALT = 0x866e;

// Direct-page and RAM variables the recall and the knob path read.
constexpr offs_t OS_PRESET_NUMBER = 0x00ba;
constexpr offs_t OS_PRESET_CLASS = 0x00bb;
constexpr offs_t OS_PRESET_VARIANT = 0x00bc;
constexpr offs_t OS_UNIT_MASK = 0x5044;
constexpr offs_t OS_CURRENT_UNIT = 0x4ef9;
constexpr offs_t OS_RELOAD_PHASE = 0x5079;
constexpr offs_t OS_PARAM_VALUE_POINTER = 0x4f06;
constexpr offs_t OS_PARAM_RECORD_POINTER = 0x4f08;
// One encoder tick: $50A0 nonzero turns the value up, $50A1 is how many steps
// that tick moved (the OS's encoder ISR at $AE7E sets both).
constexpr offs_t OS_EDIT_DIRECTION = 0x50a0;
constexpr offs_t OS_EDIT_STEP_SIZE = 0x50a1;
// The unit whose edit the parameter code serves ($4EF9) and the pointer to its
// value array ($4EFA), which the display hook $A870 re-derives the value pointer
// from after every edit.
constexpr offs_t OS_VALUE_ARRAY_POINTER = 0x4efa;
// The 62 descriptor pointers, indexed by algorithm number.
constexpr offs_t OS_ALGORITHM_DESCRIPTOR = 0xcecb;
constexpr offs_t VM_DESCRIPTOR_LIST = 0x04;
constexpr offs_t VM_DESCRIPTOR_COUNT = 0x06;
constexpr offs_t OS_LATCH_MIRROR = 0x0092;
constexpr offs_t OS_BANK_MIRROR = 0x0094;

// A core's whole state, copied out of the OS board's own unit. MEMSIZ cannot be
// read back from the ES5510 (host register $F4 writes it and reads DIL), so it
// is only covered indirectly, by running both cores.
struct esp_state {
  std::array<u64, ESP_INSTRUCTION_SLOTS> instruction{};
  std::array<s32, ESP_GPR_SLOTS> gpr{};
  std::array<s32, 18> special{}; // host registers $EA..$FB
  std::vector<s16> dram;
};

esp_state capture_esp_state(esp_unit &unit);

// Where a load stopped waiting for the OS: the state of one unit's core at the
// instruction that clears its HALT bit, before any pass has run.
struct esp_release {
  bool captured = false;
  int unit = -1;
  s64 cycle = -1;
  u8 latch = 0;
  esp_state state;
  std::vector<esp_host_write> writes;
};

// MEMSIZ cannot be read back from the core: host register $f4 writes it and reads
// DIL. The loader's own GPR-latch writes are the only record of it.
int32_t memsiz_from_log(std::vector<esp_host_write> const &writes);

struct rom_images {
  std::vector<u8> os;
  std::vector<u8> ucode;
};

rom_images load_rom_images(std::string const &firmware_dir);

// One board, booted once. A recall replaces a unit's program the way the front
// panel does; everything after that is the OS's own parameter code.
class os_session {
public:
  os_session(std::span<const u8> os_rom, std::span<const u8> ucode_rom);

  board &bus() { return m_board; }
  const board &bus() const { return m_board; }

  // Runs until every default unit is loaded and running, and returns the E
  // cycles that took. False when the OS did not get there.
  bool boot(s64 *cycles = nullptr);

  // Stages ROM preset $BA, class $BB, variant $BC with $8A48, then runs the
  // unit task's own load stages for every unit the class occupies and releases
  // each one's HALT pin. capture_unit = -1 copies the class's first unit, and a
  // unit index copies that one, after its last load write and before its HALT
  // release.
  //
  // A preset number of RECALL_SELECT_ALGORITHM instead reads `klass` as the
  // algorithm: the OS has no one-unit preset for every algorithm, so the class's
  // first unit is recalled from the one-unit preset RECALL_BASE_PRESET and the
  // algorithm is then chosen through the OS's own selector (select_algorithm).
  bool recall(u8 preset, u8 klass, u8 variant = 0, int capture_unit = -1);

  // One unit loaded with another algorithm the way the front panel does it: the
  // OS's own selector edit sets the algorithm byte of the unit's value array
  // ($B033, the data entry knob), $8CA1 installs the algorithm and its descriptor
  // in the unit record, and the load stages above run with the unit held. The
  // value array keeps its knob bytes: the OS has no defaults table, so a freshly
  // selected algorithm inherits whatever the previous one left.
  bool select_algorithm(int unit, u8 algorithm);

  const esp_release &release() const { return m_release; }
  u8 unit_mask() const { return m_board.peek(OS_UNIT_MASK); }

  u8 unit_flags(int unit) const {
    return m_board.peek(vm_unit_record(unit) + VM_UNIT_RECORD_FLAGS);
  }
  int algorithm(int unit) const;
  offs_t window(int unit) const;
  offs_t values_pointer(int unit) const;
  std::array<u8, VM_VALUE_BYTES> values(int unit) const;

  // Every host write the OS made to one unit, from reset to the end of the
  // recall: the log esp_replay starts a fresh core from.
  const std::vector<esp_host_write> &writes(int unit) const { return m_load[unit]; }
  // The part of it this recall made, which is what the load itself wrote.
  const std::vector<esp_host_write> &load_writes(int unit) const { return m_recall[unit]; }
  // The live log, which keeps growing while the OS runs after the recall.
  std::vector<esp_host_write> host_writes(int unit) const { return collect(unit, 0); }

  // The chip's own HALT path (latch bit, then the $1F halt-enable write), so the
  // unit is frozen with no pass started and the OS's parameter code can stage
  // everything before the first pass: that is the recorder's "at rest". resume()
  // clears the bit again, which restarts the core at slot 0 without running an
  // instruction. Both keep the OS's own $92 mirror in step.
  void hold(int unit);
  void resume(int unit);

  // Runs the OS until it has made no host write to the unit for a quiet window,
  // which is how a parameter send's level ramp finishes (it slews GPR $7C by
  // $00C0 per sweep for ~90 ms, one sweep per ~1 ms, so the window has to be
  // wider than a sweep). Returns the E cycles it took, or -1 when it never went
  // quiet inside the budget.
  s64 settle(int unit, s64 quiet_cycles = (E_CLOCK_HZ * 25) / 1'000,
             s64 budget_cycles = (E_CLOCK_HZ * 600) / 1'000);
  // The same with one whole declick sweep as the quiet window: the ramp moves the
  // mixer gains in $00C0 steps over ~90 ms, so the default window can sample a gain
  // still on its way.
  s64 settle_ramps(int unit);

  // $8948, the main loop's own mixer sweep, until every unit's mixer words stop
  // moving: the OS climbs $00C0 a sweep toward a target and stops on a bypassed
  // unit's own limit, so the words a unit ends on are the ones the device keeps.
  // Nothing else in the main loop runs between sweeps.
  void sweep_mixers();

  // A booted session, so a fresh one costs a recall instead of a boot.
  board::snapshot save() {
    if (m_boot_epoch == 0u)
      m_boot_epoch = log_size();
    return m_board.save();
  }
  // A session that starts from a snapshot a previous one saved replays the bring-up
  // plus what this session wrote: the recalls made in between were undone by the
  // restore, so their host writes must not reach a fresh core.
  void restore(const board::snapshot &state);

  // Parameter records, in the order the unit's plist holds them.
  int parameter_count(int unit) const;
  offs_t parameter_record(int unit, int index) const;
  int parameter_value_offset(int unit, int index) const;
  offs_t parameter_for_offset(int unit, int value_offset) const;

  // The OS's own value byte(s). Nothing is sent to the ESP.
  void set_value(int unit, int offset, std::span<const u8> bytes);
  void set_value(int unit, int offset, u8 value) {
    set_value(unit, offset, std::span<const u8>(&value, 1));
  }
  void set_value(int unit, int offset, u16 value);

  // $CC08: sends every parameter of the unit, and returns the writes it made.
  std::vector<esp_host_write> apply_all(int unit);
  // $CBBD: sends the one parameter whose record covers this value byte.
  std::vector<esp_host_write> send_param(int unit, int value_offset);

private:
  std::vector<esp_host_write> collect(int unit, size_t from) const;
  bool units_loaded(size_t *count);
  bool recall_loaded(u8 mask, const std::array<int, ESP_COUNT> &ends_before);
  void restore_latch(u8 latch);
  size_t log_size() const { return m_board.esp_writes().size(); }

  board m_board;
  esp_release m_release;
  std::array<std::vector<esp_host_write>, ESP_COUNT> m_load;
  std::array<std::vector<esp_host_write>, ESP_COUNT> m_recall;
  std::array<size_t, ESP_COUNT> m_recall_from{};
  size_t m_boot_epoch = 0;
  size_t m_restore_from = 0;
};

} // namespace dp4

#endif // HARNESS_OS_SESSION_H
