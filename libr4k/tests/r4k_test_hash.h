#ifndef R4K_TEST_HASH_H
#define R4K_TEST_HASH_H

/* FNV-1a over the bytes a test emitted, from the seed every recorded hash uses. */
#include <stddef.h>
#include <stdint.h>

#define R4K_TEST_HASH_SEED UINT64_C(0xcbf29ce484222325)

static inline uint64_t r4k_test_hash_bytes(uint64_t hash, const void *data, size_t size) {
  const unsigned char *bytes = data;
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= UINT64_C(0x100000001b3);
  }
  return hash;
}

#endif /* R4K_TEST_HASH_H */
