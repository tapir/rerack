/* DSP56001 core and Intellifex board checks. */
#include <stdint.h>
#include <stdio.h>

#include "ifx_dsp_board.h"

#include "dsp_core.h"
#include "dsp_cpu.h"

static unsigned failures;

static void expect_u32(const char *what, uint32_t got, uint32_t wanted) {
  if (got != wanted) {
    printf("  %s: got %06x, wanted %06x\n", what, (unsigned)got, (unsigned)wanted);
    ++failures;
  }
}

static uint32_t first_x(void) {
  uint32_t a = 0;
  for (a = 0; a < 0x100u; ++a) {
    if (dsp56k_read_memory(DSP_SPACE_X, a) != 0u) {
      break;
    }
  }
  return a;
}

/* The board has one external RAM: a word written through any space is read back
 * through the other two at the same address. */
static void check_aliasing(void) {
  dsp56k_write_memory(DSP_SPACE_P, 0x0F80u, 0x123456u);
  expect_u32("P:$0F80 read as X", dsp56k_read_memory(DSP_SPACE_X, 0x0F80u), 0x123456u);
  expect_u32("P:$0F80 read as Y", dsp56k_read_memory(DSP_SPACE_Y, 0x0F80u), 0x123456u);
  dsp56k_write_memory(DSP_SPACE_Y, 0x0F80u, 0x654321u);
  expect_u32("Y:$0F80 read as P", dsp56k_read_memory(DSP_SPACE_P, 0x0F80u), 0x654321u);
  dsp56k_write_memory(DSP_SPACE_X, 0x0200u, 0xFFFFFFu);
  expect_u32("X:$0200 read as Y", dsp56k_read_memory(DSP_SPACE_Y, 0x0200u), 0xFFFFFFu);
  dsp56k_write_memory(DSP_SPACE_P, 0x0F81u, 0xABCDEF7Eu);
  expect_u32("outside the 24-bit word", dsp56k_read_memory(DSP_SPACE_P, 0x0F81u), 0xCDEF7Eu);
}

/* The 512 internal X words and 256 internal Y words are separate memories, and
 * separate from program memory. */
static void check_internal(void) {
  dsp56k_write_memory(DSP_SPACE_X, 0x0010u, 0x111111u);
  expect_u32("X internal held", dsp56k_read_memory(DSP_SPACE_X, 0x0010u), 0x111111u);
  expect_u32("X internal leaked into Y", dsp56k_read_memory(DSP_SPACE_Y, 0x0010u), 0u);
  expect_u32("X internal leaked into P", dsp56k_read_memory(DSP_SPACE_P, 0x0010u), 0u);
  dsp56k_write_memory(DSP_SPACE_Y, 0x0010u, 0x222222u);
  expect_u32("Y internal held", dsp56k_read_memory(DSP_SPACE_Y, 0x0010u), 0x222222u);

  dsp56k_write_memory(DSP_SPACE_P, 0x01FFu, 0x333333u);
  expect_u32("P internal held", dsp56k_read_memory(DSP_SPACE_P, 0x01FFu), 0x333333u);
  expect_u32("P internal leaked into X", dsp56k_read_memory(DSP_SPACE_X, 0x01FFu), 0u);
  dsp56k_write_memory(DSP_SPACE_P, 0x0200u, 0x444444u);
  expect_u32("P external held", dsp56k_read_memory(DSP_SPACE_P, 0x0200u), 0x444444u);
}

/* X:$0100..$01FF is the on-chip data ROM only while OMR.DE is set; the firmware
 * never sets it, so there the addresses fall through to external RAM. */
static void check_data_rom(void) {
  uint32_t saved = dsp_core.registers[DSP_REG_OMR];

  dsp_core.registers[DSP_REG_OMR] = 0u;
  dsp56k_write_memory(DSP_SPACE_X, 0x0123u, 0x555555u);
  expect_u32("X:$0123 with DE clear", dsp56k_read_memory(DSP_SPACE_X, 0x0123u), 0x555555u);

  dsp_core.rom[DSP_SPACE_X][0x0123u] = 0x666666u;
  dsp_core.registers[DSP_REG_OMR] = 1u << DSP_OMR_DE;
  expect_u32("X:$0123 with DE set", dsp56k_read_memory(DSP_SPACE_X, 0x0123u), 0x666666u);
  dsp56k_write_memory(DSP_SPACE_X, 0x0123u, 0x777777u);
  expect_u32("X:$0123 write with DE set", dsp56k_read_memory(DSP_SPACE_X, 0x0123u), 0x666666u);

  dsp_core.registers[DSP_REG_OMR] = saved;
}

/* The peripheral arrays sit at the top of X and Y space, so neither is aliased
 * there; program space has no peripherals and keeps its external words. */
