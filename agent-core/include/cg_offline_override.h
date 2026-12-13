#ifndef CG_OFFLINE_OVERRIDE_H
#define CG_OFFLINE_OVERRIDE_H

#include "cg_offline_pin.h"
#include <stdint.h>

#define CG_OFFLINE_OVERRIDE_MAX_ATTEMPTS 5u
#define CG_OFFLINE_OVERRIDE_COOLDOWN_MS 300000
#define CG_OFFLINE_OVERRIDE_MAX_RECORDS 8u

typedef struct {
  char override_id[37];
  uint32_t duration_minutes;
} cg_offline_override_record;

typedef struct {
  cg_offline_pin_record pin;
  uint32_t attempts;
  uint32_t record_count;
  cg_offline_override_record records[CG_OFFLINE_OVERRIDE_MAX_RECORDS];
} cg_offline_override_snapshot;

typedef int (*cg_offline_override_commit)(void *context,
                                          const cg_offline_override_snapshot *snapshot);

typedef struct {
  cg_offline_override_snapshot snapshot;
  cg_offline_override_commit commit;
  void *context;
  int ready;
  int active;
  int64_t last_ms;
  int64_t deadline_ms;
  int64_t cooldown_start_ms;
} cg_offline_override;

typedef enum {
  CG_OVERRIDE_OK = 0,
  CG_OVERRIDE_INVALID = -1,
  CG_OVERRIDE_FULL = -2,
  CG_OVERRIDE_ATTEMPTS_EXHAUSTED = -3,
  CG_OVERRIDE_BAD_PIN = -4,
  CG_OVERRIDE_KDF_ERROR = -5,
  CG_OVERRIDE_STORAGE_UNCERTAIN = -6,
  CG_OVERRIDE_BUSY = -7
} cg_offline_override_result;

/* Experimental authorization record, not an enforcement or accounting
 * implementation. The backend must atomically and durably commit snapshots,
 * detect corruption and rollback, and serialize access. Opening never resumes
 * an old authorization after restart. An exhausted attempt counter requires
 * a fresh five-minute monotonic cooldown after each restart. Retained records
 * are never cleared here. now_ms must be a nonnegative same-boot monotonic time. */
cg_offline_override_result cg_offline_override_open(
    cg_offline_override *state, const cg_offline_override_snapshot *snapshot,
    int64_t now_ms, cg_offline_override_commit commit, void *context);

/* Persist an attempt before verifying the PIN and the authorization before
 * making it active. now_ms must be a nonnegative same-boot monotonic time
 * obtained before this call; random_bytes must come from a verified CSPRNG.
 * Actual play additionally requires independently durable usage accounting. */
cg_offline_override_result cg_offline_override_request(
    cg_offline_override *state, const uint8_t *pin, size_t pin_len,
    uint32_t duration_minutes, const uint8_t random_bytes[16], int64_t now_ms,
    cg_offline_pin_allocate allocate, cg_offline_pin_free release);

/* Once time expires or moves backwards this instance cannot reactivate it. */
int cg_offline_override_active(cg_offline_override *state, int64_t now_ms);

#endif
