#include "cg_offline_session.h"
#include "cg_http.h"
#include "cg_proto.h"

#include <string.h>

#define OVERRIDE_PATH "/api/v1/agent/offline-override"

static int save(cg_offline_session *session, const cg_offline_session_snapshot *next) {
  if (session->commit(session->context, next) != 0) {
    session->ready = 0;
    session->override.ready = 0;
    session->override.active = 0;
    session->meter.ready = 0;
    session->meter.permit = 0;
    return -1;
  }
  session->snapshot = *next;
  return 0;
}

static int save_override(void *context, const cg_offline_override_snapshot *override) {
  cg_offline_session *session = context;
  cg_offline_session_snapshot next = session->snapshot;
  next.overrides = *override;
  return save(session, &next);
}

static int save_usage(void *context, const cg_usage_meter_snapshot *usage) {
  cg_offline_session *session = context;
  cg_offline_session_snapshot next = session->snapshot;
  next.usage = *usage;
  return save(session, &next);
}

cg_offline_session_result cg_offline_session_open(
    cg_offline_session *session, const cg_offline_session_snapshot *snapshot,
    int64_t now_ms, cg_offline_session_commit commit, void *context) {
  cg_offline_session_snapshot saved;
  if (!session) return CG_SESSION_INVALID;
  if (snapshot) saved = *snapshot;
  memset(session, 0, sizeof(*session));
  if (!snapshot || !commit || now_ms < 0) return CG_SESSION_INVALID;
  session->snapshot = saved;
  session->commit = commit;
  session->context = context;
  if (cg_offline_override_open(&session->override, &session->snapshot.overrides,
                               now_ms, save_override, session) != CG_OVERRIDE_OK ||
      cg_usage_meter_open(&session->meter, &session->snapshot.usage, now_ms,
                          save_usage, session) != CG_METER_OK) {
    memset(session, 0, sizeof(*session));
    return CG_SESSION_INVALID;
  }
  session->ready = 1;
  return CG_SESSION_OK;
}

static cg_offline_session_result override_result(cg_offline_override_result result) {
  switch (result) {
    case CG_OVERRIDE_OK: return CG_SESSION_OK;
    case CG_OVERRIDE_FULL: return CG_SESSION_FULL;
    case CG_OVERRIDE_BUSY: return CG_SESSION_BUSY;
    case CG_OVERRIDE_BAD_PIN: return CG_SESSION_BAD_PIN;
    case CG_OVERRIDE_ATTEMPTS_EXHAUSTED: return CG_SESSION_COOLDOWN;
    case CG_OVERRIDE_KDF_ERROR: return CG_SESSION_KDF_ERROR;
    case CG_OVERRIDE_STORAGE_UNCERTAIN: return CG_SESSION_STORAGE_UNCERTAIN;
    default: return CG_SESSION_INVALID;
  }
}

static cg_offline_session_result meter_result(cg_usage_meter_result result) {
  switch (result) {
    case CG_METER_OK: return CG_SESSION_OK;
    case CG_METER_FULL: return CG_SESSION_FULL;
    case CG_METER_BUSY: return CG_SESSION_BUSY;
    case CG_METER_STORAGE_UNCERTAIN: return CG_SESSION_STORAGE_UNCERTAIN;
    case CG_METER_BAD_RECEIPT: return CG_SESSION_BAD_RECEIPT;
    default: return CG_SESSION_INVALID;
  }
}

cg_offline_session_result cg_offline_session_authorize(
    cg_offline_session *session, const uint8_t *pin, size_t pin_len,
    uint32_t duration_minutes, const uint8_t random_bytes[16], int64_t now_ms,
    cg_offline_pin_allocate allocate, cg_offline_pin_free release) {
  if (!session || !session->ready) return CG_SESSION_INVALID;
  return override_result(cg_offline_override_request(&session->override, pin, pin_len,
                          duration_minutes, random_bytes, now_ms, allocate, release));
}

cg_offline_session_result cg_offline_session_reserve(cg_offline_session *session, int64_t now_ms) {
  if (!session || !session->ready) return CG_SESSION_INVALID;
  if (!cg_offline_override_active(&session->override, now_ms)) {
    cg_usage_meter_stop(&session->meter);
    return CG_SESSION_LOCKED;
  }
  return meter_result(cg_usage_meter_reserve(&session->meter, now_ms));
}

int cg_offline_session_permitted(cg_offline_session *session, int64_t now_ms) {
  if (!session || !session->ready) return 0;
  if (!cg_offline_override_active(&session->override, now_ms)) {
    cg_usage_meter_stop(&session->meter);
    return 0;
  }
  return cg_usage_meter_permitted(&session->meter, now_ms);
}

int64_t cg_offline_session_deadline(const cg_offline_session *session) {
  if (!session || !session->ready || !session->override.active || !session->meter.permit)
    return -1;
  return session->override.deadline_ms < session->meter.deadline_ms ?
         session->override.deadline_ms : session->meter.deadline_ms;
}

void cg_offline_session_stop(cg_offline_session *session) {
  if (session) cg_usage_meter_stop(&session->meter);
}

cg_offline_session_result cg_offline_session_seal(cg_offline_session *session,
                                                  const uint8_t random_bytes[16]) {
  if (!session || !session->ready) return CG_SESSION_INVALID;
  return meter_result(cg_usage_meter_seal(&session->meter, random_bytes));
}

int cg_offline_session_body(cg_offline_session *session, char *buf, int buflen) {
  if (!session || !session->ready) {
    if (buf && buflen > 0) buf[0] = '\0';
    return -1;
  }
  return cg_usage_meter_body(&session->meter, buf, buflen);
}

cg_offline_session_result cg_offline_session_ack(cg_offline_session *session,
                                                 const char *raw, size_t raw_len,
                                                 const char *key_hex,
                                                 const char *nonce, const char *ts) {
  if (!session || !session->ready) return CG_SESSION_INVALID;
  return meter_result(cg_usage_meter_ack(&session->meter, raw, raw_len, key_hex, nonce, ts));
}

int cg_offline_session_override_body(const cg_offline_session *session, uint32_t index,
                                     char *buf, int buflen) {
  if (!session || !session->ready || index >= CG_OFFLINE_OVERRIDE_MAX_RECORDS ||
      index >= session->snapshot.overrides.record_count) {
    if (buf && buflen > 0) buf[0] = '\0';
    return -1;
  }
  const cg_offline_override_record *record = &session->snapshot.overrides.records[index];
  return cg_proto_build_offline_override(record->override_id, record->duration_minutes, buf, buflen);
}

cg_offline_session_result cg_offline_session_override_receipt(
    const cg_offline_session *session, uint32_t index, const char *raw, size_t raw_len,
    const char *key_hex, const char *nonce, const char *ts) {
  if (!session || !session->ready || index >= CG_OFFLINE_OVERRIDE_MAX_RECORDS ||
      index >= session->snapshot.overrides.record_count || !raw || !key_hex || !nonce || !ts)
    return CG_SESSION_INVALID;
  char request[96], response[256];
  if (cg_offline_session_override_body(session, index, request, sizeof(request)) < 0 ||
      cg_http_parse_signed_response(raw, raw_len, response, sizeof(response), key_hex,
                                    "POST", OVERRIDE_PATH, request, nonce, ts) != 200 ||
      !cg_proto_parse_offline_override_receipt(response,
          session->snapshot.overrides.records[index].override_id)) return CG_SESSION_BAD_RECEIPT;
  return CG_SESSION_OK;
}