static void check_peripherals(void) {
  dsp56k_write_memory(DSP_SPACE_X, 0xFFF0u, 0x123456u);
  expect_u32("X:$FFF0 peripheral", dsp56k_read_memory(DSP_SPACE_X, 0xFFF0u), 0x123456u);
  expect_u32("X:$FFF0 across spaces", dsp56k_read_memory(DSP_SPACE_P, 0xFFF0u), 0u);
  dsp56k_write_memory(DSP_SPACE_Y, 0xFFC0u, 0x234567u);
  expect_u32("Y:$FFC0 peripheral", dsp56k_read_memory(DSP_SPACE_Y, 0xFFC0u), 0x234567u);
  expect_u32("Y:$FFC0 across spaces", dsp56k_read_memory(DSP_SPACE_P, 0xFFC0u), 0u);
  dsp56k_write_memory(DSP_SPACE_P, 0xFFC0u, 0xABCDEFu);
  expect_u32("P:$FFC0 external RAM", dsp56k_read_memory(DSP_SPACE_P, 0xFFC0u), 0xABCDEFu);
}

static void execute(uint32_t opcode) {
  dsp56k_write_memory(DSP_SPACE_P, dsp_core.pc, opcode);
  dsp56k_execute_instruction();
}

static void check_alu(ifx_dsp_board *board) {
  ifx_dsp_board_reset(board);
  dsp_core.running = 1;
  dsp_core.registers[DSP_REG_A2] = 0x80u;
  execute(0x214D00u);
  expect_u32("MOVE A2,B1", dsp_core.registers[DSP_REG_B1], 0xFFFF80u);
  dsp_core.registers[DSP_REG_B2] = 0x7Fu;
  execute(0x216C00u);
  expect_u32("MOVE B2,A1", dsp_core.registers[DSP_REG_A1], 0x7Fu);

  dsp_core.registers[DSP_REG_A2] = 0xFFu;
  dsp_core.registers[DSP_REG_B2] = 0u;
  execute(0x200012u);
  expect_u32("ADDL B,A no carry", dsp_core.registers[DSP_REG_SR] & 1u, 0u);
  dsp_core.registers[DSP_REG_B2] = 0xFFu;
  dsp_core.registers[DSP_REG_A2] = 2u;
  execute(0x20001Au);
  expect_u32("ADDL A,B carry", dsp_core.registers[DSP_REG_SR] & 1u, 1u);

  dsp_core.registers[DSP_REG_A2] = 0xFFu;
  dsp_core.registers[DSP_REG_B2] = 0u;
  execute(0x200016u);
  expect_u32("SUBL B,A no borrow", dsp_core.registers[DSP_REG_SR] & 1u, 0u);

  const uint32_t overflow = (1u << DSP_SR_V) | (1u << DSP_SR_L);
  const uint32_t ops[] = {0x200011u, 0x200083u};
  for (unsigned i = 0; i < sizeof ops / sizeof ops[0]; ++i) {
    dsp_core.registers[DSP_REG_SR] = 0x0301u;
    dsp_core.registers[DSP_REG_A2] = 0x7Fu;
    dsp_core.registers[DSP_REG_A1] = 0xFFFFFFu;
    dsp_core.registers[DSP_REG_A0] = 0x800000u;
    execute(ops[i]);
    expect_u32("RND/MACR overflow and carry", dsp_core.registers[DSP_REG_SR] & (overflow | 1u),
               overflow | 1u);
    execute(ops[i]);
    expect_u32("RND/MACR sticky limit", dsp_core.registers[DSP_REG_SR] & overflow, 1u << DSP_SR_L);
  }
}

static void check_clock(ifx_dsp_board *board) {
  ifx_dsp_board_clear_memory(board);
  dsp_core.running = 1;
  ifx_dsp_board_run(board, 2u);
  expect_u32("first NOP after power-up", dsp_core.pc, 1u);

  ifx_dsp_board_reset(board);
  dsp_core.running = 1;
  for (unsigned i = 0; i < 32u; ++i) {
    ifx_dsp_board_frame(board, 0u, NULL, NULL);
  }
  /* NOP takes two clocks, while one SSI half-frame takes an odd number. */
  expect_u32("NOPs per block", dsp_core.pc, 32u * IFX_DSP_BOARD_FRAME_CYCLES / 2u);
}

int main(void) {
  ifx_dsp_board *board = ifx_dsp_board_create();
  if (board == NULL) {
    return 1;
  }
  expect_u32("reset interrupt mask", dsp_core.registers[DSP_REG_SR], 0x300u);
  if (first_x() != 0x100u) {
    printf("  internal X memory does not start empty\n");
    ++failures;
  }

  check_aliasing();
  check_internal();
  check_data_rom();
  check_peripherals();

  check_clock(board);
  check_alu(board);
  ifx_dsp_board_destroy(board);
  printf("dsp core: %s\n", failures == 0u ? "ok" : "FAILED");
  return failures == 0u ? 0 : 1;
}
