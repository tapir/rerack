/* C API for the H3500 cycle-level co-simulation. */
#ifndef H35K_COSIM_H
#define H35K_COSIM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct h35k_cosim h35k_cosim;

/* Front-panel keys, named from the 6x4 matrix code at $8F51 and the manuals. */
typedef enum h35k_cosim_key {
  H35K_KEY_0 = 0,
  H35K_KEY_1,
  H35K_KEY_2,
  H35K_KEY_3,
  H35K_KEY_4,
  H35K_KEY_5,
  H35K_KEY_6,
  H35K_KEY_7,
  H35K_KEY_8,
  H35K_KEY_9,
  H35K_KEY_DECIMAL,
  H35K_KEY_MINUS,
  H35K_KEY_ENTER,
  H35K_KEY_CLEAR,
  H35K_KEY_UP,
  H35K_KEY_DOWN,
  H35K_KEY_PROGRAM,
  H35K_KEY_FUNCTION,
  H35K_KEY_PARAMETER,
  H35K_KEY_LEVELS,
  H35K_KEY_SOFT1,
  H35K_KEY_SOFT2,
  H35K_KEY_SOFT3,
  H35K_KEY_SOFT4,
  H35K_KEY_COUNT
} h35k_cosim_key_id;

typedef struct h35k_cosim_config {
  const char *rom_dir; /* holds the ROMs and the decoded boot PROMs */
  const char *nvram_path; /* optional 8 KiB image; blank NVRAM (all 0xFF) when NULL */
  const char *nvram_save_path; /* optional image written on destroy */
  int socket_map[4]; /* 0=ROM2, 1=ROM3, 2=ROM4, -1=empty */
  int bio_phase;
  int bio_width;
  /* Timekeeper period: 0 disables it in real time or selects the legacy 44-frame
   * cadence once an instant host reaches its main loop. */
  int nmi_period_samples;
  int da_left_is_pa5;
  int instant_host; /* 1: the 6809 runs between frames only; 0: real time */
  int instant_host_frame_io; /* 0 preserves the legacy fixture scheduler in instant mode. */
  /* With blank NVRAM, the program the unit was switched off on: a first boot
   * loads it so the OS saves it, then the unit restarts and powers up on it.
   * 0 keeps the blank NVRAM, on which the boot load fails and leaves FIRQ masked. */
  int boot_program;
  /* 64 K-word pages: 16 or 64 adds modeled sample RAM (1 M or 4 M words).
   * Other values use the base board alone. A page write with GD12 set selects
   * the base bank; otherwise the low bits select a card page. Read increments
   * carry across pages within the selected bank. */
  int delay_pages;
} h35k_cosim_config;

/* Every field may be zero/NULL for the defaults. */
void h35k_cosim_config_default(h35k_cosim_config *config);

h35k_cosim *h35k_cosim_create(const h35k_cosim_config *config);
void h35k_cosim_destroy(h35k_cosim *cosim);

int h35k_cosim_reset(h35k_cosim *cosim);
int h35k_cosim_run(h35k_cosim *cosim, const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                   int16_t *out_r, size_t frames);
int h35k_cosim_write_access_trace(h35k_cosim *cosim, const char *path, int samples);
int h35k_cosim_rate_mode(const h35k_cosim *cosim);
/* The divide word synthesizer 0 (left) or 1 (right) holds. */
int h35k_cosim_synth_word(const h35k_cosim *cosim, int synth);
/* How many times the host has reset the PEL FIRQ flip-flop. */
uint64_t h35k_cosim_firq_resets(const h35k_cosim *cosim);
/* The host's DSP mailbox writes: frame = the sample at whose start the write
 * reached the mailbox, mailbox 0..2 = mailboxes 1..3. */
size_t h35k_cosim_host_mailbox_count(const h35k_cosim *cosim);
/* Mailbox 1..3's current word (index 0..2). */
int h35k_cosim_mailbox(const h35k_cosim *cosim, int index);
int h35k_cosim_host_mailbox(const h35k_cosim *cosim, size_t index, int64_t *frame, int *mailbox,
                            uint16_t *value);
void h35k_cosim_clear_da_events(h35k_cosim *cosim);
size_t h35k_cosim_da_event_count(const h35k_cosim *cosim);
/* One D/A write: absolute time in eighths of a DSP tick, channel (0 left, 1 right), word. */
int h35k_cosim_da_event(const h35k_cosim *cosim, size_t index, int64_t *tick_eighths, int *channel,
                        int16_t *word);
