/* For each standard 1U preset, build its block and its two cables out of
 * that entry alone, run the input script reverse_engineering/harness/preset_audio_dump
 * recorded and compare the output pair with what the firmware's own core plays. Each
 * entry must be one block cabled In -> block -> Out, and render bit-exactly.
 *
 *   dp4_preset_json <factory_presets.json> <preset_audio.jsonl>
 *
 * One line per preset on stdout; the exit status is 1 when an entry does not name that
 * graph or its samples differ.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dp4.h"
#include "dp4_effect.h"

#define MAX_VALUES 64u
#define MAX_FRAMES 4096u
#define MAX_PRESETS 256u

/* A JSON value, parsed into an arena: an array's items and an object's members are
 * one sibling list, and a member carries its name. */
typedef enum { J_NULL, J_BOOL, J_NUMBER, J_STRING, J_ARRAY, J_OBJECT } j_type;

typedef struct j_value j_value;
struct j_value {
  j_type type;
  int boolean;
  double number;
  char *text;
  char *key;
  j_value *child;
  j_value *next;
};

/* Chunks the parser allocates from, newest first; every chunk stays until the run
 * ends, which is short and holds one document. */
typedef struct j_chunk {
  struct j_chunk *next;
  size_t used;
  size_t size;
  char data[];
} j_chunk;

typedef struct {
  j_chunk *first;
} j_arena;

static void *arena_take(j_arena *arena, size_t size) {
  size = (size + 7u) & ~(size_t)7u;
  if (arena->first == NULL || arena->first->size - arena->first->used < size) {
    size_t const chunk = size > 65536u ? size : 65536u;
    j_chunk *block = malloc(sizeof *block + chunk);
    if (block == NULL) {
      return NULL;
    }
    block->next = arena->first;
    block->used = 0;
    block->size = chunk;
    arena->first = block;
  }
  void *at = arena->first->data + arena->first->used;
  arena->first->used += size;
  return at;
}

static void arena_free(j_arena *arena) {
  while (arena->first != NULL) {
    j_chunk *next = arena->first->next;
    free(arena->first);
    arena->first = next;
  }
}

static j_value *new_value(j_arena *arena, j_type type) {
  j_value *value = arena_take(arena, sizeof *value);
  if (value != NULL) {
    memset(value, 0, sizeof *value);
    value->type = type;
  }
  return value;
}

static int hex_digit(char digit) {
  if (digit >= '0' && digit <= '9') {
    return digit - '0';
  }
  if (digit >= 'a' && digit <= 'f') {
    return digit - 'a' + 10;
  }
  if (digit >= 'A' && digit <= 'F') {
    return digit - 'A' + 10;
  }
  return -1;
}

static void skip_space(char const **at) {
  while (**at == ' ' || **at == '\t' || **at == '\n' || **at == '\r') {
    (*at)++;
  }
}

/* A quoted string; a \u escape is written as UTF-8 and a lone surrogate as U+FFFD,
 * because only ids and bank names are read back and those are ASCII. */
static char *parse_string(char const **at, j_arena *arena) {
  char const *scan = *at + 1;
  size_t length = 0;
  while (*scan != '"') {
    if (*scan == '\0') {
      return NULL;
    }
    if (*scan == '\\') {
      scan++;
      if (*scan == '\0') {
        return NULL;
      }
    }
    scan++;
    length++;
  }
  char *text = arena_take(arena, length + 1u);
  if (text == NULL) {
    return NULL;
  }
  char *out = text;
  char const *in = *at + 1;
  while (*in != '"') {
    if (*in != '\\') {
      *out++ = *in++;
      continue;
    }
    in++;
    if (*in == 'u') {
      unsigned code = 0;
      in++;
      for (unsigned digit = 0; digit < 4u; digit++) {
        code = (code << 4u) | (unsigned)hex_digit(*in++);
      }
      if (code >= 0xD800u && code <= 0xDFFFu) {
        code = 0xFFFDu;
      }
      if (code < 0x80u) {
        *out++ = (char)code;
      } else if (code < 0x800u) {
        *out++ = (char)(0xC0u | (code >> 6u));
        *out++ = (char)(0x80u | (code & 0x3Fu));
      } else {
        *out++ = (char)(0xE0u | (code >> 12u));
        *out++ = (char)(0x80u | ((code >> 6u) & 0x3Fu));
        *out++ = (char)(0x80u | (code & 0x3Fu));
      }
      continue;
    }
    switch (*in) {
    case 'n':
      *out++ = '\n';
      break;
    case 't':
      *out++ = '\t';
      break;
    case 'r':
      *out++ = '\r';
      break;
    case 'b':
      *out++ = '\b';
      break;
    case 'f':
      *out++ = '\f';
      break;
    default:
      *out++ = *in;
      break;
    }
    in++;
  }
  *out = '\0';
  *at = in + 1;
  return text;
}

