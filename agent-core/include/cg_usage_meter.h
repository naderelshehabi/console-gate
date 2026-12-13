#ifndef CG_USAGE_METER_H
#define CG_USAGE_METER_H

#include "cg_outbox.h"
#include <stdint.h>

/* reserved_minutes are charged before play. report is immutable once sealed. */
typedef struct {
  int reserved_minutes;
  cg_outbox_snapshot report;
} cg_usage_meter_snapshot;

typedef int (*cg_usage_meter_commit)(void *context, const cg_usage_meter_snapshot *snapshot);

typedef struct {
  cg_usage_meter_snapshot snapshot;
  cg_usage_meter_commit commit;
  void *context;
  int ready;
  int permit;
  int64_t last_ms;
  int64_t deadline_ms;
} cg_usage_meter;

typedef enum {
  CG_METER_OK = 0,
  CG_METER_INVALID = -1,
  CG_METER_FULL = -2,
  CG_METER_BUSY = -3,
  CG_METER_STORAGE_UNCERTAIN = -4,
  CG_METER_BAD_RECEIPT = -5
} cg_usage_meter_result;

/* Experimental primitive only. The backend must atomically and durably commit
 * the entire snapshot, detect corruption and rollback, and serialize callers.
 * Open never restores permission after a restart. No day is inferred here. */
cg_usage_meter_result cg_usage_meter_open(cg_usage_meter *meter,
                                         const cg_usage_meter_snapshot *snapshot,
                                         int64_t now_ms, cg_usage_meter_commit commit,
                                         void *context);

/* Persist one full minute before permitting at most 60 seconds of play. A
 * restart or early stop forfeits the unused part, never refunds it. Callers must
 * check cg_usage_meter_permitted with a fresh monotonic reading before play,
 * and independently stop play at the permit's deadline; this function is not a
 * scheduler or enforcement mechanism. */
cg_usage_meter_result cg_usage_meter_reserve(cg_usage_meter *meter, int64_t now_ms);
int cg_usage_meter_permitted(cg_usage_meter *meter, int64_t now_ms);
void cg_usage_meter_stop(cg_usage_meter *meter);

/* Move accumulated reservations atomically into the empty immutable outbox.
 * random_bytes must be from a verified CSPRNG. New reservations are retained
 * separately while that report is in flight. */
cg_usage_meter_result cg_usage_meter_seal(cg_usage_meter *meter,
                                         const uint8_t random_bytes[16]);
int cg_usage_meter_body(cg_usage_meter *meter, char *buf, int buflen);

/* Do not remove any report in production until Hub receipt durability is
 * established. An authenticated receipt alone does not establish durability. */
cg_usage_meter_result cg_usage_meter_ack(cg_usage_meter *meter, const char *raw,
                                        size_t raw_len, const char *key_hex,
                                        const char *nonce, const char *ts);

#endif
