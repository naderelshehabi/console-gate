/* Emulator-only test title. Do not copy it to a console. */
#include <xsdk/kernel.h>
#include <string.h>

#include "cg_proto.h"
#include "cg_sign.h"
#include "cg_http.h"
#include "cg_outbox.h"
#include "cg_usage_meter.h"
#include "cg_enforce.h"

void xsdk_start(void);

static int save_memory(void *context, const cg_outbox_snapshot *snapshot) {
  *(cg_outbox_snapshot *)context = *snapshot;
  return 0;
}

static int save_meter(void *context, const cg_usage_meter_snapshot *snapshot) {
  *(cg_usage_meter_snapshot *)context = *snapshot;
  return 0;
}

void xsdk_start(void) {
  const cg_poll_request request = {3, 1700000000000LL, NULL, "xenia", 1};
  const char expected[] =
      "{\"minutesUsedDelta\":3,\"localUtcGuess\":1700000000000,"
      "\"agentVersion\":\"xenia\",\"isPlaying\":true}";
  const char response[] =
      "{\"authoritative\":{\"utcMs\":1700000000000},"
      "\"effective\":{\"state\":\"LOCKED\",\"enforcement\":\"hard\"}}";
  cg_poll_response parsed;
  int64_t utc;
  char body[256];
  int length = cg_proto_build_poll(&request, body, sizeof(body));
  if (length == (int)strlen(expected) && strcmp(body, expected) == 0 &&
      cg_proto_parse_poll(response, &parsed) &&
      strcmp(parsed.state, "LOCKED") == 0 &&
      parsed.authoritative_utc_ms == 1700000000000LL &&
      cg_proto_parse_time("{\"utcMs\":1700000000000}", &utc) &&
      utc == 1700000000000LL) {
    DbgPrint("CG_XENIA_CODEC_SMOKE_PASS\n");
  } else {
    DbgPrint("CG_XENIA_CODEC_SMOKE_FAIL\n");
  }
  const char key[] = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
  const char mac[] = "99069448a93382c9ae69799ee07c7df82ca8786779950cbcebae007dedb2fbb6";
  const char request_body[] = "{\"minutesUsedDelta\":0}";
  if (cg_verify_response(key, "POST", "/api/v1/agent/poll", request_body,
                         "n1", "1700000000000", 200, "{\"ok\":true}", mac) &&
      !cg_verify_response(key, "POST", "/api/v1/agent/poll", request_body,
                          "n1", "1700000000000", 201, "{\"ok\":true}", mac)) {
    DbgPrint("CG_XENIA_RESPONSE_MAC_PASS\n");
  } else {
    DbgPrint("CG_XENIA_RESPONSE_MAC_FAIL\n");
  }
  const char signed_http[] =
      "HTTP/1.1 200 OK\r\nContent-Length: 11\r\n"
      "X-CG-Response-Sig: 99069448a93382c9ae69799ee07c7df82ca8786779950cbcebae007dedb2fbb6\r\n"
      "\r\n{\"ok\":true}";
  char http[512], http_body[64];
  if (cg_http_build_request(http, sizeof(http), "POST", "/test", "hub", NULL, NULL, NULL, "{}") > 0 &&
      strstr(http, "\r\nContent-Length: 2\r\n\r\n{}") &&
      cg_http_parse_signed_response(signed_http, sizeof(signed_http) - 1, http_body, sizeof(http_body),
                                    key, "POST", "/api/v1/agent/poll", request_body,
                                    "n1", "1700000000000") == 200 &&
      strcmp(http_body, "{\"ok\":true}") == 0) {
    DbgPrint("CG_XENIA_HTTP_AUTH_PASS\n");
  } else {
    DbgPrint("CG_XENIA_HTTP_AUTH_FAIL\n");
  }
  const uint8_t random_id[16] = {
    0xc0, 0xd1, 0x34, 0x99, 0x7f, 0x10, 0x07, 0xa5,
    0x1d, 0x0b, 0xae, 0xe1, 0x80, 0xe9, 0x13, 0xc4
  };
  const char receipt[] =
      "HTTP/1.1 200 OK\r\nContent-Length: 73\r\n"
      "X-CG-Response-Sig: 0e8721ac4cc05597188f6b51057dbe9f246f6f25c4efdd5faf5c23c48c22ce0f\r\n"
      "\r\n{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"status\":\"unresolved\"}";
  cg_outbox_snapshot memory = {{0}, 0};
  cg_outbox box;
  if (cg_outbox_open(&box, &memory, save_memory, &memory) == CG_OUTBOX_OK &&
      cg_outbox_prepare(&box, random_id, 5) == CG_OUTBOX_OK &&
      cg_outbox_prepare(&box, random_id, 5) == CG_OUTBOX_FULL &&
      cg_outbox_open(&box, &memory, save_memory, &memory) == CG_OUTBOX_OK &&
      cg_outbox_body(&box, body, sizeof(body)) > 0 &&
      strcmp(body, "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"minutes\":5}") == 0 &&
      cg_outbox_ack(&box, receipt, sizeof(receipt) - 1, key, "wrong", "1700000000000") == CG_OUTBOX_BAD_RECEIPT &&
      memory.minutes == 5 &&
      cg_outbox_ack(&box, receipt, sizeof(receipt) - 1, key, "n1", "1700000000000") == CG_OUTBOX_OK &&
      memory.minutes == 0) {
    DbgPrint("CG_XENIA_OUTBOX_MEMORY_PASS\n");
  } else {
    DbgPrint("CG_XENIA_OUTBOX_MEMORY_FAIL\n");
  }
  cg_usage_meter_snapshot meter_memory = {0};
  cg_usage_meter meter;
  int meter_ok = cg_usage_meter_open(&meter, &meter_memory, 0, save_meter, &meter_memory) == CG_METER_OK;
  for (int i = 0; i < 5 && meter_ok; ++i) {
    meter_ok = cg_usage_meter_reserve(&meter, i * 60000) == CG_METER_OK &&
               cg_usage_meter_permitted(&meter, i * 60000);
  }
  if (meter_ok && cg_usage_meter_seal(&meter, random_id) == CG_METER_OK &&
      cg_usage_meter_reserve(&meter, 300000) == CG_METER_OK &&
      cg_usage_meter_body(&meter, body, sizeof(body)) > 0 &&
      strcmp(body, "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"minutes\":5}") == 0 &&
      cg_usage_meter_ack(&meter, receipt, sizeof(receipt) - 1, key, "n1", "1700000000000") == CG_METER_OK &&
      meter_memory.reserved_minutes == 1 && meter_memory.report.minutes == 0 &&
      cg_usage_meter_open(&meter, &meter_memory, 0, save_meter, &meter_memory) == CG_METER_OK &&
      !cg_usage_meter_permitted(&meter, 0)) {
    DbgPrint("CG_XENIA_METER_MEMORY_PASS\n");
  } else {
    DbgPrint("CG_XENIA_METER_MEMORY_FAIL\n");
  }
  long thresholds[] = {60, 30, 15, 5};
  cg_warn_state warnings;
  int64_t last = 0, carry = 0;
  cg_warn_init(&warnings, thresholds, 4);
  if (cg_warn_check(&warnings, 3600) == 60 &&
      cg_warn_check(&warnings, 1800) == 30 &&
      cg_warn_check(&warnings, 1800) == -1 &&
      cg_enforce_action("LOCKED", "hard", 1) == CG_ACT_FORCE_CLOSE &&
      cg_enforce_action("LOCKED", "soft", 1) == CG_ACT_NAG &&
      cg_enforce_action("GRACE", "hard", 0) == CG_ACT_LOCK &&
      cg_minutes_delta(30000, &last, &carry) == 0 &&
      cg_minutes_delta(60000, &last, &carry) == 1 && carry == 0) {
    DbgPrint("CG_XENIA_ENFORCEMENT_LOGIC_PASS\n");
  } else {
    DbgPrint("CG_XENIA_ENFORCEMENT_LOGIC_FAIL\n");
  }
  const int64_t plugin_wait = -300000000LL;
  KeDelayExecutionThread(0, 0, &plugin_wait);
  ExTerminateThread(0);
}