static j_value *parse_value(char const **at, j_arena *arena);

static j_value *parse_array(char const **at, j_arena *arena) {
  j_value *array = new_value(arena, J_ARRAY);
  if (array == NULL) {
    return NULL;
  }
  (*at)++;
  skip_space(at);
  if (**at == ']') {
    (*at)++;
    return array;
  }
  j_value **tail = &array->child;
  for (;;) {
    j_value *item = parse_value(at, arena);
    if (item == NULL) {
      return NULL;
    }
    *tail = item;
    tail = &item->next;
    skip_space(at);
    if (**at == ',') {
      (*at)++;
      continue;
    }
    if (**at == ']') {
      (*at)++;
      return array;
    }
    return NULL;
  }
}

static j_value *parse_object(char const **at, j_arena *arena) {
  j_value *object = new_value(arena, J_OBJECT);
  if (object == NULL) {
    return NULL;
  }
  (*at)++;
  skip_space(at);
  if (**at == '}') {
    (*at)++;
    return object;
  }
  j_value **tail = &object->child;
  for (;;) {
    skip_space(at);
    char *key = parse_string(at, arena);
    if (key == NULL) {
      return NULL;
    }
    skip_space(at);
    if (**at != ':') {
      return NULL;
    }
    (*at)++;
    j_value *item = parse_value(at, arena);
    if (item == NULL) {
      return NULL;
    }
    item->key = key;
    *tail = item;
    tail = &item->next;
    skip_space(at);
    if (**at == ',') {
      (*at)++;
      continue;
    }
    if (**at == '}') {
      (*at)++;
      return object;
    }
    return NULL;
  }
}

static j_value *parse_value(char const **at, j_arena *arena) {
  skip_space(at);
  if (**at == '{') {
    return parse_object(at, arena);
  }
  if (**at == '[') {
    return parse_array(at, arena);
  }
  if (**at == '"') {
    char *text = parse_string(at, arena);
    if (text == NULL) {
      return NULL;
    }
    j_value *value = new_value(arena, J_STRING);
    if (value != NULL) {
      value->text = text;
    }
    return value;
  }
  j_value *value = NULL;
  if (strncmp(*at, "true", 4u) == 0) {
    value = new_value(arena, J_BOOL);
    if (value != NULL) {
      value->boolean = 1;
    }
    *at += 4;
    return value;
  }
  if (strncmp(*at, "false", 5u) == 0) {
    value = new_value(arena, J_BOOL);
    *at += 5;
    return value;
  }
  if (strncmp(*at, "null", 4u) == 0) {
    value = new_value(arena, J_NULL);
    *at += 4;
    return value;
  }
  char *end = NULL;
  double const number = strtod(*at, &end);
  if (end == *at) {
    return NULL;
  }
  value = new_value(arena, J_NUMBER);
  if (value != NULL) {
    value->number = number;
  }
  *at = end;
  return value;
}

static j_value const *member(j_value const *object, char const *key) {
  if (object == NULL || object->type != J_OBJECT) {
    return NULL;
  }
  for (j_value const *item = object->child; item != NULL; item = item->next) {
    if (item->key != NULL && strcmp(item->key, key) == 0) {
      return item;
    }
  }
  return NULL;
}

static double number_at(j_value const *value, double fallback) {
  return value != NULL && value->type == J_NUMBER ? value->number : fallback;
}

static char const *text_at(j_value const *value) {
  return value != NULL && value->type == J_STRING ? value->text : NULL;
}

static char *read_file(char const *path) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    return NULL;
  }
  if (fseek(file, 0L, SEEK_END) != 0) {
    fclose(file);
    return NULL;
  }
  long const length = ftell(file);
  if (length < 0 || fseek(file, 0L, SEEK_SET) != 0) {
    fclose(file);
    return NULL;
  }
  char *text = malloc((size_t)length + 1u);
  if (text == NULL) {
    fclose(file);
    return NULL;
  }
  size_t const read = fread(text, 1u, (size_t)length, file);
  fclose(file);
  if (read != (size_t)length) {
    free(text);
    return NULL;
  }
  text[read] = '\0';
  return text;
}

