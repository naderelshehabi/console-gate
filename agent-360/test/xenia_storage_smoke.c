/* Emulator-only I/O experiment. This is not a durable storage backend. */
#include <xsdk/kernel.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "cg_hmac.h"
#include "cg_offline_override.h"

void xsdk_start(void);

typedef struct {
  cg_offline_override_snapshot snapshot;
  uint8_t tag[32];
} test_record;

static const uint8_t test_key[32] = {1, 2, 3};
static const char file_path[] = "cache:\\cg-xenia-storage-test.bin";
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

static NTSTATUS open_file(HANDLE *handle, uint32_t access, uint32_t disposition) {
  const ANSI_STRING name = {sizeof(file_path) - 1, sizeof(file_path), file_path};
  const OBJECT_ATTRIBUTES attributes = {OB_DOS_DEVICES, &name, 0};
  IO_STATUS_BLOCK io;
  return NtCreateFile(handle, access | SYNCHRONIZE, &attributes, &io, NULL,
                      FILE_ATTRIBUTE_NORMAL, 0, disposition,
                      FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
}

static int save_test_only(void *context, const cg_offline_override_snapshot *snapshot) {
  test_record record;
  IO_STATUS_BLOCK io;
  HANDLE file;
  NTSTATUS status, close_status;
  (void)context;
  memset(&record, 0, sizeof(record));
  record.snapshot = *snapshot;
  cg_hmac_sha256(test_key, sizeof(test_key), (const uint8_t *)&record.snapshot,
                 sizeof(record.snapshot), record.tag);
  status = open_file(&file, GENERIC_WRITE, FILE_OVERWRITE_IF);
  if (status < 0) return -1;
  status = NtWriteFile(file, 0, NULL, NULL, &io, &record, sizeof(record), NULL);
  if (status >= 0 && io.information != sizeof(record)) status = STATUS_IO_DEVICE_ERROR;
  if (status >= 0) status = NtFlushBuffersFile(file, &io);
  close_status = NtClose(file);
  return status < 0 || close_status < 0 ? -1 : 0;
}

void xsdk_start(void) {
  const uint8_t salt[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  const uint8_t digest[32] = {
    0x59, 0x34, 0x48, 0xb1, 0x6d, 0xf7, 0x27, 0x64,
    0x80, 0x3a, 0x26, 0xbf, 0xd8, 0x62, 0x39, 0x42,
    0x50, 0x1d, 0xd5, 0x79, 0xb4, 0x1b, 0x73, 0xa0,
    0x3d, 0xdf, 0xd8, 0x03, 0xa5, 0x24, 0xc6, 0xab
  };
  const uint8_t id[16] = {1, 2, 3};
  cg_offline_override_snapshot snapshot;
  cg_offline_override state;
  IO_STATUS_BLOCK io;
  HANDLE file;
  NTSTATUS status = open_file(&file, GENERIC_READ, FILE_OPEN);
  if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.pin.version = CG_OFFLINE_PIN_VERSION;
    memcpy(snapshot.pin.salt, salt, sizeof(salt));
    memcpy(snapshot.pin.hash, digest, sizeof(digest));
    if (cg_offline_override_open(&state, &snapshot, 0, save_test_only, NULL) == CG_OVERRIDE_OK &&
        cg_offline_override_request(&state, (const uint8_t *)"4242", 4, 15, id, 100,
                                    allocate, release) == CG_OVERRIDE_OK &&
        cg_offline_override_active(&state, 101) && !heap_fallback_used) {
      DbgPrint("CG_XENIA_STORAGE_WRITE_PASS\n");
    } else {
      DbgPrint("CG_XENIA_STORAGE_WRITE_FAIL\n");
    }
  } else if (status >= 0) {
    uint8_t bytes[sizeof(test_record) + 1], tag[32];
    test_record record;
    volatile uint8_t difference = 0;
    size_t i;
    status = NtReadFile(file, 0, NULL, NULL, &io, bytes, sizeof(bytes), NULL);
    NTSTATUS close_status = NtClose(file);
    if (status < 0 || close_status < 0 || io.information != sizeof(record)) {
      DbgPrint("CG_XENIA_STORAGE_TAMPER_REJECTED\n");
    } else {
      memcpy(&record, bytes, sizeof(record));
      cg_hmac_sha256(test_key, sizeof(test_key), (const uint8_t *)&record.snapshot,
                     sizeof(record.snapshot), tag);
      for (i = 0; i < sizeof(tag); ++i) difference |= tag[i] ^ record.tag[i];
      if (difference) {
        DbgPrint("CG_XENIA_STORAGE_TAMPER_REJECTED\n");
      } else if (cg_offline_override_open(&state, &record.snapshot, 0, save_test_only, NULL) ==
                     CG_OVERRIDE_OK &&
                 state.snapshot.record_count == 1 &&
                 state.snapshot.records[0].duration_minutes == 15 &&
                 !cg_offline_override_active(&state, 101) &&
                 cg_offline_override_request(&state, (const uint8_t *)"4242", 4, 15, id, 101,
                                             allocate, release) == CG_OVERRIDE_INVALID) {
        DbgPrint("CG_XENIA_STORAGE_RESTART_PASS\n");
      } else {
        DbgPrint("CG_XENIA_STORAGE_RESTART_FAIL\n");
      }
    }
  } else {
    DbgPrint("CG_XENIA_STORAGE_OPEN_FAIL status=%08x\n", (unsigned)status);
  }
  ExTerminateThread(0);
}
