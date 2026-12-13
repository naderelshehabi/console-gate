#ifndef CG_OUTBOX_H
#define CG_OUTBOX_H

#include <stddef.h>
#include <stdint.h>

/* A single immutable report; minutes == 0 denotes an empty slot. */
typedef struct {
  char report_id[37];
  int minutes;
} cg_outbox_snapshot;

typedef enum {
  CG_OUTBOX_OK = 0,
  CG_OUTBOX_INVALID = -1,
  CG_OUTBOX_FULL = -2,
  CG_OUTBOX_STORAGE_UNCERTAIN = -3,
  CG_OUTBOX_BAD_RECEIPT = -4
} cg_outbox_result;

/* Success must mean an atomic, durable commit. On any failure, the outcome may
 * be uncertain and the caller must reload durable state before continuing. */
typedef int (*cg_outbox_commit)(void *context, const cg_outbox_snapshot *snapshot);

typedef struct {
  cg_outbox_snapshot snapshot;
  cg_outbox_commit commit;
  void *context;
  int ready;
} cg_outbox;

/* Open only a validated snapshot read from durable storage, or a separately
 * initialized empty snapshot. The backend must detect corruption and rollback.
 * The caller must serialize all access to the outbox and its backend. */
cg_outbox_result cg_outbox_open(cg_outbox *outbox, const cg_outbox_snapshot *snapshot,
                                cg_outbox_commit commit, void *context);

/* Persist before sending. random_bytes must come from a verified CSPRNG. */
cg_outbox_result cg_outbox_prepare(cg_outbox *outbox, const uint8_t random_bytes[16],
                                   int minutes);
int cg_outbox_body(const cg_outbox *outbox, char *buf, int buflen);

/* Authenticate the exact response and receipt before persisting slot removal.
 * The Hub must itself guarantee durable receipts before this is used in production. */
cg_outbox_result cg_outbox_ack(cg_outbox *outbox, const char *raw, size_t raw_len,
                               const char *key_hex, const char *nonce, const char *ts);

#endif