/* --- what the harness recorded ------------------------------------------- */

typedef struct {
  unsigned preset;
  size_t frames;
  unsigned algorithm;
  int16_t values[34];
  int32_t in[2u * MAX_FRAMES];
  int32_t out[2u * MAX_FRAMES];
} recorded;

static recorded g_recording;
static int32_t g_got[2u * MAX_FRAMES];

/* The dump writes a frame as four hex digits per channel word. */
static int parse_frames(char const *hex, int32_t *out, size_t *frames) {
  size_t const length = strlen(hex);
  if (length % 8u != 0u || length / 8u > MAX_FRAMES) {
    return -1;
  }
  *frames = length / 8u;
  for (size_t frame = 0; frame < *frames; frame++) {
    for (unsigned channel = 0; channel < 2u; channel++) {
      size_t const at = 8u * frame + 4u * channel;
      unsigned word = 0u;
      for (unsigned digit = 0; digit < 4u; digit++) {
        int const value = hex_digit(hex[at + digit]);
        if (value < 0) {
          return -1;
        }
        word = (word << 4u) | (unsigned)value;
      }
      out[2u * frame + channel] = (word & 0x8000u) != 0u ? (int32_t)word - 0x10000 : (int32_t)word;
    }
  }
  return 0;
}

/* The value array the dump quotes, two hex digits per byte. */
static int parse_values(char const *hex, int16_t *out) {
  if (strlen(hex) != 2u * 34u) {
    return -1;
  }
  for (unsigned index = 0; index < 34u; index++) {
    int const high = hex_digit(hex[2u * index]);
    int const low = hex_digit(hex[2u * index + 1u]);
    if (high < 0 || low < 0) {
      return -1;
    }
    out[index] = (int16_t)((high << 4) | low);
  }
  return 0;
}

static int load_recording(j_value const *line) {
  double const preset = number_at(member(line, "preset"), -1.0);
  double const frames = number_at(member(line, "frames"), 0.0);
  double const algorithm = number_at(member(line, "algorithm"), -1.0);
  char const *values = text_at(member(line, "values"));
  char const *in = text_at(member(line, "in"));
  char const *out = text_at(member(line, "out"));
  if (preset < 0.0 || frames <= 0.0 || frames > (double)MAX_FRAMES || algorithm < 0.0 ||
      values == NULL || in == NULL || out == NULL) {
    return -1;
  }
  g_recording.preset = (unsigned)preset;
  g_recording.frames = (size_t)frames;
  g_recording.algorithm = (unsigned)algorithm;
  size_t counted = 0;
  if (parse_values(values, g_recording.values) != 0) {
    return -1;
  }
  if (parse_frames(in, g_recording.in, &counted) != 0 || counted != g_recording.frames) {
    return -1;
  }
  if (parse_frames(out, g_recording.out, &counted) != 0 || counted != g_recording.frames) {
    return -1;
  }
  return 0;
}

/* --- one preset ---------------------------------------------------------- */

/* One knob's value in the unit's value array: a two-byte value is big-endian, and a
 * window that runs below zero stores a signed byte. */
static int32_t stored_knob(dp4_knob const *knob, int16_t const *values) {
  if (knob->bytes == 2u) {
    return (int32_t)(((unsigned)values[knob->offset] << 8) | (unsigned)values[knob->offset + 1u]);
  }
  return knob->min < 0 ? (int32_t)(int8_t)values[knob->offset] : (int32_t)values[knob->offset];
}

/* The effect a block names: its catalog key without the library's prefix is the
 * test framework's own effect name. */
static dp4_effect const *block_effect(j_value const *block) {
  char const *key = text_at(member(block, "effect"));
  if (key == NULL) {
    return NULL;
  }
  char const *module = strncmp(key, "dp4_", 4u) == 0 ? key + 4 : key;
  return dp4_effect_find(module);
}