/* Conversions of the synthesizer-clocked D/As (rate modes 1 and 2): the edge's
 * absolute time in eighths of a DSP tick, channel, and the word the D/A's input
 * latch held. Every edge up to the end of the last frame run is logged. */
void h35k_cosim_clear_conversions(h35k_cosim *cosim);
/* Every DSP port access, oldest first, up to 200,000 until cleared: the access
 * tick (sample * 104 + cycle), the DSP 1..3, its PC, the port, 1 for IN, and
 * the word read or written, and the delay address before and after the access. */
size_t h35k_cosim_bus_access_count(const h35k_cosim *cosim);
int h35k_cosim_bus_access(const h35k_cosim *cosim, size_t i, int64_t *tick, int *dsp,
                         uint16_t *pc, int *port, int *read, uint16_t *value,
                         uint16_t *delay_before, uint16_t *delay_after);
void h35k_cosim_clear_bus_accesses(h35k_cosim *cosim);
size_t h35k_cosim_conversion_count(const h35k_cosim *cosim);
int h35k_cosim_conversion(const h35k_cosim *cosim, size_t index, int64_t *tick_eighths,
                          int *channel, int16_t *word);
int h35k_cosim_boot(h35k_cosim *cosim, int max_samples);

/* MDAC chip selects, named after the service manual's fader bus cells. */
enum {
  H35K_MDAC_L_INPUT = 0,
  H35K_MDAC_R_INPUT,
  H35K_MDAC_L_OUTPUT,
  H35K_MDAC_R_OUTPUT,
  H35K_MDAC_L_FEEDBACK,
  H35K_MDAC_R_FEEDBACK,
  H35K_MDAC_MIX_A,
  H35K_MDAC_MIX_B
};

/* Inspection only; never changes firmware state. */
uint16_t h35k_cosim_dsp_data(const h35k_cosim *cosim, int dsp, int addr);
void h35k_cosim_set_dsp_data(h35k_cosim *cosim, int dsp, int addr, uint16_t value);
void h35k_cosim_set_dsp_program(h35k_cosim *cosim, int dsp, int addr, uint16_t value);
void h35k_cosim_set_dsp_pc(h35k_cosim *cosim, int dsp, uint16_t pc);
void h35k_cosim_set_delay_word(h35k_cosim *cosim, int addr, uint16_t value);
void h35k_cosim_copy_delay(h35k_cosim *dst, const h35k_cosim *src);
void h35k_cosim_set_mailbox(h35k_cosim *cosim, int index, uint16_t value);
void h35k_cosim_set_atomic_host(h35k_cosim *cosim, int enable);
/* Recorder: start synthesizer phase and the held words at clean rest. */
void h35k_cosim_reset_da_phase(h35k_cosim *cosim);
int h35k_cosim_patch_rom_byte(h35k_cosim *cosim, int rom, size_t offset, uint8_t expected,
                             uint8_t value);
void h35k_cosim_set_lfsr(h35k_cosim *cosim, uint8_t b0, uint8_t b1, uint8_t b2);
void h35k_cosim_set_dsp_freeze(h35k_cosim *cosim, unsigned mask);
uint16_t h35k_cosim_host_ram(const h35k_cosim *cosim, uint16_t addr);
/* Instant-host mode: logs "bank pc" for every 6809 instruction run between frames; NULL stops. */
void h35k_cosim_host_trace(h35k_cosim *cosim, const char *path);
/* A delay word at an absolute address, `page << 16 | low`: 0..0xFFFF on the base
 * board, up to the memory's words; anything else reads 0. */
uint16_t h35k_cosim_delay_word(const h35k_cosim *cosim, int addr);
/* The delay memory's address register: its low 16 bits, the word count in 64 K
 * pages, and the page bits above the low 16 the counter holds now. */
uint16_t h35k_cosim_delay_address(const h35k_cosim *cosim);
int h35k_cosim_delay_pages(const h35k_cosim *cosim);
int h35k_cosim_delay_page(const h35k_cosim *cosim);
/* A page word's bit 12 selects the base board's own 64 K bank instead of the
 * card's pages: 1 when that bank is selected now, and a word of it at a low
 * address. Without a card it is the only memory the board has. */
int h35k_cosim_delay_small(const h35k_cosim *cosim);
uint16_t h35k_cosim_delay_small_word(const h35k_cosim *cosim, int low);
/* The memory's total words: the card's pages and, with a card, the base bank. */
int h35k_cosim_delay_words(const h35k_cosim *cosim);
/* Synthesizer `synth`'s next edge, in eighths of a DSP cycle since power-up;
 * and by D/A port (0 = OUT 5, 1 = OUT 6) the data-needed flag, the input latch
 * and the word the converter holds. */
