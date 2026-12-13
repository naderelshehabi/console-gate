/* Emulator-only title; do not copy it to a console. */
#include <xsdk/kernel.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "cg_offline_pin.h"
#include "cg_offline_override.h"
#include "cg_offline_session.h"
#include "cg_session_journal.h"

void xsdk_start(void);

static int heap_fallback_used;

typedef struct {
  uint8_t pages[2][CG_JOURNAL_PAGE_BYTES];
  int present[2];
  uint64_t anchor;
  int fail_after_write;
} journal_memory;

static int read_slot(void *context, unsigned slot, uint8_t *page) {
  journal_memory *memory = context;
  if (!memory->present[slot]) return 1;
  memcpy(page, memory->pages[slot], CG_JOURNAL_PAGE_BYTES);
  return 0;
}

static int write_slot(void *context, unsigned slot, const uint8_t *page) {
  journal_memory *memory = context;
  memcpy(memory->pages[slot], page, CG_JOURNAL_PAGE_BYTES);
  memory->present[slot] = 1;
  return memory->fail_after_write ? -1 : 0;
}

static int read_anchor(void *context, uint64_t *anchor) {
  *anchor = ((journal_memory *)context)->anchor;
  return 0;
}

static int advance_anchor(void *context, uint64_t expected, uint64_t next) {
  journal_memory *memory = context;
  if (memory->anchor != expected || next != expected + 1) return -1;
  memory->anchor = next;
  return 0;
}

typedef struct {
  cg_offline_session_snapshot disk;
  int fail;
} session_memory;

static int save_session(void *context, const cg_offline_session_snapshot *snapshot) {
  session_memory *memory = context;
  if (memory->fail) return -1;
  memory->disk = *snapshot;
  return 0;
}

static int save_memory(void *context, const cg_offline_override_snapshot *snapshot) {
  *(cg_offline_override_snapshot *)context = *snapshot;
  return 0;
}

void *__wrap_malloc(size_t bytes) {
  (void)bytes;
  heap_fallback_used = 1;
  return NULL;
}

void __wrap_free(void *memory) {
  (void)memory;
  heap_fallback_used = 1;
}

static int allocate(uint8_t **memory, size_t bytes) {
  if (bytes != CG_OFFLINE_PIN_MEMORY_KIB * 1024u) {
    *memory = NULL;
    return -1;
  }
  *memory = MmAllocatePhysicalMemoryEx(0, (uint32_t)bytes, PAGE_READWRITE, 0, UINT32_MAX, 0);
  return *memory ? 0 : -1;
}

static void release(uint8_t *memory, size_t bytes) {
  (void)bytes;
  MmFreePhysicalMemory(0, memory);
}

