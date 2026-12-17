/* Records the harness's TMS32010 core on generated edge and random operands
 * into one fixture section. The core is MAME's tms320c1x, unchanged; the
 * program around each case only sets up and reads back the registers. */
#include "emu.h"
#include "tms320c1x.h"

extern "C" {
#include "h35k_fixture.h"
}
#include "h35k_tms32010.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

enum {
  D_ACC_HI = 0x00,
  D_ACC_LO = 0x01,
  D_T = 0x02,
  D_WORD = 0x03,
  D_PT = 0x04,
  D_PM = 0x05,
  D_AR = 0x06,
  D_PRE_HI = 0x07,
  D_PRE_LO = 0x08,
  D_STATUS = 0x09,
  D_STATUS_IN = 0x12,
  D_STATUS_OUT = 0x13,
  D_OUT_ACC_HI = 0x10,
  D_OUT_ACC_LO = 0x11,
  D_OUT_P_HI = 0x12,
  D_OUT_P_LO = 0x13,
  D_OUT_T_HI = 0x14,
  D_OUT_T_LO = 0x15,
  TEST_ADDR = 13,
};

class TestDsp : public tms320c10_device {
public:
  TestDsp() : tms320c10_device(config(), "dsp", nullptr, 0) {}

private:
  static machine_config &config() {
    static machine_config cfg;
    return cfg;
  }

public:
  uint16_t read16(int space, uint16_t addr) override {
    const int sp = space & 0x0FFF;
    if (sp == AS_DATA) {
      return data[addr & 0xFF];
    }
    if (sp == AS_IO) {
      return 0;
    }
    return prog[addr & 0x0FFF];
  }

  void write16(int space, uint16_t addr, uint16_t value) override {
    const int sp = space & 0x0FFF;
    if (sp == AS_DATA) {
      data[addr & 0xFF] = value;
    } else {
      prog[addr & 0x0FFF] = value;
    }
  }

  uint16_t prog[4096] = {};
  uint16_t data[256] = {};
};

int32_t bits32(uint16_t high, uint16_t low) {
  const uint32_t bits = ((uint32_t)high << 16) | (uint32_t)low;
  return bits < 0x80000000u ? (int32_t)bits : -(int32_t)(0xFFFFFFFFu - bits) - 1;
}

class Recorder {
public:
  explicit Recorder(const char *path) {
    dsp_.start();
    if (h35k_fixture_writer_open(&writer_, path) != 0) {
      std::fprintf(stderr, "cannot open %s\n", path);
      ok_ = false;
    }
  }

  ~Recorder() {
    if (ok_) {
      if (h35k_fixture_writer_close(&writer_) != 0) {
        std::fprintf(stderr, "cannot write fixture\n");
        ok_ = false;
      }
    } else {
      h35k_fixture_writer_abort(&writer_);
    }
  }

  bool ok() const { return ok_; }

  void add(int instruction, int ovm, int shift, int32_t acc, int16_t t, int16_t word, int16_t p_t,
           int16_t p_m) {
    add_case(instruction, ovm, shift, acc, t, word, p_t, p_m, 0);
    add_case(instruction, ovm, shift, acc, t, word, p_t, p_m, 1);
  }

