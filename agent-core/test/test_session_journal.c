#include "cg_session_journal.h"
#include "cg_test.h"

#include <stdlib.h>

typedef struct {
  uint8_t pages[2][CG_JOURNAL_PAGE_BYTES];
  int present[2];
  uint64_t anchor;
  int fail_after_write;
} test_store;

static int read_slot(void *context, unsigned slot, uint8_t *page) {
  test_store *store = context;
  if (!store->present[slot]) return 1;
  memcpy(page, store->pages[slot], CG_JOURNAL_PAGE_BYTES);
  return 0;
}

static int write_slot(void *context, unsigned slot, const uint8_t *page) {
  test_store *store = context;
  memcpy(store->pages[slot], page, CG_JOURNAL_PAGE_BYTES);
  store->present[slot] = 1;
  return store->fail_after_write ? -1 : 0;
}

static int read_anchor(void *context, uint64_t *value) {
  *value = ((test_store *)context)->anchor;
  return 0;
}

static int advance_anchor(void *context, uint64_t expected, uint64_t next) {
  test_store *store = context;
  if (store->anchor != expected || next != expected + 1) return -1;
  store->anchor = next;
  return 0;
}

static int allocate(uint8_t **memory, size_t bytes) {
  *memory = malloc(bytes);
  return *memory ? 0 : -1;
}

static void release(uint8_t *memory, size_t bytes) {
  (void)bytes;
  free(memory);
}

void run_session_journal_tests(const cg_offline_pin_record *record) {
  const cg_journal_io io = {read_slot, write_slot, read_anchor, advance_anchor};
  const uint8_t key[32] = {1, 2, 3};
  uint8_t id[16] = {1, 2, 3}, report_id[16] = {4, 5, 6};
  uint8_t payload[CG_JOURNAL_MAX_PAYLOAD];
  size_t payload_len;
  test_store store = {0}, previous;
  cg_journal journal;
  cg_offline_session session;
  cg_offline_session_snapshot initial = {0};
  initial.overrides.pin = *record;
  CHECK_INT(cg_session_journal_create(&journal, &session, &io, &store, key, 0, &initial),
            CG_JOURNAL_OK);
  CHECK_INT(cg_offline_session_authorize(&session, (const uint8_t *)"1111", 4, 15, id, 0,
                                          allocate, release), CG_SESSION_BAD_PIN);
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_OK);
  CHECK_INT(session.snapshot.overrides.attempts, 1);
  CHECK_INT(cg_offline_session_authorize(&session, (const uint8_t *)"4242", 4, 15, id, 1,
                                          allocate, release), CG_SESSION_OK);
  CHECK_INT(cg_offline_session_reserve(&session, 1), CG_SESSION_OK);
  CHECK_INT(cg_session_journal_open(NULL, &session, &io, &store, key, 2), CG_JOURNAL_INVALID);
  CHECK(!cg_offline_session_permitted(&session, 2));
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_OK);
  id[0]++;
  CHECK_INT(cg_offline_session_authorize(&session, (const uint8_t *)"4242", 4, 15, id, 1,
                                          allocate, release), CG_SESSION_OK);
  CHECK_INT(cg_offline_session_seal(&session, report_id), CG_SESSION_OK);
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_OK);
  CHECK(!cg_offline_session_permitted(&session, 0));
  CHECK_INT(session.snapshot.overrides.record_count, 2);
  CHECK_INT(session.snapshot.usage.report.minutes, 1);
  CHECK_INT(session.snapshot.usage.reserved_minutes, 0);
  id[0]++;
  CHECK_INT(cg_offline_session_authorize(&session, (const uint8_t *)"4242", 4, 30, id, 1,
                                          allocate, release), CG_SESSION_OK);
  previous = store;
  store.fail_after_write = 1;
  CHECK_INT(cg_offline_session_reserve(&session, 2), CG_SESSION_STORAGE_UNCERTAIN);
  CHECK(!cg_offline_session_permitted(&session, 2));
  store.fail_after_write = 0;
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_OK);
  CHECK(!cg_offline_session_permitted(&session, 0));
  CHECK_INT(session.snapshot.usage.reserved_minutes, 1);
  CHECK_INT(session.snapshot.usage.report.minutes, 1);
  CHECK_INT(session.snapshot.overrides.record_count, 3);
  memcpy(store.pages, previous.pages, sizeof(store.pages));
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_ROLLBACK);
  CHECK(!cg_offline_session_permitted(&session, 0));

  store = previous;
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_OK);
  CHECK(cg_journal_get(&journal, payload, sizeof(payload), &payload_len));
  payload[3] ^= 1;
  CHECK_INT(cg_journal_commit(&journal, payload, payload_len), CG_JOURNAL_OK);
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_CORRUPT);
  CHECK(!cg_offline_session_permitted(&session, 0));
  CHECK(!journal.ready);

  store = previous;
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_OK);
  CHECK(cg_journal_get(&journal, payload, sizeof(payload), &payload_len));
  payload[63] = 9;
  CHECK_INT(cg_journal_commit(&journal, payload, payload_len), CG_JOURNAL_OK);
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_CORRUPT);

  store = previous;
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_OK);
  CHECK(cg_journal_get(&journal, payload, sizeof(payload), &payload_len));
  payload[384] = 0xff;
  CHECK_INT(cg_journal_commit(&journal, payload, payload_len), CG_JOURNAL_OK);
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_CORRUPT);

  store = previous;
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_OK);
  CHECK(cg_journal_get(&journal, payload, sizeof(payload), &payload_len));
  memcpy(payload + 104, payload + 64, 36);
  CHECK_INT(cg_journal_commit(&journal, payload, payload_len), CG_JOURNAL_OK);
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_CORRUPT);

  store = previous;
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_OK);
  CHECK(cg_journal_get(&journal, payload, sizeof(payload), &payload_len));
  payload[184] = 1;
  CHECK_INT(cg_journal_commit(&journal, payload, payload_len), CG_JOURNAL_OK);
  CHECK_INT(cg_session_journal_open(&journal, &session, &io, &store, key, 0), CG_JOURNAL_CORRUPT);
}
