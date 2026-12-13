#include "cg_journal.h"
#include "cg_test.h"

typedef struct {
  uint8_t pages[2][CG_JOURNAL_PAGE_BYTES];
  int present[2];
  uint64_t anchor;
  int write_mode;
  int anchor_mode;
} test_store;

static int read_slot(void *context, unsigned slot, uint8_t page[CG_JOURNAL_PAGE_BYTES]) {
  test_store *store = context;
  if (!store->present[slot]) return 1;
  memcpy(page, store->pages[slot], CG_JOURNAL_PAGE_BYTES);
  return 0;
}

static int write_slot(void *context, unsigned slot, const uint8_t page[CG_JOURNAL_PAGE_BYTES]) {
  test_store *store = context;
  if (store->write_mode == 1) return -1;
  if (store->write_mode == 3) {
    memcpy(store->pages[slot], page, CG_JOURNAL_PAGE_BYTES / 2);
    store->present[slot] = 1;
    return -1;
  }
  memcpy(store->pages[slot], page, CG_JOURNAL_PAGE_BYTES);
  store->present[slot] = 1;
  return store->write_mode == 2 ? -1 : 0;
}

static int read_anchor(void *context, uint64_t *anchor) {
  *anchor = ((test_store *)context)->anchor;
  return 0;
}

static int advance_anchor(void *context, uint64_t expected, uint64_t next) {
  test_store *store = context;
  if (store->anchor_mode == 1 || store->anchor != expected || next != expected + 1) return -1;
  store->anchor = next;
  return store->anchor_mode == 2 ? -1 : 0;
}

static int value_is(const cg_journal *journal, const char *expected) {
  uint8_t value[32];
  size_t len;
  return cg_journal_get(journal, value, sizeof(value), &len) &&
         len == strlen(expected) && memcmp(value, expected, len) == 0;
}

void run_journal_tests(void) {
  const cg_journal_io io = {read_slot, write_slot, read_anchor, advance_anchor};
  const uint8_t key[32] = {1, 2, 3};
  const uint8_t other_key[32] = {1, 2, 4};
  test_store store = {0}, older, other = {0};
  cg_journal journal, stale;
  uint8_t data[32];
  size_t len;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_EMPTY);
  CHECK_INT(cg_journal_create(&journal, &io, &store, key, (const uint8_t *)"zero", 4), CG_JOURNAL_OK);
  CHECK_INT(store.anchor, 1);
  CHECK(value_is(&journal, "zero"));
  CHECK_INT(cg_journal_create(&journal, &io, &store, key, NULL, 0), CG_JOURNAL_EXISTS);
  CHECK_INT(cg_journal_open(&journal, &io, &store, other_key), CG_JOURNAL_CORRUPT);
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  CHECK_INT(cg_journal_create(&journal, &io, &other, key, (const uint8_t *)"other", 5),
            CG_JOURNAL_OK);
  memcpy(other.pages[1], store.pages[1], CG_JOURNAL_PAGE_BYTES);
  CHECK_INT(cg_journal_open(&journal, &io, &other, key), CG_JOURNAL_CORRUPT);
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"one", 3), CG_JOURNAL_OK);
  CHECK_INT(store.anchor, 2);
  older = store;
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"two", 3), CG_JOURNAL_OK);
  CHECK_INT(store.anchor, 3);
  CHECK(value_is(&journal, "two"));
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  CHECK(value_is(&journal, "two"));
  CHECK_INT(cg_journal_open(&journal, &journal.io, journal.context, journal.key), CG_JOURNAL_OK);
  CHECK(value_is(&journal, "two"));
  memcpy(store.pages, older.pages, sizeof(store.pages));
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_ROLLBACK);
  CHECK(!cg_journal_get(&journal, data, sizeof(data), &len));
  store = older;
  store.pages[0][50] ^= 1;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_CORRUPT);
  store = older;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  store.pages[0][50] ^= 1;
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"bad", 3), CG_JOURNAL_CORRUPT);
  CHECK(!cg_journal_get(&journal, data, sizeof(data), &len));
  store = older;
  store.present[0] = 0;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_CORRUPT);

  store = older;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  store.write_mode = 1;
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"lost", 4), CG_JOURNAL_UNCERTAIN);
  CHECK(!cg_journal_get(&journal, data, sizeof(data), &len));
  store.write_mode = 0;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  CHECK(value_is(&journal, "one"));
  store.write_mode = 2;
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"maybe", 5), CG_JOURNAL_UNCERTAIN);
  store.write_mode = 0;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  CHECK(value_is(&journal, "maybe"));
  CHECK_INT(store.anchor, 3);
  store.anchor_mode = 1;
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"anchor", 6), CG_JOURNAL_UNCERTAIN);
  store.anchor_mode = 0;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  CHECK(value_is(&journal, "anchor"));
  CHECK_INT(store.anchor, 4);
  store.anchor_mode = 2;
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"advanced", 8), CG_JOURNAL_UNCERTAIN);
  store.anchor_mode = 0;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  CHECK(value_is(&journal, "advanced"));
  CHECK_INT(store.anchor, 5);
  store.write_mode = 3;
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"torn", 4), CG_JOURNAL_UNCERTAIN);
  store.write_mode = 0;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_CORRUPT);

  memset(&store, 0, sizeof(store));
  store.write_mode = 2;
  CHECK_INT(cg_journal_create(&journal, &io, &store, key, NULL, 0), CG_JOURNAL_UNCERTAIN);
  store.write_mode = 0;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_CORRUPT);
  CHECK_INT(cg_journal_create(&journal, &io, &store, key, NULL, 0), CG_JOURNAL_EXISTS);
  memset(&store, 0, sizeof(store));
  store.anchor_mode = 1;
  CHECK_INT(cg_journal_create(&journal, &io, &store, key, (const uint8_t *)"init", 4),
            CG_JOURNAL_UNCERTAIN);
  store.anchor_mode = 0;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_OK);
  CHECK(value_is(&journal, "init"));
  CHECK_INT(store.anchor, 1);
  memset(&store, 0, sizeof(store));
  memcpy(journal.payload, "alias", 5);
  CHECK_INT(cg_journal_create(&journal, &io, &store, key, journal.payload, 5), CG_JOURNAL_OK);
  CHECK(value_is(&journal, "alias"));
  CHECK_INT(cg_journal_open(&stale, &io, &store, key), CG_JOURNAL_OK);
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"new", 3), CG_JOURNAL_OK);
  CHECK_INT(cg_journal_commit(&stale, (const uint8_t *)"stale", 5), CG_JOURNAL_UNCERTAIN);
  CHECK_INT(cg_journal_open(&stale, &io, &store, key), CG_JOURNAL_OK);
  CHECK(value_is(&stale, "new"));
  store.write_mode = 2;
  CHECK_INT(cg_journal_commit(&journal, (const uint8_t *)"pending", 7), CG_JOURNAL_UNCERTAIN);
  store.write_mode = 0;
  CHECK_INT(cg_journal_commit(&stale, (const uint8_t *)"stale", 5), CG_JOURNAL_UNCERTAIN);
  CHECK_INT(cg_journal_open(&stale, &io, &store, key), CG_JOURNAL_OK);
  CHECK(value_is(&stale, "pending"));
  memset(&store, 0, sizeof(store));
  store.anchor = 1;
  CHECK_INT(cg_journal_open(&journal, &io, &store, key), CG_JOURNAL_ROLLBACK);
  CHECK_INT(cg_journal_create(&journal, &io, &store, key, NULL, 0), CG_JOURNAL_EXISTS);
}