  void add_case(int instruction, int ovm, int shift, int32_t acc, int16_t t, int16_t word,
                int16_t p_t, int16_t p_m, int ov_in) {
    h35k_tms_record r;
    std::memset(&r, 0, sizeof r);
    r.instruction = (uint16_t)instruction;
    r.ovm = (uint8_t)ovm;
    r.shift = (uint8_t)shift;
    r.acc_in = acc;
    r.t_in = t;
    r.word = word;

    std::fill(std::begin(dsp_.prog), std::end(dsp_.prog), (uint16_t)0);
    std::fill(std::begin(dsp_.data), std::end(dsp_.data), (uint16_t)0);
    dsp_.data[D_ACC_HI] = (uint16_t)((uint32_t)acc >> 16);
    dsp_.data[D_ACC_LO] = (uint16_t)acc;
    dsp_.data[D_T] = (uint16_t)t;
    dsp_.data[D_WORD] = (uint16_t)word;
    dsp_.data[D_PT] = (uint16_t)p_t;
    dsp_.data[D_PM] = (uint16_t)p_m;
    dsp_.data[D_STATUS] =
        (uint16_t)(0x1EFEu | (ov_in != 0 ? 0x8000u : 0u) | (ovm != 0 ? 0x4000u : 0u));

    dsp_.prog[0] = (uint16_t)(0x7B00u | D_STATUS);
    dsp_.prog[1] = (uint16_t)(0x6500u | D_ACC_HI);
    dsp_.prog[2] = (uint16_t)(0x6100u | D_ACC_LO);
    dsp_.prog[3] = (uint16_t)(0x6A00u | D_PT);
    dsp_.prog[4] = (uint16_t)(0x6D00u | D_PM);
    dsp_.prog[5] = (uint16_t)(0x6A00u | D_T);
    dsp_.prog[6] = (uint16_t)(0x3800u | D_AR);
    dsp_.prog[7] = 0x7F8Eu;
    dsp_.prog[8] = (uint16_t)(0x5800u | D_PRE_HI);
    dsp_.prog[9] = (uint16_t)(0x5000u | D_PRE_LO);
    dsp_.prog[10] = (uint16_t)(0x6500u | D_ACC_HI);
    dsp_.prog[11] = (uint16_t)(0x6100u | D_ACC_LO);

    dsp_.prog[TEST_ADDR - 1] = (uint16_t)(0x7C00u | D_STATUS_IN);
    int readback = TEST_ADDR + 1;
    int data_addr = D_WORD;
    dsp_.prog[TEST_ADDR] = test_opcode(instruction, shift);
    if (instruction == H35K_TMS_LTD) {
      data_addr = D_WORD + 1;
    }

    dsp_.prog[readback + 0] = (uint16_t)(0x7C00u | D_STATUS_OUT);
    dsp_.prog[readback + 1] = (uint16_t)(0x5800u | D_OUT_ACC_HI);
    dsp_.prog[readback + 2] = (uint16_t)(0x5000u | D_OUT_ACC_LO);
    dsp_.prog[readback + 3] = 0x7F8Eu;
    dsp_.prog[readback + 4] = (uint16_t)(0x5800u | D_OUT_P_HI);
    dsp_.prog[readback + 5] = (uint16_t)(0x5000u | D_OUT_P_LO);
    dsp_.prog[readback + 6] = 0x8001u;
    dsp_.prog[readback + 7] = 0x7F8Eu;
    dsp_.prog[readback + 8] = (uint16_t)(0x5800u | D_OUT_T_HI);
    dsp_.prog[readback + 9] = (uint16_t)(0x5000u | D_OUT_T_LO);

    dsp_.reset();
    for (int i = 0; i < TEST_ADDR; i++) {
      dsp_.run_instruction(1);
    }
    dsp_.run_instruction(1);
    uint16_t flags = 0;
    for (int i = 0; i < 10; i++) {
      dsp_.run_instruction(1);
    }

    r.p_in = bits32(dsp_.data[D_PRE_HI], dsp_.data[D_PRE_LO]);
    r.acc_out = bits32(dsp_.data[D_OUT_ACC_HI], dsp_.data[D_OUT_ACC_LO]);
    r.p_out = bits32(dsp_.data[D_OUT_P_HI], dsp_.data[D_OUT_P_LO]);
    r.t_out = (int16_t)dsp_.data[D_OUT_T_LO];
    r.data_out = dsp_.data[data_addr];
    if ((dsp_.data[0x80u | D_STATUS_IN] & 0x8000u) != 0u) {
      flags |= H35K_TMS_FLAG_OV_IN;
    }
    if ((dsp_.data[0x80u | D_STATUS_OUT] & 0x8000u) != 0u) {
      flags |= H35K_TMS_FLAG_OV_OUT;
    }
    r.flags = flags;

    unsigned char bytes[H35K_TMS_RECORD_SIZE];
    h35k_tms_encode(bytes, &r);
    if (ok_ && h35k_fixture_writer_add(&writer_, H35K_FIX_TMS, H35K_TMS_RECORD_SIZE, bytes) != 0) {
      std::fprintf(stderr, "cannot add a record\n");
      ok_ = false;
    }
    if (instruction > 0 && instruction < H35K_TMS_COUNT) {
      counts_[instruction]++;
    }
  }

  unsigned count(int instruction) const { return counts_[instruction]; }

private:
  static uint16_t test_opcode(int instruction, int shift) {
    switch (instruction) {
    case H35K_TMS_LAC:
      return (uint16_t)(0x2000u | ((unsigned)shift << 8) | D_WORD);
    case H35K_TMS_ADD:
      return (uint16_t)(((unsigned)shift << 8) | D_WORD);
    case H35K_TMS_SUB:
      return (uint16_t)(0x1000u | ((unsigned)shift << 8) | D_WORD);
    case H35K_TMS_ADDH:
      return (uint16_t)(0x6000u | D_WORD);
    case H35K_TMS_ADDS:
      return (uint16_t)(0x6100u | D_WORD);
    case H35K_TMS_SUBH:
      return (uint16_t)(0x6200u | D_WORD);
    case H35K_TMS_SUBS:
      return (uint16_t)(0x6300u | D_WORD);
    case H35K_TMS_SUBC:
      return (uint16_t)(0x6400u | D_WORD);
    case H35K_TMS_ZALH:
      return (uint16_t)(0x6500u | D_WORD);
    case H35K_TMS_SACH:
      return (uint16_t)((0x58u | (unsigned)shift) << 8 | D_WORD);
    case H35K_TMS_SACL:
      return (uint16_t)(0x5000u | D_WORD);
    case H35K_TMS_MPY:
      return (uint16_t)(0x6D00u | D_WORD);
    case H35K_TMS_APAC:
      return 0x7F8Fu;
    case H35K_TMS_SPAC:
      return 0x7F90u;
    case H35K_TMS_LTA:
      return (uint16_t)(0x6C00u | D_WORD);
    case H35K_TMS_LTD:
      return (uint16_t)(0x6B00u | D_WORD);
    case H35K_TMS_ABS:
      return 0x7F88u;
    default:
      return 0x7F80u;
    }
  }

