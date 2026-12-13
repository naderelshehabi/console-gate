/* Emulator-only file/anchor simulation. Neither files nor anchor are secure. */
#include <xsdk/kernel.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "cg_session_journal.h"

void xsdk_start(void);

static const char *const paths[] = {
  "cache:\\cg-journal-slot0.bin", "cache:\\cg-journal-slot1.bin",
  "cache:\\cg-journal-anchor.bin"
};
static const uint8_t test_key[32] = {1, 2, 3};
static int heap_fallback_used;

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

static NTSTATUS open_file(HANDLE *handle, const char *path, uint32_t access, uint32_t disposition) {
  uint16_t len = (uint16_t)strlen(path);
  const ANSI_STRING name = {len, (uint16_t)(len + 1), path};
  const OBJECT_ATTRIBUTES attributes = {OB_DOS_DEVICES, &name, 0};
  IO_STATUS_BLOCK io;
  return NtCreateFile(handle, access | SYNCHRONIZE, &attributes, &io, NULL,
                      FILE_ATTRIBUTE_NORMAL, 0, disposition,
                      FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
}

static int read_file(const char *path, uint8_t *bytes, uint32_t size) {
  uint8_t buffer[CG_JOURNAL_PAGE_BYTES + 1];
  IO_STATUS_BLOCK io;
  HANDLE file;
  NTSTATUS status, close_status;
  if (size > CG_JOURNAL_PAGE_BYTES) return -1;
  status = open_file(&file, path, GENERIC_READ, FILE_OPEN);
  if (status == STATUS_OBJECT_NAME_NOT_FOUND) return 1;
  if (status < 0) return -1;
  status = NtReadFile(file, 0, NULL, NULL, &io, buffer, size + 1, NULL);
  close_status = NtClose(file);
  if (status < 0 || close_status < 0 || io.information != size) return -1;
  memcpy(bytes, buffer, size);
  return 0;
}

static int write_file(const char *path, const uint8_t *bytes, uint32_t size) {
  IO_STATUS_BLOCK io;
  HANDLE file;
  NTSTATUS status = open_file(&file, path, GENERIC_WRITE, FILE_OVERWRITE_IF);
  NTSTATUS close_status;
  if (status < 0) return -1;
  status = NtWriteFile(file, 0, NULL, NULL, &io, bytes, size, NULL);
  if (status >= 0 && io.information != size) status = STATUS_IO_DEVICE_ERROR;
  if (status >= 0) status = NtFlushBuffersFile(file, &io);
  close_status = NtClose(file);
  return status < 0 || close_status < 0 ? -1 : 0;
}

static int read_slot(void *context, unsigned slot, uint8_t *page) {
  (void)context;
  return read_file(paths[slot], page, CG_JOURNAL_PAGE_BYTES);
}

static int write_slot(void *context, unsigned slot, const uint8_t *page) {
  (void)context;
  return write_file(paths[slot], page, CG_JOURNAL_PAGE_BYTES);
}

static int read_anchor(void *context, uint64_t *value) {
  uint8_t bytes[8];
  int result, i;
  (void)context;
  result = read_file(paths[2], bytes, sizeof(bytes));
  if (result < 0) return -1;
  *value = 0;
  if (result == 0) {
    for (i = 0; i < 8; ++i) *value = (*value << 8) | bytes[i];
  }
  return 0;
}

static int advance_anchor(void *context, uint64_t expected, uint64_t next) {
  uint8_t bytes[8];
  uint64_t current, value = next;
  int i;
  if (read_anchor(context, &current) != 0 || current != expected || next != expected + 1)
    return -1;
  for (i = 7; i >= 0; --i) { bytes[i] = (uint8_t)value; value >>= 8; }
  return write_file(paths[2], bytes, sizeof(bytes));
}

void xsdk_start(void) {
  const uint8_t salt[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  const uint8_t digest[32] = {
    0x59, 0x34, 0x48, 0xb1, 0x6d, 0xf7, 0x27, 0x64,
    0x80, 0x3a, 0x26, 0xbf, 0xd8, 0x62, 0x39, 0x42,
    0x50, 0x1d, 0xd5, 0x79, 0xb4, 0x1b, 0x73, 0xa0,
    0x3d, 0xdf, 0xd8, 0x03, 0xa5, 0x24, 0xc6, 0xab
  };
  const cg_journal_io io = {read_slot, write_slot, read_anchor, advance_anchor};
  static cg_journal journal;
  static cg_offline_session session;
  cg_offline_session_snapshot initial;
  uint8_t id[16] = {1, 2, 3}, report_id[16] = {4, 5, 6};
  cg_journal_result result = cg_session_journal_open(&journal, &session, &io, NULL, test_key, 0);
  if (result == CG_JOURNAL_EMPTY) {
    memset(&initial, 0, sizeof(initial));
    initial.overrides.pin.version = CG_OFFLINE_PIN_VERSION;
    memcpy(initial.overrides.pin.salt, salt, sizeof(salt));
    memcpy(initial.overrides.pin.hash, digest, sizeof(digest));
    if (cg_session_journal_create(&journal, &session, &io, NULL, test_key, 0, &initial) ==
            CG_JOURNAL_OK &&
        cg_offline_session_authorize(&session, (const uint8_t *)"4242", 4, 15, id, 0,
                                     allocate, release) == CG_SESSION_OK &&
        cg_offline_session_reserve(&session, 0) == CG_SESSION_OK &&
        cg_offline_session_seal(&session, report_id) == CG_SESSION_OK && !heap_fallback_used) {
      DbgPrint("CG_XENIA_JOURNAL_STORAGE_WRITE_PASS\n");
    } else {
      DbgPrint("CG_XENIA_JOURNAL_STORAGE_WRITE_FAIL\n");
    }
  } else if (result == CG_JOURNAL_OK) {
    id[0]++;
    if (!cg_offline_session_permitted(&session, 0) &&
        session.snapshot.overrides.record_count == 1 &&
        session.snapshot.usage.report.minutes == 1 &&
        cg_offline_session_authorize(&session, (const uint8_t *)"4242", 4, 30, id, 1,
                                     allocate, release) == CG_SESSION_OK &&
        cg_offline_session_reserve(&session, 1) == CG_SESSION_OK &&
        session.snapshot.usage.reserved_minutes == 1 && !heap_fallback_used) {
      DbgPrint("CG_XENIA_JOURNAL_STORAGE_RESTART_PASS\n");
    } else {
      DbgPrint("CG_XENIA_JOURNAL_STORAGE_RESTART_FAIL\n");
    }
  } else if (result == CG_JOURNAL_ROLLBACK) {
    DbgPrint("CG_XENIA_JOURNAL_STORAGE_ROLLBACK_REJECTED\n");
  } else if (result == CG_JOURNAL_CORRUPT) {
    DbgPrint("CG_XENIA_JOURNAL_STORAGE_TAMPER_REJECTED\n");
  } else {
    DbgPrint("CG_XENIA_JOURNAL_STORAGE_OPEN_FAIL result=%d\n", (int)result);
  }
  ExTerminateThread(0);
}
