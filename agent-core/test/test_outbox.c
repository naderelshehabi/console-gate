#include "cg_test.h"
#include "cg_outbox.h"

typedef struct {
  cg_outbox_snapshot disk;
  int fail_before;
  int fail_after;
  int commits;
} test_store;

static int commit(void *context, const cg_outbox_snapshot *snapshot) {
  test_store *store = context;
  store->commits++;
  if (store->fail_before) return -1;
  store->disk = *snapshot;
  return store->fail_after ? -1 : 0;
}

void run_outbox_tests(void) {
  const uint8_t random_id[16] = {
    0xc0, 0xd1, 0x34, 0x99, 0x7f, 0x10, 0x07, 0xa5,
    0x1d, 0x0b, 0xae, 0xe1, 0x80, 0xe9, 0x13, 0xc4
  };
  const char *key = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
  const char *response =
      "HTTP/1.1 200 OK\r\nContent-Length: 73\r\n"
      "X-CG-Response-Sig: 0e8721ac4cc05597188f6b51057dbe9f246f6f25c4efdd5faf5c23c48c22ce0f\r\n"
      "\r\n{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"status\":\"unresolved\"}";
  const char *wrong_report =
      "HTTP/1.1 200 OK\r\nContent-Length: 73\r\n"
      "X-CG-Response-Sig: 9090dd2d91a14573cae7e79afc51a7de3b2626fbb5527a31da5ff2819de96c59\r\n"
      "\r\n{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c5\",\"status\":\"unresolved\"}";
  test_store store = {0};
  cg_outbox outbox;
  char body[96];
  CHECK_INT(cg_outbox_open(&outbox, &store.disk, commit, &store), CG_OUTBOX_OK);
  CHECK_INT(cg_outbox_body(&outbox, body, sizeof(body)), -1);
  CHECK_INT(cg_outbox_prepare(&outbox, random_id, 5), CG_OUTBOX_OK);
  CHECK_INT(store.disk.minutes, 5);
  CHECK_INT(cg_outbox_prepare(&outbox, random_id, 5), CG_OUTBOX_FULL);
  CHECK(cg_outbox_body(&outbox, body, sizeof(body)) > 0);
  CHECK_STR(body, "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"minutes\":5}");

  /* Restart and retry retain exactly the same ID and body. */
  memset(&outbox, 0, sizeof(outbox));
  CHECK_INT(cg_outbox_open(&outbox, &store.disk, commit, &store), CG_OUTBOX_OK);
  CHECK(cg_outbox_body(&outbox, body, sizeof(body)) > 0);
  CHECK_STR(body, "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"minutes\":5}");
  CHECK_INT(cg_outbox_ack(&outbox, response, strlen(response), key, "other", "1700000000000"),
            CG_OUTBOX_BAD_RECEIPT);
  CHECK_INT(cg_outbox_ack(&outbox, response, strlen(response) - 1, key, "n1", "1700000000000"),
            CG_OUTBOX_BAD_RECEIPT);
  CHECK_INT(cg_outbox_ack(&outbox, wrong_report, strlen(wrong_report), key, "n1", "1700000000000"),
            CG_OUTBOX_BAD_RECEIPT);
  CHECK_INT(store.disk.minutes, 5);

  /* A failed removal may have committed; both restart outcomes are safe only
   * after the Hub's authenticated receipt has itself been made durable. */
  store.fail_before = 1;
  CHECK_INT(cg_outbox_ack(&outbox, response, strlen(response), key, "n1", "1700000000000"),
            CG_OUTBOX_STORAGE_UNCERTAIN);
  CHECK_INT(cg_outbox_body(&outbox, body, sizeof(body)), -1);
  CHECK_INT(store.disk.minutes, 5);
  store.fail_before = 0;
  CHECK_INT(cg_outbox_open(&outbox, &store.disk, commit, &store), CG_OUTBOX_OK);
  store.fail_after = 1;
  CHECK_INT(cg_outbox_ack(&outbox, response, strlen(response), key, "n1", "1700000000000"),
            CG_OUTBOX_STORAGE_UNCERTAIN);
  CHECK_INT(store.disk.minutes, 0);
  CHECK_INT(cg_outbox_body(&outbox, body, sizeof(body)), -1);
  store.fail_after = 0;
  CHECK_INT(cg_outbox_open(&outbox, &store.disk, commit, &store), CG_OUTBOX_OK);
  CHECK_INT(cg_outbox_prepare(&outbox, random_id, 5), CG_OUTBOX_OK);
  CHECK_INT(cg_outbox_ack(&outbox, response, strlen(response), key, "n1", "1700000000000"),
            CG_OUTBOX_OK);
  CHECK_INT(store.disk.minutes, 0);

  /* Failure while creating a report must never expose an uncommitted body. */
  store.fail_before = 1;
  CHECK_INT(cg_outbox_prepare(&outbox, random_id, 5), CG_OUTBOX_STORAGE_UNCERTAIN);
  CHECK_INT(cg_outbox_body(&outbox, body, sizeof(body)), -1);
  CHECK_INT(store.disk.minutes, 0);
  store.fail_before = 0;
  CHECK_INT(cg_outbox_open(&outbox, &store.disk, commit, &store), CG_OUTBOX_OK);
  store.fail_after = 1;
  CHECK_INT(cg_outbox_prepare(&outbox, random_id, 5), CG_OUTBOX_STORAGE_UNCERTAIN);
  CHECK_INT(cg_outbox_body(&outbox, body, sizeof(body)), -1);
  CHECK_INT(store.disk.minutes, 5);
  store.fail_after = 0;
  CHECK_INT(cg_outbox_open(&outbox, &store.disk, commit, &store), CG_OUTBOX_OK);
  CHECK(cg_outbox_body(&outbox, body, sizeof(body)) > 0);

  cg_outbox_snapshot corrupt = store.disk;
  memset(corrupt.report_id, 'x', sizeof(corrupt.report_id));
  CHECK_INT(cg_outbox_open(&outbox, &corrupt, commit, &store), CG_OUTBOX_INVALID);
  CHECK_INT(cg_outbox_body(&outbox, body, sizeof(body)), -1);
  corrupt = store.disk;
  corrupt.minutes = 1441;
  CHECK_INT(cg_outbox_open(&outbox, &corrupt, commit, &store), CG_OUTBOX_INVALID);
}
