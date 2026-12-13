#include "cg_offline_pin.h"
#include "argon2.h"

#include <string.h>

static void wipe(void *data, size_t size) {
  volatile uint8_t *p = data;
  while (size--) *p++ = 0;
}

static int valid_pin(const uint8_t *pin, size_t len) {
  size_t i;
  if (!pin || len < 4 || len > 12) return 0;
  for (i = 0; i < len; ++i) {
    if (pin[i] < '0' || pin[i] > '9') return 0;
  }
  return 1;
}

static cg_offline_pin_result derive(uint8_t out[CG_OFFLINE_PIN_HASH_BYTES],
                                   const uint8_t *pin, size_t pin_len,
                                   const uint8_t salt[CG_OFFLINE_PIN_SALT_BYTES],
                                   cg_offline_pin_allocate allocate,
                                   cg_offline_pin_free release) {
  uint8_t pin_copy[12];
  uint8_t salt_copy[CG_OFFLINE_PIN_SALT_BYTES];
  argon2_context ctx;
  int result;
  if (!valid_pin(pin, pin_len) || !salt || !allocate || !release)
    return CG_OFFLINE_PIN_INVALID;
  memcpy(pin_copy, pin, pin_len);
  memcpy(salt_copy, salt, sizeof(salt_copy));
  memset(&ctx, 0, sizeof(ctx));
  ctx.out = out;
  ctx.outlen = CG_OFFLINE_PIN_HASH_BYTES;
  ctx.pwd = pin_copy;
  ctx.pwdlen = (uint32_t)pin_len;
  ctx.salt = salt_copy;
  ctx.saltlen = CG_OFFLINE_PIN_SALT_BYTES;
  ctx.t_cost = 2;
  ctx.m_cost = CG_OFFLINE_PIN_MEMORY_KIB;
  ctx.lanes = 1;
  ctx.threads = 1;
  ctx.version = ARGON2_VERSION_13;
  ctx.allocate_cbk = allocate;
  ctx.free_cbk = release;
  ctx.flags = ARGON2_FLAG_CLEAR_PASSWORD;
  result = argon2id_ctx(&ctx);
  wipe(pin_copy, sizeof(pin_copy));
  wipe(salt_copy, sizeof(salt_copy));
  return result == ARGON2_OK ? CG_OFFLINE_PIN_MATCH : CG_OFFLINE_PIN_KDF_ERROR;
}

cg_offline_pin_result cg_offline_pin_create(
    cg_offline_pin_record *record, const uint8_t *pin, size_t pin_len,
    const uint8_t salt[CG_OFFLINE_PIN_SALT_BYTES],
    cg_offline_pin_allocate allocate, cg_offline_pin_free release) {
  cg_offline_pin_record next;
  cg_offline_pin_result result;
  if (!record || !salt) return CG_OFFLINE_PIN_INVALID;
  memset(&next, 0, sizeof(next));
  next.version = CG_OFFLINE_PIN_VERSION;
  memcpy(next.salt, salt, sizeof(next.salt));
  result = derive(next.hash, pin, pin_len, next.salt, allocate, release);
  if (result == CG_OFFLINE_PIN_MATCH) *record = next;
  wipe(&next, sizeof(next));
  return result;
}

cg_offline_pin_result cg_offline_pin_verify(
    const cg_offline_pin_record *record, const uint8_t *pin, size_t pin_len,
    cg_offline_pin_allocate allocate, cg_offline_pin_free release) {
  uint8_t hash[CG_OFFLINE_PIN_HASH_BYTES];
  volatile uint8_t difference = 0;
  cg_offline_pin_result result;
  size_t i;
  if (!record || record->version != CG_OFFLINE_PIN_VERSION)
    return CG_OFFLINE_PIN_INVALID;
  result = derive(hash, pin, pin_len, record->salt, allocate, release);
  if (result == CG_OFFLINE_PIN_MATCH) {
    for (i = 0; i < sizeof(hash); ++i) difference |= hash[i] ^ record->hash[i];
    if (difference) result = CG_OFFLINE_PIN_NO_MATCH;
  }
  wipe(hash, sizeof(hash));
  return result;
}
