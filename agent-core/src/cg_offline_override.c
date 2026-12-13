#include "cg_offline_override.h"
#include "cg_proto.h"

#include <limits.h>
#include <string.h>

static int valid_duration(uint32_t minutes) {
  return minutes == 15 || minutes == 30 || minutes == 60 || minutes == 120;
}

cg_offline_override_result cg_offline_override_open(
    cg_offline_override *state, const cg_offline_override_snapshot *snapshot,
    int64_t now_ms, cg_offline_override_commit commit, void *context) {
  cg_offline_override_snapshot saved;
  uint32_t i, j;
  if (!state) return CG_OVERRIDE_INVALID;
  if (snapshot) saved = *snapshot;
  memset(state, 0, sizeof(*state));
  if (!snapshot || !commit || now_ms < 0 || saved.pin.version != CG_OFFLINE_PIN_VERSION ||
      saved.attempts > CG_OFFLINE_OVERRIDE_MAX_ATTEMPTS ||
      saved.record_count > CG_OFFLINE_OVERRIDE_MAX_RECORDS)
    return CG_OVERRIDE_INVALID;
  for (i = 0; i < saved.record_count; i++) {
    if (!valid_duration(saved.records[i].duration_minutes) ||
        !cg_proto_usage_id_valid(saved.records[i].override_id)) return CG_OVERRIDE_INVALID;
    for (j = 0; j < i; j++) {
      if (strcmp(saved.records[i].override_id, saved.records[j].override_id) == 0)
        return CG_OVERRIDE_INVALID;
    }
  }
  state->snapshot = saved;
  state->commit = commit;
  state->context = context;
  state->last_ms = now_ms;
  state->cooldown_start_ms = now_ms;
  state->ready = 1;
  return CG_OVERRIDE_OK;
}

static cg_offline_override_result save(cg_offline_override *state,
                                       const cg_offline_override_snapshot *snapshot) {
  if (state->commit(state->context, snapshot) != 0) {
    state->ready = 0;
    state->active = 0;
    return CG_OVERRIDE_STORAGE_UNCERTAIN;
  }
  state->snapshot = *snapshot;
  return CG_OVERRIDE_OK;
}

cg_offline_override_result cg_offline_override_request(
    cg_offline_override *state, const uint8_t *pin, size_t pin_len,
    uint32_t duration_minutes, const uint8_t random_bytes[16], int64_t now_ms,
    cg_offline_pin_allocate allocate, cg_offline_pin_free release) {
  cg_offline_override_snapshot next;
  cg_offline_pin_result pin_result;
  cg_offline_override_result result;
  char override_id[37];
  int64_t duration_ms;
  uint32_t i;
  if (!state || !state->ready || !pin || !random_bytes || !allocate || !release ||
      !valid_duration(duration_minutes) || now_ms < 0)
    return CG_OVERRIDE_INVALID;
  duration_ms = (int64_t)duration_minutes * 60000;
  if (now_ms > INT64_MAX - duration_ms) return CG_OVERRIDE_INVALID;
  if (now_ms < state->last_ms) {
    state->ready = 0;
    state->active = 0;
    return CG_OVERRIDE_INVALID;
  }
  state->last_ms = now_ms;
  if (state->active && now_ms < state->deadline_ms) return CG_OVERRIDE_BUSY;
  state->active = 0;
  if (state->snapshot.record_count == CG_OFFLINE_OVERRIDE_MAX_RECORDS) return CG_OVERRIDE_FULL;
  if (!cg_proto_usage_id(random_bytes, override_id)) return CG_OVERRIDE_INVALID;
  for (i = 0; i < state->snapshot.record_count; i++) {
    if (strcmp(state->snapshot.records[i].override_id, override_id) == 0)
      return CG_OVERRIDE_INVALID;
  }
  if (state->snapshot.attempts >= CG_OFFLINE_OVERRIDE_MAX_ATTEMPTS) {
    if (now_ms - state->cooldown_start_ms < CG_OFFLINE_OVERRIDE_COOLDOWN_MS)
      return CG_OVERRIDE_ATTEMPTS_EXHAUSTED;
    next = state->snapshot;
    next.attempts = 0;
    result = save(state, &next);
    if (result != CG_OVERRIDE_OK) return result;
  }
  next = state->snapshot;
  next.attempts++;
  result = save(state, &next);
  if (result != CG_OVERRIDE_OK) return result;
  if (next.attempts == CG_OFFLINE_OVERRIDE_MAX_ATTEMPTS) state->cooldown_start_ms = now_ms;
  pin_result = cg_offline_pin_verify(&next.pin, pin, pin_len, allocate, release);
  if (pin_result == CG_OFFLINE_PIN_NO_MATCH || pin_result == CG_OFFLINE_PIN_INVALID)
    return CG_OVERRIDE_BAD_PIN;
  if (pin_result != CG_OFFLINE_PIN_MATCH) return CG_OVERRIDE_KDF_ERROR;
  memcpy(next.records[next.record_count].override_id, override_id, sizeof(override_id));
  next.records[next.record_count].duration_minutes = duration_minutes;
  next.record_count++;
  next.attempts = 0;
  result = save(state, &next);
  if (result != CG_OVERRIDE_OK) return result;
  state->last_ms = now_ms;
  state->deadline_ms = now_ms + duration_ms;
  state->active = 1;
  return CG_OVERRIDE_OK;
}

int cg_offline_override_active(cg_offline_override *state, int64_t now_ms) {
  if (!state || !state->ready || !state->active) return 0;
  if (now_ms < state->last_ms || now_ms >= state->deadline_ms) {
    state->active = 0;
    return 0;
  }
  state->last_ms = now_ms;
  return 1;
}
