#include "cg_journal.h"
#include "cg_hmac.h"

#include <string.h>

enum { HEADER_BYTES = 20, TAG_OFFSET = HEADER_BYTES + CG_JOURNAL_MAX_PAYLOAD };
static const uint8_t magic[8] = {'C', 'G', 'J', 'N', 'L', '0', '1', 0};

static void put32(uint8_t *out, uint32_t value) {
  for (int i = 3; i >= 0; --i) { out[i] = (uint8_t)value; value >>= 8; }
}

static uint32_t get32(const uint8_t *in) {
  uint32_t value = 0;
  for (int i = 0; i < 4; ++i) value = (value << 8) | in[i];
  return value;
}

static void put64(uint8_t *out, uint64_t value) {
  for (int i = 7; i >= 0; --i) { out[i] = (uint8_t)value; value >>= 8; }
}

static uint64_t get64(const uint8_t *in) {
  uint64_t value = 0;
  for (int i = 0; i < 8; ++i) value = (value << 8) | in[i];
  return value;
}

static int valid_io(const cg_journal_io *io) {
  return io && io->read_slot && io->write_slot && io->read_anchor && io->advance_anchor;
}

static void encode(uint8_t page[CG_JOURNAL_PAGE_BYTES], const uint8_t key[32],
                   uint64_t generation, const uint8_t *payload, size_t payload_len) {
  memset(page, 0, CG_JOURNAL_PAGE_BYTES);
  memcpy(page, magic, sizeof(magic));
  put64(page + 8, generation);
  put32(page + 16, (uint32_t)payload_len);
  if (payload_len) memcpy(page + HEADER_BYTES, payload, payload_len);
  cg_hmac_sha256(key, 32, page, TAG_OFFSET, page + TAG_OFFSET);
}

static int decode(const uint8_t page[CG_JOURNAL_PAGE_BYTES], const uint8_t key[32],
                  uint64_t *generation, size_t *payload_len) {
  uint8_t tag[32];
  volatile uint8_t difference = 0;
  size_t len, i;
  if (memcmp(page, magic, sizeof(magic)) != 0) return 0;
  *generation = get64(page + 8);
  len = get32(page + 16);
  if (!*generation || len > CG_JOURNAL_MAX_PAYLOAD) return 0;
  cg_hmac_sha256(key, 32, page, TAG_OFFSET, tag);
  for (i = 0; i < sizeof(tag); ++i) difference |= tag[i] ^ page[TAG_OFFSET + i];
  if (difference) return 0;
  for (i = len; i < CG_JOURNAL_MAX_PAYLOAD; ++i) {
    if (page[HEADER_BYTES + i] != 0) return 0;
  }
  *payload_len = len;
  return 1;
}

static void setup(cg_journal *journal, const cg_journal_io *io, void *context,
                  const uint8_t key[32]) {
  journal->io = *io;
  journal->context = context;
  memcpy(journal->key, key, sizeof(journal->key));
}

cg_journal_result cg_journal_open(cg_journal *journal, const cg_journal_io *io,
                                  void *context, const uint8_t key[32]) {
  uint8_t pages[2][CG_JOURNAL_PAGE_BYTES];
  uint8_t saved_key[32];
  cg_journal_io saved_io;
  uint64_t generation[2], anchor, high, low;
  size_t lengths[2];
  int result[2];
  unsigned latest;
  if (!journal) return CG_JOURNAL_INVALID;
  if (!io || !key) {
    memset(journal, 0, sizeof(*journal));
    return CG_JOURNAL_INVALID;
  }
  saved_io = *io;
  memcpy(saved_key, key, sizeof(saved_key));
  memset(journal, 0, sizeof(*journal));
  io = &saved_io;
  key = saved_key;
  if (!valid_io(io)) return CG_JOURNAL_INVALID;
  result[0] = io->read_slot(context, 0, pages[0]);
  result[1] = io->read_slot(context, 1, pages[1]);
  if (result[0] < 0 || result[1] < 0 || io->read_anchor(context, &anchor) != 0)
    return CG_JOURNAL_IO;
  if (result[0] == 1 && result[1] == 1)
    return anchor == 0 ? CG_JOURNAL_EMPTY : CG_JOURNAL_ROLLBACK;
  if (result[0] != 0 || result[1] != 0 ||
      !decode(pages[0], key, &generation[0], &lengths[0]) ||
      !decode(pages[1], key, &generation[1], &lengths[1]))
    return CG_JOURNAL_CORRUPT;
  latest = generation[1] > generation[0] ? 1u : 0u;
  high = generation[latest];
  low = generation[1u - latest];
  if (high - low > 1 ||
      (high == low && memcmp(pages[0], pages[1], CG_JOURNAL_PAGE_BYTES) != 0))
    return CG_JOURNAL_CORRUPT;
  if (high < anchor) return CG_JOURNAL_ROLLBACK;
  if (high > anchor && high - anchor != 1) return CG_JOURNAL_CORRUPT;
  if (high > anchor && io->advance_anchor(context, anchor, high) != 0)
    return CG_JOURNAL_UNCERTAIN;
  setup(journal, io, context, key);
  journal->generations[0] = generation[0];
  journal->generations[1] = generation[1];
  memcpy(journal->tags[0], pages[0] + TAG_OFFSET, 32);
  memcpy(journal->tags[1], pages[1] + TAG_OFFSET, 32);
  journal->generation = high;
  journal->payload_len = lengths[latest];
  memcpy(journal->payload, pages[latest] + HEADER_BYTES, journal->payload_len);
  journal->ready = 1;
  return CG_JOURNAL_OK;
}