/* The knob vector a block names, held to the catalog windows the export clamps to. */
static int block_knobs(j_value const *block, dp4_effect const *effect, int32_t *values) {
  j_value const *knobs = member(block, "knobs");
  if (knobs == NULL || knobs->type != J_OBJECT || effect->knobs > MAX_VALUES) {
    return -1;
  }
  j_value const *knob = knobs->child;
  for (unsigned index = 0; index < effect->knobs; index++) {
    if (knob == NULL || knob->type != J_NUMBER || knob->number != (double)(int)knob->number) {
      return -1;
    }
    int const value = (int)knob->number;
    if (value < effect->knob[index].min || value > effect->knob[index].max) {
      printf("  %s holds %d, outside %s's window %d..%d\n", effect->knob[index].name, value,
             effect->name, effect->knob[index].min, effect->knob[index].max);
      return -1;
    }
    values[index] = value;
    knob = knob->next;
  }
  return knob == NULL ? 0 : -1;
}

/* The entry's graph: one block, fed from the input pair and feeding the output pair,
 * with no port, delay or gain on either cable. */
static int block_graph(j_value const *entry, char const *id) {
  j_value const *edges = member(entry, "edges");
  if (edges == NULL || edges->type != J_ARRAY || edges->child == NULL ||
      edges->child->next == NULL || edges->child->next->next != NULL) {
    printf("  the entry holds no two cables\n");
    return -1;
  }
  for (j_value const *edge = edges->child; edge != NULL; edge = edge->next) {
    char const *from = text_at(member(edge, "from"));
    char const *to = text_at(member(edge, "to"));
    if (from == NULL || to == NULL) {
      return -1;
    }
    int const fed = strcmp(from, "in") == 0 && strcmp(to, id) == 0;
    int const heard = strcmp(from, id) == 0 && strcmp(to, "out") == 0;
    if (!fed && !heard) {
      printf("  a cable runs %s -> %s, not in -> %s -> out\n", from, to, id);
      return -1;
    }
    if (member(edge, "from_port") != NULL || member(edge, "to_port") != NULL ||
        member(edge, "delay_frames") != NULL || member(edge, "gain") != NULL) {
      printf("  the cable %s -> %s names a port, a delay or a gain\n", from, to);
      return -1;
    }
  }
  return 0;
}

/* Builds one entry, renders the recorded script through its block and reports the
 * worst sample it misses, or -1 when the entry cannot be built. */
static int measure_entry(j_value const *entry, long *worst, long *first_bad) {
  j_value const *blocks = member(entry, "blocks");
  char const *id = text_at(member(entry, "id"));
  char const *name = text_at(member(entry, "name"));
  if (blocks == NULL || blocks->type != J_ARRAY || blocks->child == NULL ||
      blocks->child->next != NULL || id == NULL || name == NULL) {
    printf("preset %s has no id, name or single block\n", id == NULL ? "?" : id);
    return -1;
  }
  char const *block = text_at(member(blocks->child, "id"));
  dp4_effect const *effect = block_effect(blocks->child);
  if (effect == NULL || block == NULL) {
    printf("  preset %s names %s, which has no library effect\n", id,
           text_at(member(blocks->child, "effect")));
    return -1;
  }
  int32_t knobs[MAX_VALUES];
  if (block_knobs(blocks->child, effect, knobs) != 0 || block_graph(entry, block) != 0) {
    return -1;
  }
  if (effect->algorithm != g_recording.algorithm) {
    printf("  preset %s builds %s (algorithm %u), the dump recalled algorithm %u\n", id,
           effect->name, effect->algorithm, g_recording.algorithm);
    return -1;
  }
  /* The export's knobs must be the value array's own, forced into the descriptor
   * window: the dump carries the record, so a signedness or clamp mistake shows up as
   * a different vector. */
  for (unsigned index = 0; index < effect->knobs; index++) {
    dp4_knob const *knob = &effect->knob[index];
    int const stored = dp4_knob_clamp(knob, (int)stored_knob(knob, g_recording.values));
    if (knobs[index] != stored) {
      printf("  preset %s holds %s %d, the record stores %d\n", id, knob->name, (int)knobs[index],
             stored);
      return -1;
    }
  }
  void *instance = effect->open(knobs);
  if (instance == NULL) {
    printf("  preset %s refused %s's knob vector\n", id, effect->name);
    return -1;
  }
  for (size_t frame = 0; frame < g_recording.frames; frame++) {
    effect->frame(instance, g_recording.in + 2u * frame, g_got + 2u * frame);
  }
  *worst = 0;
  *first_bad = -1;
  for (size_t frame = 0; frame < g_recording.frames; frame++) {
    for (unsigned channel = 0; channel < 2u; channel++) {
      long const want = g_recording.out[2u * frame + channel];
      long const delta = labs((long)g_got[2u * frame + channel] - want);
      if (delta > *worst) {
        *worst = delta;
      }
      if (delta != 0 && *first_bad < 0) {
        *first_bad = (long)frame;
      }
    }
  }
  effect->close(instance);
  return 0;
}

