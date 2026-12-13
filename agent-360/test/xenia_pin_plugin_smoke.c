/* Emulator-only plugin. Do not copy it to a console. */
#include <xsdk/kernel.h>
#include <xsdk/plugin.h>
#include <stdint.h>
#include <stddef.h>

#include "cg_offline_pin.h"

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

void plugin_main(HANDLE module) {
  const cg_offline_pin_record record = {
    CG_OFFLINE_PIN_VERSION,
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {0x59, 0x34, 0x48, 0xb1, 0x6d, 0xf7, 0x27, 0x64,
     0x80, 0x3a, 0x26, 0xbf, 0xd8, 0x62, 0x39, 0x42,
     0x50, 0x1d, 0xd5, 0x79, 0xb4, 0x1b, 0x73, 0xa0,
     0x3d, 0xdf, 0xd8, 0x03, 0xa5, 0x24, 0xc6, 0xab}
  };
  (void)module;
  DbgPrint("CG_XENIA_PLUGIN_PIN_START\n");
  if (cg_offline_pin_verify(&record, (const uint8_t *)"4242", 4, allocate, release) ==
          CG_OFFLINE_PIN_MATCH && !heap_fallback_used) {
    DbgPrint("CG_XENIA_PLUGIN_PIN_PASS\n");
  } else {
    DbgPrint("CG_XENIA_PLUGIN_PIN_FAIL\n");
  }
}