cg_journal_result cg_journal_create(cg_journal *journal, const cg_journal_io *io,
                                    void *context, const uint8_t key[32],
                                    const uint8_t *payload, size_t payload_len) {
  uint8_t page[CG_JOURNAL_PAGE_BYTES], scratch[CG_JOURNAL_PAGE_BYTES];
  uint8_t saved_key[32];
  uint8_t saved_payload[CG_JOURNAL_MAX_PAYLOAD];
  cg_journal_io saved_io;
  uint64_t anchor;
  int first, second;
  if (!journal) return CG_JOURNAL_INVALID;
  if (!io || !key || payload_len > CG_JOURNAL_MAX_PAYLOAD ||
      (payload_len && !payload)) {
    memset(journal, 0, sizeof(*journal));
    return CG_JOURNAL_INVALID;
  }
  saved_io = *io;
  memcpy(saved_key, key, sizeof(saved_key));
  if (payload_len) memcpy(saved_payload, payload, payload_len);
  memset(journal, 0, sizeof(*journal));
  io = &saved_io;
  key = saved_key;
  payload = saved_payload;
  if (!valid_io(io)) return CG_JOURNAL_INVALID;
  first = io->read_slot(context, 0, scratch);
  second = io->read_slot(context, 1, scratch);
  if (first < 0 || second < 0 || io->read_anchor(context, &anchor) != 0) return CG_JOURNAL_IO;
  if (first != 1 || second != 1 || anchor != 0) return CG_JOURNAL_EXISTS;
  encode(page, key, 1, payload, payload_len);
  if (io->write_slot(context, 0, page) != 0 ||
      io->write_slot(context, 1, page) != 0 ||
      io->advance_anchor(context, 0, 1) != 0) return CG_JOURNAL_UNCERTAIN;
  setup(journal, io, context, key);
  journal->generation = journal->generations[0] = journal->generations[1] = 1;
  memcpy(journal->tags[0], page + TAG_OFFSET, 32);
  memcpy(journal->tags[1], page + TAG_OFFSET, 32);
  journal->payload_len = payload_len;
  if (payload_len) memcpy(journal->payload, payload, payload_len);
  journal->ready = 1;
  return CG_JOURNAL_OK;
}

static cg_journal_result verify_current(cg_journal *journal) {
  uint8_t page[CG_JOURNAL_PAGE_BYTES];
  uint64_t anchor, generation;
  size_t len;
  unsigned slot;
  int result;
  if (journal->io.read_anchor(journal->context, &anchor) != 0) return CG_JOURNAL_IO;
  if (anchor != journal->generation) return CG_JOURNAL_UNCERTAIN;
  for (slot = 0; slot < 2; ++slot) {
    result = journal->io.read_slot(journal->context, slot, page);
    if (result < 0) return CG_JOURNAL_IO;
    if (result != 0 || !decode(page, journal->key, &generation, &len))
      return CG_JOURNAL_CORRUPT;
    if (generation != journal->generations[slot] ||
        memcmp(page + TAG_OFFSET, journal->tags[slot], 32) != 0)
      return CG_JOURNAL_UNCERTAIN;
  }
  return CG_JOURNAL_OK;
}

cg_journal_result cg_journal_commit(cg_journal *journal, const uint8_t *payload, size_t payload_len) {
  uint8_t page[CG_JOURNAL_PAGE_BYTES];
  uint64_t next;
  unsigned slot;
  cg_journal_result result;
  if (!journal || !journal->ready || payload_len > CG_JOURNAL_MAX_PAYLOAD ||
      (payload_len && !payload) || journal->generation == UINT64_MAX)
    return CG_JOURNAL_INVALID;
  result = verify_current(journal);
  if (result != CG_JOURNAL_OK) {
    journal->ready = 0;
    return result;
  }
  next = journal->generation + 1;
  slot = journal->generations[0] <= journal->generations[1] ? 0u : 1u;
  encode(page, journal->key, next, payload, payload_len);
  if (journal->io.write_slot(journal->context, slot, page) != 0 ||
      journal->io.advance_anchor(journal->context, journal->generation, next) != 0) {
    journal->ready = 0;
    return CG_JOURNAL_UNCERTAIN;
  }
  journal->generations[slot] = next;
  memcpy(journal->tags[slot], page + TAG_OFFSET, 32);
  journal->generation = next;
  journal->payload_len = payload_len;
  if (payload_len) memmove(journal->payload, payload, payload_len);
  journal->ready = 1;
  return CG_JOURNAL_OK;
}

int cg_journal_get(const cg_journal *journal, uint8_t *payload, size_t capacity, size_t *payload_len) {
  if (!journal || !journal->ready || !payload_len || capacity < journal->payload_len ||
      (journal->payload_len && !payload)) return 0;
  if (journal->payload_len) memmove(payload, journal->payload, journal->payload_len);
  *payload_len = journal->payload_len;
  return 1;
}