int main(int argc, char **argv) {
  static char const *paths[2] = {NULL, NULL};
  j_arena arena = {NULL};
  j_value *dump_lines[MAX_PRESETS];
  size_t dump_count = 0;
  size_t exported = 0;
  int failures = 0;
  int status = 0;
  int found = 0;
  char *document_text = NULL;
  char *dump_text = NULL;
  char *scan = NULL;
  j_value const *root = NULL;
  j_value const *presets = NULL;
  for (int index = 1; index < argc; index++) {
    if (found < 2) {
      paths[found++] = argv[index];
    }
  }
  if (found != 2) {
    fprintf(stderr, "usage: dp4_preset_json <factory_presets.json> <preset_audio.jsonl>\n");
    return 1;
  }
  document_text = read_file(paths[0]);
  dump_text = read_file(paths[1]);
  if (document_text == NULL || dump_text == NULL) {
    fprintf(stderr, "%s or %s cannot be read\n", paths[0], paths[1]);
    status = 1;
    goto done;
  }
  char const *document = document_text;
  root = parse_value(&document, &arena);
  scan = dump_text;
  while (*scan != '\0' && dump_count < MAX_PRESETS) {
    char const *end = strchr(scan, '\n');
    size_t const length = end != NULL ? (size_t)(end - scan) : strlen(scan);
    char const saved = scan[length];
    scan[length] = '\0';
    if (length != 0u) {
      char const *line = scan;
      j_value *value = parse_value(&line, &arena);
      if (value == NULL) {
        fprintf(stderr, "%s holds a line that is not JSON\n", paths[1]);
        status = 1;
        goto done;
      }
      dump_lines[dump_count++] = value;
    }
    scan[length] = saved;
    scan += length;
    if (*scan == '\n') {
      scan++;
    }
  }
  if (root == NULL) {
    fprintf(stderr, "%s is not JSON\n", paths[0]);
    status = 1;
    goto done;
  }
  presets = member(root, "presets");
  if (presets == NULL || presets->type != J_ARRAY) {
    fprintf(stderr, "%s holds no presets\n", paths[0]);
    status = 1;
    goto done;
  }
  for (j_value const *entry = presets->child; entry != NULL; entry = entry->next) {
    char const *bank = text_at(member(entry, "bank"));
    if (bank != NULL && strcmp(bank, "1U") != 0) {
      continue;
    }
    char const *id = text_at(member(entry, "id"));
    char const *name = text_at(member(entry, "name"));
    if (id == NULL || name == NULL) {
      fprintf(stderr, "a preset names no id or name\n");
      failures++;
      continue;
    }
    long const number = strtol(id, NULL, 10);
    j_value const *line = NULL;
    for (size_t index = 0; index < dump_count && line == NULL; index++) {
      if (number_at(member(dump_lines[index], "preset"), -1.0) == (double)number) {
        line = dump_lines[index];
      }
    }
    if (line == NULL || load_recording(line) != 0 || g_recording.preset != (unsigned)number) {
      printf("preset %s %s: the dump has no preset it can read\n", id, name);
      failures++;
      continue;
    }
    long worst = 0;
    long first_bad = -1;
    if (measure_entry(entry, &worst, &first_bad) != 0) {
      failures++;
      continue;
    }
    int const exact = worst == 0;
    printf("preset %s, %lu frames, %s  %s\n", id, (unsigned long)g_recording.frames,
           exact != 0 ? "bit-exact" : "DIFFERS", name);
    if (exact == 0) {
      printf("  worst %ld, first at frame %ld\n", worst, first_bad);
      failures++;
    }
    exported++;
  }
  if (exported != 50u) {
    fprintf(stderr, "expected 50 standard 1U presets\n");
    failures++;
  }
  printf("preset json: %lu presets, %d failing\n", (unsigned long)exported, failures);
  status = failures == 0 ? 0 : 1;

done:
  free(document_text);
  free(dump_text);
  arena_free(&arena);
  return status;
}
