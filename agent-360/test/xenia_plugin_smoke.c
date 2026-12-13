/* Emulator-only test plugin. Do not copy it to a console. */
#include <xsdk/kernel.h>
#include <xsdk/plugin.h>
#include <string.h>

#include "cg_proto.h"
#include "cg_enforce.h"
#include "cg_outbox.h"
#include "cg_usage_meter.h"

static int save_memory(void *context, const cg_outbox_snapshot *snapshot) {
  *(cg_outbox_snapshot *)context = *snapshot;
  return 0;
}

static int save_meter(void *context, const cg_usage_meter_snapshot *snapshot) {
  *(cg_usage_meter_snapshot *)context = *snapshot;
  return 0;
}

void plugin_main(HANDLE module) {
  const char response[] = "{\"effective\":{\"state\":\"LOCKED\",\"enforcement\":\"hard\"}}";
  cg_poll_response parsed;
  (void)module;
  if (cg_proto_parse_poll(response, &parsed) && strcmp(parsed.state, "LOCKED") == 0) {
    DbgPrint("CG_XENIA_PLUGIN_PARSE_PASS\n");
  } else {
    DbgPrint("CG_XENIA_PLUGIN_PARSE_FAIL\n");
  }
  const uint8_t random_id[16] = {
    0xc0, 0xd1, 0x34, 0x99, 0x7f, 0x10, 0x07, 0xa5,
    0x1d, 0x0b, 0xae, 0xe1, 0x80, 0xe9, 0x13, 0xc4
  };
  cg_outbox_snapshot memory = {{0}, 0};
  cg_outbox outbox;
  char usage[96];
  if (cg_outbox_open(&outbox, &memory, save_memory, &memory) == CG_OUTBOX_OK &&
      cg_outbox_prepare(&outbox, random_id, 5) == CG_OUTBOX_OK &&
      cg_outbox_prepare(&outbox, random_id, 5) == CG_OUTBOX_FULL &&
      cg_outbox_body(&outbox, usage, sizeof(usage)) > 0 &&
      strcmp(usage, "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"minutes\":5}") == 0 &&
      memory.minutes == 5 &&
      cg_enforce_action("LOCKED", "hard", 1) == CG_ACT_FORCE_CLOSE) {
    DbgPrint("CG_XENIA_PLUGIN_OUTBOX_PASS\n");
  } else {
    DbgPrint("CG_XENIA_PLUGIN_OUTBOX_FAIL\n");
  }
  cg_usage_meter_snapshot meter_memory = {0};
  cg_usage_meter meter;
  if (cg_usage_meter_open(&meter, &meter_memory, 0, save_meter, &meter_memory) == CG_METER_OK &&
      cg_usage_meter_reserve(&meter, 0) == CG_METER_OK &&
      cg_usage_meter_permitted(&meter, 59999) &&
      !cg_usage_meter_permitted(&meter, 60000) &&
      cg_usage_meter_seal(&meter, random_id) == CG_METER_OK &&
      cg_usage_meter_reserve(&meter, 60000) == CG_METER_OK &&
      meter_memory.reserved_minutes == 1 && meter_memory.report.minutes == 1 &&
      cg_usage_meter_open(&meter, &meter_memory, 0, save_meter, &meter_memory) == CG_METER_OK &&
      !cg_usage_meter_permitted(&meter, 0)) {
    DbgPrint("CG_XENIA_PLUGIN_METER_PASS\n");
  } else {
    DbgPrint("CG_XENIA_PLUGIN_METER_FAIL\n");
  }
}
