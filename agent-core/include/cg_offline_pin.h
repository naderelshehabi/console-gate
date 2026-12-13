#ifndef CG_OFFLINE_PIN_H
#define CG_OFFLINE_PIN_H

#include <stddef.h>
#include <stdint.h>

#define CG_OFFLINE_PIN_VERSION 1u
#define CG_OFFLINE_PIN_SALT_BYTES 16u
#define CG_OFFLINE_PIN_HASH_BYTES 32u
#define CG_OFFLINE_PIN_MEMORY_KIB 19456u

typedef struct {
  uint32_t version;
  uint8_t salt[CG_OFFLINE_PIN_SALT_BYTES];
  uint8_t hash[CG_OFFLINE_PIN_HASH_BYTES];
} cg_offline_pin_record;

typedef int (*cg_offline_pin_allocate)(uint8_t **memory, size_t bytes);
typedef void (*cg_offline_pin_free)(uint8_t *memory, size_t bytes);

typedef enum {
  CG_OFFLINE_PIN_MATCH = 0,
  CG_OFFLINE_PIN_NO_MATCH = 1,
  CG_OFFLINE_PIN_INVALID = -1,
  CG_OFFLINE_PIN_KDF_ERROR = -2
} cg_offline_pin_result;

/* Experimental primitive only: no provisioning, persistent attempt limit, or
 * bypass is provided. The caller must protect records and serialize its own
 * allocator if required. The allocator must provide writable memory aligned
 * for uint64_t, and must set *memory to NULL on failure.
 * The salt must be generated independently by a verified CSPRNG. */
cg_offline_pin_result cg_offline_pin_create(
    cg_offline_pin_record *record, const uint8_t *pin, size_t pin_len,
    const uint8_t salt[CG_OFFLINE_PIN_SALT_BYTES],
    cg_offline_pin_allocate allocate, cg_offline_pin_free release);

cg_offline_pin_result cg_offline_pin_verify(
    const cg_offline_pin_record *record, const uint8_t *pin, size_t pin_len,
    cg_offline_pin_allocate allocate, cg_offline_pin_free release);

#endif