  TestDsp dsp_;
  h35k_fixture_writer writer_;
  bool ok_ = true;
  unsigned counts_[H35K_TMS_COUNT] = {};
};

const int32_t k_acc_edges[] = {0,
                               1,
                               -1,
                               0x7FFFFFFF,
                               (int32_t)0x80000000,
                               0x7FFFFFFE,
                               (int32_t)0x80000001,
                               0x00010000,
                               (int32_t)0xFFFF0000,
                               0x12345678};
const int16_t k_word_edges[] = {
    0, 1, -1, 0x7FFF, (int16_t)0x8000, 0x00FF, (int16_t)0xFF00, 0x4000, (int16_t)0xC000, 0x0002};
struct Ppair {
  int16_t t;
  int16_t m;
};
const Ppair k_p_pairs[] = {{0, 0},
                           {1, 1},
                           {-1, 1},
                           {0x7FFF, 0x7FFF},
                           {(int16_t)0x8000, 0x7FFF},
                           {0x7FFF, (int16_t)0x8000},
                           {(int16_t)0x8000, (int16_t)0x8000},
                           {0x1234, 0x5678},
                           {(int16_t)0xFFFF, 0x4000},
                           {0x4000, (int16_t)0xC000}};

} // namespace

int main(int argc, char **argv) {
  const char *path = argc > 1 ? argv[1] : "tms32010.bin";
  Recorder recorder(path);
  uint32_t rng = 0x12345678u;
  const auto next = [&rng]() {
    rng = rng * 1664525u + 1013904223u;
    return rng;
  };
  const auto rnd16 = [&next]() { return (int16_t)next(); };
  const auto rnd32 = [&next]() {
    const uint32_t a = next();
    const uint32_t b = next();
    return (int32_t)((a << 16) ^ (b >> 16));
  };

  for (int shift = 0; shift < 16; shift++) {
    for (const int16_t word : k_word_edges) {
      recorder.add(H35K_TMS_LAC, 0, shift, 0, 0, word, 0, 0);
    }
    for (int i = 0; i < 16; i++) {
      recorder.add(H35K_TMS_LAC, 0, shift, 0, 0, rnd16(), 0, 0);
    }
  }

  for (int ovm = 0; ovm < 2; ovm++) {
    for (int shift = 0; shift < 16; shift++) {
      for (const int32_t acc : k_acc_edges) {
        for (const int16_t word : k_word_edges) {
          recorder.add(H35K_TMS_ADD, ovm, shift, acc, 0, word, 0, 0);
          recorder.add(H35K_TMS_SUB, ovm, shift, acc, 0, word, 0, 0);
        }
      }
      for (int i = 0; i < 32; i++) {
        recorder.add(H35K_TMS_ADD, ovm, shift, rnd32(), 0, rnd16(), 0, 0);
        recorder.add(H35K_TMS_SUB, ovm, shift, rnd32(), 0, rnd16(), 0, 0);
      }
    }
  }

  for (int ovm = 0; ovm < 2; ovm++) {
    for (const int32_t acc : k_acc_edges) {
      for (const int16_t word : k_word_edges) {
        recorder.add(H35K_TMS_ADDS, ovm, 0, acc, 0, word, 0, 0);
        recorder.add(H35K_TMS_SUBS, ovm, 0, acc, 0, word, 0, 0);
        recorder.add(H35K_TMS_ADDH, ovm, 0, acc, 0, word, 0, 0);
        recorder.add(H35K_TMS_SUBH, ovm, 0, acc, 0, word, 0, 0);
      }
    }
    for (int i = 0; i < 128; i++) {
      const int32_t acc = rnd32();
      const int16_t word = rnd16();
      recorder.add(H35K_TMS_ADDS, ovm, 0, acc, 0, word, 0, 0);
      recorder.add(H35K_TMS_SUBS, ovm, 0, acc, 0, word, 0, 0);
      recorder.add(H35K_TMS_ADDH, ovm, 0, acc, 0, word, 0, 0);
      recorder.add(H35K_TMS_SUBH, ovm, 0, acc, 0, word, 0, 0);
    }
  }

  for (const int shift : {0, 1, 4}) {
    for (const int32_t acc : k_acc_edges) {
      recorder.add(H35K_TMS_SACH, 0, shift, acc, 0, 0, 0, 0);
    }
    for (int i = 0; i < 128; i++) {
      recorder.add(H35K_TMS_SACH, 0, shift, rnd32(), 0, 0, 0, 0);
    }
  }
  for (const int32_t acc : k_acc_edges) {
    recorder.add(H35K_TMS_SACL, 0, 0, acc, 0, 0, 0, 0);
  }
  for (int i = 0; i < 256; i++) {
    recorder.add(H35K_TMS_SACL, 0, 0, rnd32(), 0, 0, 0, 0);
  }

  for (const int16_t t : k_word_edges) {
    for (const int16_t word : k_word_edges) {
      recorder.add(H35K_TMS_MPY, 0, 0, 0, t, word, 0, 0);
    }
  }
  for (int i = 0; i < 2048; i++) {
    recorder.add(H35K_TMS_MPY, 0, 0, 0, rnd16(), rnd16(), 0, 0);
  }

  for (int ovm = 0; ovm < 2; ovm++) {
    for (const int32_t acc : k_acc_edges) {
      for (const Ppair &p : k_p_pairs) {
        recorder.add(H35K_TMS_APAC, ovm, 0, acc, 0, 0, p.t, p.m);
        recorder.add(H35K_TMS_SPAC, ovm, 0, acc, 0, 0, p.t, p.m);
      }
    }
    for (int i = 0; i < 256; i++) {
      const int32_t acc = rnd32();
      const Ppair p = {rnd16(), rnd16()};
      recorder.add(H35K_TMS_APAC, ovm, 0, acc, 0, 0, p.t, p.m);
      recorder.add(H35K_TMS_SPAC, ovm, 0, acc, 0, 0, p.t, p.m);
    }
  }

  for (int ovm = 0; ovm < 2; ovm++) {
    for (const int32_t acc : k_acc_edges) {
      for (const int16_t word : k_word_edges) {
        for (unsigned p = 0; p < 4; p++) {
          const Ppair &pair = k_p_pairs[p];
          recorder.add(H35K_TMS_LTA, ovm, 0, acc, 0, word, pair.t, pair.m);
          recorder.add(H35K_TMS_LTD, ovm, 0, acc, 0, word, pair.t, pair.m);
        }
      }
    }
    for (int i = 0; i < 256; i++) {
      const int32_t acc = rnd32();
      const int16_t word = rnd16();
      const Ppair p = {rnd16(), rnd16()};
      recorder.add(H35K_TMS_LTA, ovm, 0, acc, 0, word, p.t, p.m);
      recorder.add(H35K_TMS_LTD, ovm, 0, acc, 0, word, p.t, p.m);
    }
  }

  for (const int16_t word : k_word_edges) {
    recorder.add(H35K_TMS_ZALH, 0, 0, 0, 0, word, 0, 0);
  }
  for (int i = 0; i < 256; i++) {
    recorder.add(H35K_TMS_ZALH, 0, 0, rnd32(), 0, rnd16(), 0, 0);
  }

  for (int ovm = 0; ovm < 2; ovm++) {
    for (const int32_t acc : k_acc_edges) {
      for (const int16_t word : k_word_edges) {
        recorder.add(H35K_TMS_SUBC, ovm, 0, acc, 0, word, 0, 0);
      }
    }
  }
  for (int i = 0; i < 512; i++) {
    recorder.add(H35K_TMS_SUBC, 0, 0, rnd32(), 0, rnd16(), 0, 0);
  }

  for (int ovm = 0; ovm < 2; ovm++) {
    for (const int32_t acc : k_acc_edges) {
      recorder.add(H35K_TMS_ABS, ovm, 0, acc, 0, 0, 0, 0);
    }
    for (int i = 0; i < 256; i++) {
      recorder.add(H35K_TMS_ABS, ovm, 0, rnd32(), 0, 0, 0, 0);
    }
  }

  if (!recorder.ok()) {
    return 1;
  }

  unsigned total = 0;
  static const char *const names[] = {"?",    "LAC",  "ADD",  "SUB",  "ADDS", "SUBS",
                                      "ADDH", "SUBH", "SACH", "SACL", "MPY",  "APAC",
                                      "SPAC", "LTA",  "LTD",  "ZALH", "SUBC", "ABS"};
  for (int i = 1; i < H35K_TMS_COUNT; i++) {
    std::printf("%-5s %u\n", names[i], recorder.count(i));
    total += recorder.count(i);
  }
  std::printf("total %u cases, %u bytes\n", total, total * H35K_TMS_RECORD_SIZE);
  return 0;
}