void xsdk_start(void) {
  const uint8_t salt[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  const uint8_t expected[32] = {
    0x59, 0x34, 0x48, 0xb1, 0x6d, 0xf7, 0x27, 0x64,
    0x80, 0x3a, 0x26, 0xbf, 0xd8, 0x62, 0x39, 0x42,
    0x50, 0x1d, 0xd5, 0x79, 0xb4, 0x1b, 0x73, 0xa0,
    0x3d, 0xdf, 0xd8, 0x03, 0xa5, 0x24, 0xc6, 0xab
  };
  cg_offline_pin_record record;
  DbgPrint("CG_XENIA_PIN_START\n");
  if (cg_offline_pin_create(&record, (const uint8_t *)"4242", 4, salt, allocate, release) ==
          CG_OFFLINE_PIN_MATCH &&
      memcmp(record.hash, expected, sizeof(expected)) == 0 &&
      cg_offline_pin_verify(&record, (const uint8_t *)"4242", 4, allocate, release) ==
          CG_OFFLINE_PIN_MATCH &&
      cg_offline_pin_verify(&record, (const uint8_t *)"4243", 4, allocate, release) ==
          CG_OFFLINE_PIN_NO_MATCH &&
      !heap_fallback_used) {
    DbgPrint("CG_XENIA_PIN_PASS\n");
  } else {
    DbgPrint("CG_XENIA_PIN_FAIL\n");
    ExTerminateThread(1);
    return;
  }
  cg_offline_override_snapshot memory;
  cg_offline_override state;
  uint8_t id[16] = {1, 2, 3};
  memset(&memory, 0, sizeof(memory));
  memory.pin = record;
  if (cg_offline_override_open(&state, &memory, 0, save_memory, &memory) == CG_OVERRIDE_OK &&
      cg_offline_override_request(&state, (const uint8_t *)"1234", 4, 15, id, 100,
                                  allocate, release) == CG_OVERRIDE_BAD_PIN &&
      memory.attempts == 1 &&
      cg_offline_override_open(&state, &memory, 0, save_memory, &memory) == CG_OVERRIDE_OK &&
      cg_offline_override_request(&state, (const uint8_t *)"4242", 4, 15, id, 100,
                                  allocate, release) == CG_OVERRIDE_OK &&
      memory.record_count == 1 && memory.records[0].duration_minutes == 15 &&
      cg_offline_override_active(&state, 101) &&
      !cg_offline_override_active(&state, 900100) &&
      cg_offline_override_open(&state, &memory, 0, save_memory, &memory) == CG_OVERRIDE_OK &&
      !cg_offline_override_active(&state, 101) &&
      cg_offline_override_request(&state, (const uint8_t *)"4242", 4, 15, id, 101,
                                  allocate, release) == CG_OVERRIDE_INVALID &&
      !heap_fallback_used) {
    DbgPrint("CG_XENIA_OVERRIDE_MEMORY_PASS\n");
  } else {
    DbgPrint("CG_XENIA_OVERRIDE_MEMORY_FAIL\n");
  }
  session_memory saved;
  cg_offline_session session;
  uint8_t session_id[16] = {4, 5, 6};
  uint8_t report_id[16] = {7, 8, 9};
  char usage[96];
  memset(&saved, 0, sizeof(saved));
  saved.disk.overrides.pin = record;
  if (cg_offline_session_open(&session, &saved.disk, 0, save_session, &saved) == CG_SESSION_OK &&
      cg_offline_session_reserve(&session, 0) == CG_SESSION_LOCKED &&
      cg_offline_session_authorize(&session, (const uint8_t *)"4242", 4, 15, session_id, 0,
                                   allocate, release) == CG_SESSION_OK &&
      !cg_offline_session_permitted(&session, 0) &&
      cg_offline_session_reserve(&session, 0) == CG_SESSION_OK &&
      cg_offline_session_permitted(&session, 59999) &&
      !cg_offline_session_permitted(&session, 60000) &&
      cg_offline_session_open(&session, &saved.disk, 0, save_session, &saved) == CG_SESSION_OK &&
      !cg_offline_session_permitted(&session, 0) &&
      saved.disk.usage.reserved_minutes == 1 && saved.disk.overrides.record_count == 1) {
    session_id[0]++;
    if (cg_offline_session_authorize(&session, (const uint8_t *)"4242", 4, 30, session_id, 1,
                                     allocate, release) == CG_SESSION_OK &&
        cg_offline_session_reserve(&session, 1) == CG_SESSION_OK &&
        cg_offline_session_seal(&session, report_id) == CG_SESSION_OK &&
        cg_offline_session_body(&session, usage, sizeof(usage)) > 0 &&
        saved.disk.overrides.record_count == 2 && saved.disk.usage.report.minutes == 2) {
      saved.fail = 1;
      if (cg_offline_session_reserve(&session, 60001) == CG_SESSION_STORAGE_UNCERTAIN &&
          !cg_offline_session_permitted(&session, 60001)) {
        DbgPrint("CG_XENIA_SESSION_MEMORY_PASS\n");
      } else {
        DbgPrint("CG_XENIA_SESSION_MEMORY_FAIL\n");
      }
    } else {
      DbgPrint("CG_XENIA_SESSION_MEMORY_FAIL\n");
    }
  } else {
    DbgPrint("CG_XENIA_SESSION_MEMORY_FAIL\n");
  }
  static journal_memory journal_store;
  static cg_journal journal;
  static cg_offline_session journal_session;
  cg_offline_session_snapshot initial;
  const cg_journal_io io = {read_slot, write_slot, read_anchor, advance_anchor};
  const uint8_t key[32] = {1, 2, 3};
  uint8_t journal_id[16] = {10, 11, 12};
  memset(&initial, 0, sizeof(initial));
  initial.overrides.pin = record;
  if (cg_session_journal_create(&journal, &journal_session, &io, &journal_store, key, 0,
                                &initial) == CG_JOURNAL_OK &&
      cg_offline_session_authorize(&journal_session, (const uint8_t *)"4242", 4, 15,
                                   journal_id, 0, allocate, release) == CG_SESSION_OK &&
      cg_offline_session_reserve(&journal_session, 0) == CG_SESSION_OK &&
      cg_offline_session_seal(&journal_session, report_id) == CG_SESSION_OK &&
      cg_session_journal_open(&journal, &journal_session, &io, &journal_store, key, 0) ==
          CG_JOURNAL_OK &&
      !cg_offline_session_permitted(&journal_session, 0) &&
      journal_session.snapshot.overrides.record_count == 1 &&
      journal_session.snapshot.usage.report.minutes == 1) {
    journal_id[0]++;
    if (cg_offline_session_authorize(&journal_session, (const uint8_t *)"4242", 4, 30,
                                     journal_id, 1, allocate, release) == CG_SESSION_OK) {
      journal_store.fail_after_write = 1;
      if (cg_offline_session_reserve(&journal_session, 2) == CG_SESSION_STORAGE_UNCERTAIN &&
          !cg_offline_session_permitted(&journal_session, 2)) {
        journal_store.fail_after_write = 0;
        if (cg_session_journal_open(&journal, &journal_session, &io, &journal_store, key, 0) ==
                CG_JOURNAL_OK &&
            journal_session.snapshot.usage.reserved_minutes == 1 &&
            journal_session.snapshot.usage.report.minutes == 1 &&
            !cg_offline_session_permitted(&journal_session, 0)) {
          journal_store.pages[0][50] ^= 1;
          if (cg_session_journal_open(&journal, &journal_session, &io, &journal_store, key, 0) ==
                  CG_JOURNAL_CORRUPT && !cg_offline_session_permitted(&journal_session, 0)) {
            DbgPrint("CG_XENIA_SESSION_JOURNAL_PASS\n");
            ExTerminateThread(0);
            return;
          }
        }
      }
    }
  }
  DbgPrint("CG_XENIA_SESSION_JOURNAL_FAIL\n");
  ExTerminateThread(0);
}
