#include "cg_usage_meter.h"
#include "cg_proto.h"

#include <limits.h>
#include <string.h>

static int save(cg_usage_meter *meter, const cg_usage_meter_snapshot *next) {
  if (meter->commit(meter->context, next) != 0) {
    meter->ready = 0;
    meter->permit = 0;
    return -1;
  }
  meter->snapshot = *next;
  return 0;
}

static int commit_outbox(void *context, const cg_outbox_snapshot *report) {
  cg_usage_meter *meter = context;
  cg_usage_meter_snapshot next = meter->snapshot;
  next.report = *report;
  return save(meter, &next);
}

static int open_outbox(cg_usage_meter *meter, cg_outbox *outbox) {
  return cg_outbox_open(outbox, &meter->snapshot.report, commit_outbox, meter) == CG_OUTBOX_OK;
}

cg_usage_meter_result cg_usage_meter_open(cg_usage_meter *meter,
                                         const cg_usage_meter_snapshot *snapshot,
                                         int64_t now_ms, cg_usage_meter_commit commit,
                                         void *context) {
  cg_usage_meter_snapshot saved;
  cg_outbox outbox;
  if (!meter) return CG_METER_INVALID;
  if (snapshot) saved = *snapshot;
  memset(meter, 0, sizeof(*meter));
  if (!snapshot || !commit || now_ms < 0 ||
      saved.reserved_minutes < 0 || saved.reserved_minutes > 1440)
    return CG_METER_INVALID;
  meter->snapshot = saved;
  meter->commit = commit;
  meter->context = context;
  if (!open_outbox(meter, &outbox)) {
    memset(meter, 0, sizeof(*meter));
    return CG_METER_INVALID;
  }
  meter->last_ms = now_ms;
  meter->ready = 1;
  return CG_METER_OK;
}

static int advance_clock(cg_usage_meter *meter, int64_t now_ms) {
  if (now_ms < 0 || now_ms < meter->last_ms) {
    meter->permit = 0;
    meter->ready = 0;
    return 0;
  }
  meter->last_ms = now_ms;
  if (meter->permit && now_ms >= meter->deadline_ms) meter->permit = 0;
  return 1;
}

cg_usage_meter_result cg_usage_meter_reserve(cg_usage_meter *meter, int64_t now_ms) {
  cg_usage_meter_snapshot next;
  if (!meter || !meter->ready || now_ms > INT64_MAX - 60000) return CG_METER_INVALID;
  if (!advance_clock(meter, now_ms)) return CG_METER_INVALID;
  if (meter->permit) return CG_METER_BUSY;
  if (meter->snapshot.reserved_minutes == 1440) return CG_METER_FULL;
  next = meter->snapshot;
  next.reserved_minutes++;
  if (save(meter, &next) != 0) return CG_METER_STORAGE_UNCERTAIN;
  meter->deadline_ms = now_ms + 60000;
  meter->permit = 1;
  return CG_METER_OK;
}

int cg_usage_meter_permitted(cg_usage_meter *meter, int64_t now_ms) {
  return meter && meter->ready && advance_clock(meter, now_ms) && meter->permit;
}

void cg_usage_meter_stop(cg_usage_meter *meter) {
  if (meter) meter->permit = 0;
}

cg_usage_meter_result cg_usage_meter_seal(cg_usage_meter *meter,
                                         const uint8_t random_bytes[16]) {
  cg_usage_meter_snapshot next;
  if (!meter || !meter->ready || !random_bytes || !meter->snapshot.reserved_minutes)
    return CG_METER_INVALID;
  if (meter->snapshot.report.minutes) return CG_METER_FULL;
  next = meter->snapshot;
  if (!cg_proto_usage_id(random_bytes, next.report.report_id)) return CG_METER_INVALID;
  next.report.minutes = next.reserved_minutes;
  next.reserved_minutes = 0;
  return save(meter, &next) == 0 ? CG_METER_OK : CG_METER_STORAGE_UNCERTAIN;
}

int cg_usage_meter_body(cg_usage_meter *meter, char *buf, int buflen) {
  cg_outbox outbox;
  if (!meter || !meter->ready || !open_outbox(meter, &outbox)) {
    if (buf && buflen > 0) buf[0] = '\0';
    return -1;
  }
  return cg_outbox_body(&outbox, buf, buflen);
}

cg_usage_meter_result cg_usage_meter_ack(cg_usage_meter *meter, const char *raw,
                                        size_t raw_len, const char *key_hex,
                                        const char *nonce, const char *ts) {
  cg_outbox outbox;
  cg_outbox_result result;
  if (!meter || !meter->ready || !open_outbox(meter, &outbox)) return CG_METER_INVALID;
  result = cg_outbox_ack(&outbox, raw, raw_len, key_hex, nonce, ts);
  if (result == CG_OUTBOX_OK) return CG_METER_OK;
  if (result == CG_OUTBOX_STORAGE_UNCERTAIN) return CG_METER_STORAGE_UNCERTAIN;
  if (result == CG_OUTBOX_BAD_RECEIPT) return CG_METER_BAD_RECEIPT;
  return CG_METER_INVALID;
}
