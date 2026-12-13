#ifndef CG_OFFLINE_SESSION_H
#define CG_OFFLINE_SESSION_H

#include "cg_offline_override.h"
#include "cg_usage_meter.h"

typedef struct {
  cg_offline_override_snapshot overrides;
  cg_usage_meter_snapshot usage;
} cg_offline_session_snapshot;

typedef int (*cg_offline_session_commit)(void *context,
                                         const cg_offline_session_snapshot *snapshot);

typedef struct {
  cg_offline_session_snapshot snapshot;
  cg_offline_override override;
  cg_usage_meter meter;
  cg_offline_session_commit commit;
  void *context;
  int ready;
} cg_offline_session;

typedef enum {
  CG_SESSION_OK = 0,
  CG_SESSION_INVALID = -1,
  CG_SESSION_LOCKED = -2,
  CG_SESSION_FULL = -3,
  CG_SESSION_BUSY = -4,
  CG_SESSION_BAD_PIN = -5,
  CG_SESSION_COOLDOWN = -6,
  CG_SESSION_KDF_ERROR = -7,
  CG_SESSION_STORAGE_UNCERTAIN = -8,
  CG_SESSION_BAD_RECEIPT = -9
} cg_offline_session_result;

/* Experimental authorization/accounting coordinator, not an installed
 * agent. The backend must atomically and durably commit the entire snapshot,
 * detect corruption and rollback, and serialize all callers. Restart never
 * restores a previous authorization or permit. */
cg_offline_session_result cg_offline_session_open(
    cg_offline_session *session, const cg_offline_session_snapshot *snapshot,
    int64_t now_ms, cg_offline_session_commit commit, void *context);

/* Records the PIN attempt and authorization. This alone never permits play.
 * The authorization ID must be independent CSPRNG output. */
cg_offline_session_result cg_offline_session_authorize(
    cg_offline_session *session, const uint8_t *pin, size_t pin_len,
    uint32_t duration_minutes, const uint8_t random_bytes[16], int64_t now_ms,
    cg_offline_pin_allocate allocate, cg_offline_pin_free release);

/* Reserve before each minute, and check permitted with fresh monotonic time
 * before play. The platform must stop play no later than deadline_ms; neither
 * this helper nor a successful reserve enforces the deadline itself. */
cg_offline_session_result cg_offline_session_reserve(cg_offline_session *session, int64_t now_ms);
int cg_offline_session_permitted(cg_offline_session *session, int64_t now_ms);
int64_t cg_offline_session_deadline(const cg_offline_session *session);
void cg_offline_session_stop(cg_offline_session *session);

/* Reports are immutable once sealed. Receipt removal is unsafe until Hub
 * receipt durability is established, regardless of authentication. */
cg_offline_session_result cg_offline_session_seal(cg_offline_session *session,
                                                  const uint8_t random_bytes[16]);
int cg_offline_session_body(cg_offline_session *session, char *buf, int buflen);
cg_offline_session_result cg_offline_session_ack(cg_offline_session *session,
                                                 const char *raw, size_t raw_len,
                                                 const char *key_hex,
                                                 const char *nonce, const char *ts);

/* Read an existing authorization for retry and verify its exact signed Hub
 * receipt. Verification does not remove or alter the local ledger. */
int cg_offline_session_override_body(const cg_offline_session *session, uint32_t index,
                                     char *buf, int buflen);
cg_offline_session_result cg_offline_session_override_receipt(
    const cg_offline_session *session, uint32_t index, const char *raw, size_t raw_len,
    const char *key_hex, const char *nonce, const char *ts);

#endif
