#include "cg_session_journal.h"

#include <string.h>

enum {
  ID_BYTES = 36,
  RECORD_BYTES = ID_BYTES + 4,
  SNAPSHOT_BYTES = 4 + 4 + CG_OFFLINE_PIN_SALT_BYTES + CG_OFFLINE_PIN_HASH_BYTES +
                   4 + 4 + CG_OFFLINE_OVERRIDE_MAX_RECORDS * RECORD_BYTES + 4 + 4 + ID_BYTES
};
typedef char snapshot_fits_journal[(SNAPSHOT_BYTES <= CG_JOURNAL_MAX_PAYLOAD) ? 1 : -1];
typedef char snapshot_v1_dimensions[(CG_OFFLINE_PIN_SALT_BYTES == 16 &&
    CG_OFFLINE_PIN_HASH_BYTES == 32 && CG_OFFLINE_OVERRIDE_MAX_RECORDS == 8) ? 1 : -1];
static const uint8_t magic[4] = {'C', 'G', 'S', '1'};

static void put32(uint8_t **out, uint32_t value) {
  (*out)[0] = (uint8_t)(value >> 24);
  (*out)[1] = (uint8_t)(value >> 16);
  (*out)[2] = (uint8_t)(value >> 8);
  (*out)[3] = (uint8_t)value;
  *out += 4;
}

static uint32_t get32(const uint8_t **in) {
  uint32_t value = ((uint32_t)(*in)[0] << 24) | ((uint32_t)(*in)[1] << 16) |
                   ((uint32_t)(*in)[2] << 8) | (*in)[3];
  *in += 4;
  return value;
}

static int unused_commit(void *context, const cg_offline_session_snapshot *snapshot) {
  (void)context;
  (void)snapshot;
  return -1;
}

static int encode(uint8_t bytes[SNAPSHOT_BYTES], const cg_offline_session_snapshot *snapshot) {
  cg_offline_session check;
  uint8_t *p = bytes;
  uint32_t i;
  if (!snapshot || cg_offline_session_open(&check, snapshot, 0, unused_commit, NULL) !=
                       CG_SESSION_OK)
    return 0;
  memset(bytes, 0, SNAPSHOT_BYTES);
  memcpy(p, magic, sizeof(magic)); p += sizeof(magic);
  put32(&p, snapshot->overrides.pin.version);
  memcpy(p, snapshot->overrides.pin.salt, CG_OFFLINE_PIN_SALT_BYTES);
  p += CG_OFFLINE_PIN_SALT_BYTES;
  memcpy(p, snapshot->overrides.pin.hash, CG_OFFLINE_PIN_HASH_BYTES);
  p += CG_OFFLINE_PIN_HASH_BYTES;
  put32(&p, snapshot->overrides.attempts);
  put32(&p, snapshot->overrides.record_count);
  for (i = 0; i < CG_OFFLINE_OVERRIDE_MAX_RECORDS; ++i) {
    if (i < snapshot->overrides.record_count) {
      memcpy(p, snapshot->overrides.records[i].override_id, ID_BYTES);
      p += ID_BYTES;
      put32(&p, snapshot->overrides.records[i].duration_minutes);
    } else {
      p += RECORD_BYTES;
    }
  }
  put32(&p, (uint32_t)snapshot->usage.reserved_minutes);
  put32(&p, (uint32_t)snapshot->usage.report.minutes);
  if (snapshot->usage.report.minutes) memcpy(p, snapshot->usage.report.report_id, ID_BYTES);
  return 1;
}

static int decode(cg_offline_session_snapshot *snapshot, const uint8_t bytes[SNAPSHOT_BYTES]) {
  const uint8_t *p = bytes;
  uint8_t canonical[SNAPSHOT_BYTES];
  uint32_t i, reserved, minutes;
  if (memcmp(p, magic, sizeof(magic)) != 0) return 0;
  p += sizeof(magic);
  memset(snapshot, 0, sizeof(*snapshot));
  snapshot->overrides.pin.version = get32(&p);
  memcpy(snapshot->overrides.pin.salt, p, CG_OFFLINE_PIN_SALT_BYTES);
  p += CG_OFFLINE_PIN_SALT_BYTES;
  memcpy(snapshot->overrides.pin.hash, p, CG_OFFLINE_PIN_HASH_BYTES);
  p += CG_OFFLINE_PIN_HASH_BYTES;
  snapshot->overrides.attempts = get32(&p);
  snapshot->overrides.record_count = get32(&p);
  if (snapshot->overrides.record_count > CG_OFFLINE_OVERRIDE_MAX_RECORDS) return 0;
  for (i = 0; i < CG_OFFLINE_OVERRIDE_MAX_RECORDS; ++i) {
    memcpy(snapshot->overrides.records[i].override_id, p, ID_BYTES); p += ID_BYTES;
    snapshot->overrides.records[i].duration_minutes = get32(&p);
  }
  reserved = get32(&p);
  minutes = get32(&p);
  if (reserved > 1440 || minutes > 1440) return 0;
  snapshot->usage.reserved_minutes = (int)reserved;
  snapshot->usage.report.minutes = (int)minutes;
  memcpy(snapshot->usage.report.report_id, p, ID_BYTES);
  return encode(canonical, snapshot) && memcmp(canonical, bytes, SNAPSHOT_BYTES) == 0;
}

static int commit_snapshot(void *context, const cg_offline_session_snapshot *snapshot) {
  uint8_t bytes[SNAPSHOT_BYTES];
  return encode(bytes, snapshot) &&
         cg_journal_commit(context, bytes, sizeof(bytes)) == CG_JOURNAL_OK ? 0 : -1;
}

cg_journal_result cg_session_journal_open(cg_journal *journal, cg_offline_session *session,
    const cg_journal_io *io, void *context, const uint8_t key[32], int64_t now_ms) {
  uint8_t bytes[SNAPSHOT_BYTES];
  cg_offline_session_snapshot snapshot;
  cg_journal_result result;
  size_t len;
  if (!session) return CG_JOURNAL_INVALID;
  memset(session, 0, sizeof(*session));
  if (!journal || now_ms < 0) return CG_JOURNAL_INVALID;
  result = cg_journal_open(journal, io, context, key);
  if (result != CG_JOURNAL_OK) return result;
  if (!cg_journal_get(journal, bytes, sizeof(bytes), &len) || len != sizeof(bytes) ||
      !decode(&snapshot, bytes) ||
      cg_offline_session_open(session, &snapshot, now_ms, commit_snapshot, journal) !=
          CG_SESSION_OK) {
    journal->ready = 0;
    return CG_JOURNAL_CORRUPT;
  }
  return CG_JOURNAL_OK;
}

cg_journal_result cg_session_journal_create(cg_journal *journal, cg_offline_session *session,
    const cg_journal_io *io, void *context, const uint8_t key[32], int64_t now_ms,
    const cg_offline_session_snapshot *initial) {
  uint8_t bytes[SNAPSHOT_BYTES];
  cg_offline_session_snapshot saved;
  cg_journal_result result;
  if (!session) return CG_JOURNAL_INVALID;
  if (initial) saved = *initial;
  memset(session, 0, sizeof(*session));
  if (!journal || !initial || now_ms < 0 || !encode(bytes, &saved)) return CG_JOURNAL_INVALID;
  result = cg_journal_create(journal, io, context, key, bytes, sizeof(bytes));
  if (result != CG_JOURNAL_OK) return result;
  return cg_offline_session_open(session, &saved, now_ms, commit_snapshot, journal) ==
                 CG_SESSION_OK ? CG_JOURNAL_OK : CG_JOURNAL_INVALID;
}
