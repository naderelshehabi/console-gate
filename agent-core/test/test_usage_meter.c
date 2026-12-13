#include "cg_test.h"
#include "cg_usage_meter.h"

#include <limits.h>

typedef struct {
  cg_usage_meter_snapshot disk;
  int fail_before;
  int fail_after;
} test_store;

static int commit(void *context, const cg_usage_meter_snapshot *snapshot) {
  test_store *store = context;
  if (store->fail_before) return -1;
  store->disk = *snapshot;
  return store->fail_after ? -1 : 0;
}

void run_usage_meter_tests(void) {
  const uint8_t id[16] = {
    0xc0, 0xd1, 0x34, 0x99, 0x7f, 0x10, 0x07, 0xa5,
    0x1d, 0x0b, 0xae, 0xe1, 0x80, 0xe9, 0x13, 0xc4
  };
  const char *key = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
  const char *response =
      "HTTP/1.1 200 OK\r\nContent-Length: 73\r\n"
      "X-CG-Response-Sig: 0e8721ac4cc05597188f6b51057dbe9f246f6f25c4efdd5faf5c23c48c22ce0f\r\n"
      "\r\n{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"status\":\"unresolved\"}";
  test_store store = {0};
  cg_usage_meter meter;
  char body[96];
  int64_t now = 100;
  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_OK);
  CHECK(!cg_usage_meter_permitted(&meter, 0));
  CHECK_INT(cg_usage_meter_reserve(&meter, now), CG_METER_OK);
  CHECK_INT(store.disk.reserved_minutes, 1);
  CHECK(cg_usage_meter_permitted(&meter, now));
  CHECK_INT(cg_usage_meter_reserve(&meter, now), CG_METER_BUSY);
  CHECK(cg_usage_meter_permitted(&meter, now + 59999));
  CHECK(!cg_usage_meter_permitted(&meter, now + 60000));

  for (int i = 0; i < 4; i++) {
    now += 60000;
    CHECK_INT(cg_usage_meter_reserve(&meter, now), CG_METER_OK);
  }
  CHECK_INT(store.disk.reserved_minutes, 5);
  CHECK_INT(cg_usage_meter_seal(&meter, id), CG_METER_OK);
  CHECK_INT(store.disk.reserved_minutes, 0);
  CHECK_INT(store.disk.report.minutes, 5);
  CHECK(cg_usage_meter_body(&meter, body, sizeof(body)) > 0);
  CHECK_STR(body, "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"minutes\":5}");
  now += 60000;
  CHECK_INT(cg_usage_meter_reserve(&meter, now), CG_METER_OK);
  CHECK_INT(store.disk.reserved_minutes, 1);
  CHECK_INT(cg_usage_meter_seal(&meter, id), CG_METER_FULL);
  CHECK(cg_usage_meter_body(&meter, body, sizeof(body)) > 0);
  CHECK_STR(body, "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"minutes\":5}");
  CHECK_INT(cg_usage_meter_ack(&meter, response, strlen(response), key, "wrong", "1700000000000"),
            CG_METER_BAD_RECEIPT);
  CHECK_INT(store.disk.report.minutes, 5);
  CHECK_INT(cg_usage_meter_ack(&meter, response, strlen(response), key, "n1", "1700000000000"),
            CG_METER_OK);
  CHECK_INT(store.disk.report.minutes, 0);
  CHECK_INT(store.disk.reserved_minutes, 1);

  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_OK);
  CHECK(!cg_usage_meter_permitted(&meter, 0));
  CHECK_INT(cg_usage_meter_reserve(&meter, 1), CG_METER_OK);
  CHECK_INT(store.disk.reserved_minutes, 2);
  cg_usage_meter_stop(&meter);
  CHECK(!cg_usage_meter_permitted(&meter, 2));
  CHECK_INT(cg_usage_meter_reserve(&meter, 2), CG_METER_OK);
  CHECK_INT(store.disk.reserved_minutes, 3);
  CHECK(!cg_usage_meter_permitted(&meter, 1));
  CHECK_INT(cg_usage_meter_reserve(&meter, 3), CG_METER_INVALID);
  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_OK);

  store.fail_before = 1;
  CHECK_INT(cg_usage_meter_reserve(&meter, 1), CG_METER_STORAGE_UNCERTAIN);
  CHECK_INT(store.disk.reserved_minutes, 3);
  CHECK(!cg_usage_meter_permitted(&meter, 1));
  store.fail_before = 0;
  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_OK);
  store.fail_after = 1;
  CHECK_INT(cg_usage_meter_reserve(&meter, 1), CG_METER_STORAGE_UNCERTAIN);
  CHECK_INT(store.disk.reserved_minutes, 4);
  CHECK(!cg_usage_meter_permitted(&meter, 1));
  store.fail_after = 0;
  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_OK);
  store.fail_after = 1;
  CHECK_INT(cg_usage_meter_seal(&meter, id), CG_METER_STORAGE_UNCERTAIN);
  CHECK_INT(store.disk.reserved_minutes, 0);
  CHECK_INT(store.disk.report.minutes, 4);
  CHECK_INT(cg_usage_meter_body(&meter, body, sizeof(body)), -1);
  store.fail_after = 0;
  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_OK);
  CHECK(cg_usage_meter_body(&meter, body, sizeof(body)) > 0);

  store.disk.reserved_minutes = 1440;
  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_OK);
  CHECK_INT(cg_usage_meter_reserve(&meter, 1), CG_METER_FULL);
  CHECK(!cg_usage_meter_permitted(&meter, 1));
  CHECK_INT(cg_usage_meter_seal(&meter, id), CG_METER_FULL);
  store.disk.reserved_minutes = 1441;
  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_INVALID);
  store.disk.reserved_minutes = 0;
  memset(store.disk.report.report_id, 'x', sizeof(store.disk.report.report_id));
  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_INVALID);
  memset(&store.disk, 0, sizeof(store.disk));
  CHECK_INT(cg_usage_meter_open(&meter, &store.disk, 0, commit, &store), CG_METER_OK);
  CHECK_INT(cg_usage_meter_reserve(&meter, INT64_MAX), CG_METER_INVALID);
  CHECK_INT(store.disk.reserved_minutes, 0);
}