int64_t h35k_cosim_synth_next_edge(const h35k_cosim *cosim, int synth);
int h35k_cosim_da_need(const h35k_cosim *cosim, int da);
uint16_t h35k_cosim_da_latch(const h35k_cosim *cosim, int da);
uint16_t h35k_cosim_da_converter(const h35k_cosim *cosim, int da);
size_t h35k_cosim_host_word_count(const h35k_cosim *cosim);
/* frame = sample index at which the word reached the host registers. */
int h35k_cosim_host_word(const h35k_cosim *cosim, size_t index, int64_t *frame,
                         uint16_t *word_index, uint16_t *value);
void h35k_cosim_clear_host_words(h35k_cosim *cosim);
size_t h35k_cosim_mdac_count(const h35k_cosim *cosim);
int h35k_cosim_mdac(const h35k_cosim *cosim, size_t index, int64_t *frame, int *select,
                    uint8_t *code);
void h35k_cosim_clear_mdac(h35k_cosim *cosim);
/* Runs silence until the host queue has been empty and host-written DSP data words unchanged. */
int h35k_cosim_settle(h35k_cosim *cosim, int max_frames);
int h35k_cosim_load_program(h35k_cosim *cosim, int program);

/* Debug hook only: write one host word as the 6809 window would. Not for recording. */
int h35k_cosim_send_word(h35k_cosim *cosim, int dsp, unsigned addr, uint16_t data);

/* MIDI input through the 6850 ACIA receive path. */
int h35k_cosim_midi(h35k_cosim *cosim, const uint8_t *bytes, size_t count);
int h35k_cosim_program_change(h35k_cosim *cosim, int program);
int h35k_cosim_nrpn(h35k_cosim *cosim, int parameter, int value);
int h35k_cosim_key(h35k_cosim *cosim, int row, int col, int down);
/* Presses and releases a named key with the firmware's panel timing. */
int h35k_cosim_press(h35k_cosim *cosim, int key);
/* Turns the panel wheel by detents clicks (signed). In instant-host mode the
 * quadrature phases are applied on successive 1 kHz ticks and the 6809 runs to
 * idle after each. */
int h35k_cosim_wheel(h35k_cosim *cosim, int detents);

const char *h35k_cosim_lcd_text(const h35k_cosim *cosim);
int h35k_cosim_loaded_tag(const h35k_cosim *cosim, int dsp);
uint16_t h35k_cosim_dsp_pc(const h35k_cosim *cosim, int dsp);
uint16_t h35k_cosim_host_pc(const h35k_cosim *cosim);
uint64_t h35k_cosim_sample_index(const h35k_cosim *cosim);
int h35k_cosim_main_loop_seen(const h35k_cosim *cosim);
const char *h35k_cosim_last_error(const h35k_cosim *cosim);
size_t h35k_cosim_contention_count(const h35k_cosim *cosim);
void h35k_cosim_clear_contention(h35k_cosim *cosim);
uint64_t h35k_cosim_delay_contention(const h35k_cosim *cosim);
/* Only the first 1024 events since reset or clear have text. */
const char *h35k_cosim_contention_text(const h35k_cosim *cosim, size_t index);
void h35k_cosim_delay_fill(h35k_cosim *cosim, uint16_t value);
uint32_t h35k_cosim_delay_nonzero(const h35k_cosim *cosim);
uint64_t h35k_cosim_dsp_steps(const h35k_cosim *cosim, int dsp);
/* Analysis only: program RAM, and a callback before every DSP instruction
 * (dsp 1..3, its PC, its start tick at 104 per sample); NULL removes it. */
uint16_t h35k_cosim_dsp_program(const h35k_cosim *cosim, int dsp, int addr);
typedef void (*h35k_cosim_dsp_hook)(void *user, int dsp, uint16_t pc, int64_t tick);
void h35k_cosim_set_dsp_hook(h35k_cosim *cosim, h35k_cosim_dsp_hook hook, void *user);

/* Observation only: host mailbox reads, DSP mailbox writes and host divide-word writes.
 * dsp 0 is the host, ports 1..3 are mailboxes, and port 0 carries the full divide command.
 * Time is in eighths of a DSP tick. Host reads use the instruction start; instant-host mode
 * collapses host timing. NULL removes the hook. */
typedef void (*h35k_cosim_global_hook)(void *user, int dsp, int port, uint16_t word,
                                      int64_t tick_eighths);
void h35k_cosim_set_global_hook(h35k_cosim *cosim, h35k_cosim_global_hook hook, void *user);

#ifdef __cplusplus
}
#endif

#endif
