#include "cg_outbox.h"
#include "cg_http.h"
#include "cg_proto.h"

#include <string.h>

#define USAGE_PATH "/api/v1/agent/usage"

cg_outbox_result cg_outbox_open(cg_outbox *outbox, const cg_outbox_snapshot *snapshot,
                                cg_outbox_commit commit, void *context) {
  if (!outbox) return CG_OUTBOX_INVALID;
  cg_outbox_snapshot saved;
  if (snapshot) saved = *snapshot;
  memset(outbox, 0, sizeof(*outbox));
  if (!snapshot || !commit) return CG_OUTBOX_INVALID;
  snapshot = &saved;
  if (snapshot->minutes == 0) {
    if (snapshot->report_id[0] != '\0') return CG_OUTBOX_INVALID;
  } else if (snapshot->minutes < 1 || snapshot->minutes > 1440 ||
             !cg_proto_usage_id_valid(snapshot->report_id)) {
    return CG_OUTBOX_INVALID;
  }
  outbox->snapshot = *snapshot;
  outbox->commit = commit;
  outbox->context = context;
  outbox->ready = 1;
  return CG_OUTBOX_OK;
}

static cg_outbox_result commit_snapshot(cg_outbox *outbox, const cg_outbox_snapshot *next) {
  if (outbox->commit(outbox->context, next) != 0) {
    outbox->ready = 0;
    return CG_OUTBOX_STORAGE_UNCERTAIN;
  }
  outbox->snapshot = *next;
  return CG_OUTBOX_OK;
}

cg_outbox_result cg_outbox_prepare(cg_outbox *outbox, const uint8_t random_bytes[16],
                                   int minutes) {
  if (!outbox || !outbox->ready || !random_bytes || minutes < 1 || minutes > 1440)
    return CG_OUTBOX_INVALID;
  if (outbox->snapshot.minutes) return CG_OUTBOX_FULL;
  cg_outbox_snapshot next;
  memset(&next, 0, sizeof(next));
  if (!cg_proto_usage_id(random_bytes, next.report_id)) return CG_OUTBOX_INVALID;
  next.minutes = minutes;
  return commit_snapshot(outbox, &next);
}

int cg_outbox_body(const cg_outbox *outbox, char *buf, int buflen) {
  if (!outbox || !outbox->ready || !outbox->snapshot.minutes) {
    if (buf && buflen > 0) buf[0] = '\0';
    return -1;
  }
  return cg_proto_build_usage(outbox->snapshot.report_id, outbox->snapshot.minutes, buf, buflen);
}

cg_outbox_result cg_outbox_ack(cg_outbox *outbox, const char *raw, size_t raw_len,
                               const char *key_hex, const char *nonce, const char *ts) {
  if (!outbox || !outbox->ready || !outbox->snapshot.minutes || !raw ||
      !key_hex || !nonce || !ts) return CG_OUTBOX_INVALID;
  char request[96], response[256];
  if (cg_outbox_body(outbox, request, sizeof(request)) < 0 ||
      cg_http_parse_signed_response(raw, raw_len, response, sizeof(response), key_hex,
                                    "POST", USAGE_PATH, request, nonce, ts) != 200 ||
      !cg_proto_parse_usage_receipt(response, outbox->snapshot.report_id))
    return CG_OUTBOX_BAD_RECEIPT;
  cg_outbox_snapshot empty;
  memset(&empty, 0, sizeof(empty));
  return commit_snapshot(outbox, &empty);
}
