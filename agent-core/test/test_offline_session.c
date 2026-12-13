#include "cg_offline_session.h"
#include "cg_test.h"

#include <stdlib.h>

typedef struct {
  cg_offline_session_snapshot disk;
  int fail_before;
  int fail_after;
} test_store;

static int commit(void *context, const cg_offline_session_snapshot *snapshot) {
  test_store *store = context;
  if (store->fail_before) return -1;
  store->disk = *snapshot;
  return store->fail_after ? -1 : 0;
}

static int allocate(uint8_t **memory, size_t bytes) {
  *memory = malloc(bytes);
  return *memory ? 0 : -1;
}

static void release(uint8_t *memory, size_t bytes) {
  (void)bytes;
  free(memory);
}

void run_offline_session_tests(const cg_offline_pin_record *record) {
  const uint8_t pin[] = "4242";
  uint8_t id[16] = {1, 2, 3};
  const char *key = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
  const char *response =
      "HTTP/1.1 200 OK\r\nContent-Length: 73\r\n"
      "X-CG-Response-Sig: 9fd7863468bc29838bae86f225e52e4cf546e626ab09d46405decc2dbeb79d11\r\n"
      "\r\n{\"overrideId\":\"01020300-0000-4000-8000-000000000000\",\"status\":\"retained\"}";
  const char *wrong_id =
      "HTTP/1.1 200 OK\r\nContent-Length: 73\r\n"
      "X-CG-Response-Sig: 94390d6baf5ff1f669500158cdb12848228e264e104ecc867da2b6faaade146b\r\n"
      "\r\n{\"overrideId\":\"02020300-0000-4000-8000-000000000000\",\"status\":\"retained\"}";
  test_store store = {0};
  cg_offline_session session;
  char body[96];
  store.disk.overrides.pin = *record;
  CHECK_INT(cg_offline_session_open(&session, &store.disk, 0, commit, &store), CG_SESSION_OK);
  CHECK_INT(cg_offline_session_reserve(&session, 1), CG_SESSION_LOCKED);
  CHECK(!cg_offline_session_permitted(&session, 1));
  CHECK_INT(cg_offline_session_authorize(&session, (const uint8_t *)"1111", 4, 15, id, 100,
                                          allocate, release), CG_SESSION_BAD_PIN);
  CHECK_INT(store.disk.overrides.attempts, 1);
  CHECK_INT(cg_offline_session_authorize(&session, pin, 4, 15, id, 100, allocate, release),
            CG_SESSION_OK);
  CHECK_INT(store.disk.overrides.record_count, 1);
  CHECK(cg_offline_session_override_body(&session, 0, body, sizeof(body)) > 0);
  CHECK_STR(body, "{\"overrideId\":\"01020300-0000-4000-8000-000000000000\",\"durationMinutes\":15}");
  CHECK_INT(cg_offline_session_override_body(&session, 1, body, sizeof(body)), -1);
  CHECK_STR(body, "");
  CHECK_INT(cg_offline_session_override_receipt(&session, 0, response, strlen(response),
                                                 key, "wrong", "1700000000000"),
            CG_SESSION_BAD_RECEIPT);
  CHECK_INT(cg_offline_session_override_receipt(&session, 0, wrong_id, strlen(wrong_id),
                                                 key, "n1", "1700000000000"),
            CG_SESSION_BAD_RECEIPT);
  CHECK_INT(cg_offline_session_override_receipt(&session, 0, response, strlen(response) - 1,
                                                 key, "n1", "1700000000000"),
            CG_SESSION_BAD_RECEIPT);
  CHECK_INT(cg_offline_session_override_receipt(&session, 1, response, strlen(response),
                                                 key, "n1", "1700000000000"),
            CG_SESSION_INVALID);
  CHECK_INT(cg_offline_session_override_receipt(&session, 0, response, strlen(response),
                                                 key, "n1", "1700000000000"), CG_SESSION_OK);
  CHECK_INT(store.disk.overrides.record_count, 1);
  CHECK_INT(store.disk.usage.reserved_minutes, 0);
  CHECK(!cg_offline_session_permitted(&session, 100));
  CHECK_INT(cg_offline_session_reserve(&session, 100), CG_SESSION_OK);
  CHECK_INT(store.disk.usage.reserved_minutes, 1);
  CHECK_INT(cg_offline_session_deadline(&session), 60100);
  CHECK(cg_offline_session_permitted(&session, 60099));
  CHECK(!cg_offline_session_permitted(&session, 60100));
  CHECK_INT(cg_offline_session_reserve(&session, 900000), CG_SESSION_OK);
  CHECK_INT(cg_offline_session_deadline(&session), 900100);
  CHECK(cg_offline_session_permitted(&session, 900099));
  CHECK(!cg_offline_session_permitted(&session, 900100));
  CHECK_INT(cg_offline_session_reserve(&session, 900101), CG_SESSION_LOCKED);
  CHECK_INT(store.disk.usage.reserved_minutes, 2);

  CHECK_INT(cg_offline_session_open(&session, &store.disk, 0, commit, &store), CG_SESSION_OK);
  CHECK(!cg_offline_session_permitted(&session, 0));
  CHECK(cg_offline_session_override_body(&session, 0, body, sizeof(body)) > 0);
  CHECK_STR(body, "{\"overrideId\":\"01020300-0000-4000-8000-000000000000\",\"durationMinutes\":15}");
  id[0]++;
  CHECK_INT(cg_offline_session_authorize(&session, pin, 4, 30, id, 1, allocate, release),
            CG_SESSION_OK);
  CHECK_INT(store.disk.overrides.record_count, 2);
  CHECK_INT(store.disk.usage.reserved_minutes, 2);
  store.fail_before = 1;
  CHECK_INT(cg_offline_session_reserve(&session, 2), CG_SESSION_STORAGE_UNCERTAIN);
  CHECK(!cg_offline_session_permitted(&session, 2));
  CHECK_INT(cg_offline_session_override_body(&session, 0, body, sizeof(body)), -1);
  CHECK_STR(body, "");
  CHECK_INT(store.disk.usage.reserved_minutes, 2);
  store.fail_before = 0;
  CHECK_INT(cg_offline_session_open(&session, &store.disk, 0, commit, &store), CG_SESSION_OK);
  id[0]++;
  CHECK_INT(cg_offline_session_authorize(&session, pin, 4, 60, id, 1, allocate, release),
            CG_SESSION_OK);
  store.fail_after = 1;
  CHECK_INT(cg_offline_session_reserve(&session, 2), CG_SESSION_STORAGE_UNCERTAIN);
  CHECK(!cg_offline_session_permitted(&session, 2));
  CHECK_INT(store.disk.usage.reserved_minutes, 3);
  CHECK_INT(store.disk.overrides.record_count, 3);
  store.fail_after = 0;
  CHECK_INT(cg_offline_session_open(&session, &store.disk, 0, commit, &store), CG_SESSION_OK);
  CHECK(!cg_offline_session_permitted(&session, 0));
  CHECK_INT(store.disk.usage.reserved_minutes, 3);
  store.disk.usage.reserved_minutes = 1440;
  CHECK_INT(cg_offline_session_open(&session, &store.disk, 0, commit, &store), CG_SESSION_OK);
  id[0]++;
  CHECK_INT(cg_offline_session_authorize(&session, pin, 4, 120, id, 1, allocate, release),
            CG_SESSION_OK);
  CHECK_INT(cg_offline_session_reserve(&session, 2), CG_SESSION_FULL);
  CHECK(!cg_offline_session_permitted(&session, 2));
}
