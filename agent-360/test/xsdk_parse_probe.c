#include <xsdk/plugin.h>
#include <stddef.h>

#include "cg_proto.h"
#include "cg_sign.h"
#include "cg_http.h"
#include "cg_outbox.h"
#include "cg_usage_meter.h"
#include "cg_enforce.h"

static int save_probe(void *context, const cg_outbox_snapshot *snapshot) {
  *(cg_outbox_snapshot *)context = *snapshot;
  return 0;
}

static int save_meter(void *context, const cg_usage_meter_snapshot *snapshot) {
  *(cg_usage_meter_snapshot *)context = *snapshot;
  return 0;
}

void plugin_main(HANDLE module) {
  const char response[] = "{\"effective\":{\"state\":\"LOCKED\"}}";
  const char unsigned_response[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}";
  cg_poll_response parsed;
  cg_poll_request request = {0, 1700000000000LL, NULL, "probe", 0};
  char body[128];
  char headers[256];
  char http[512], http_body[128];
  int64_t utc;
  uint8_t random_id[16] = {0};
  cg_outbox_snapshot memory = {{0}, 0};
  cg_outbox outbox;
  cg_usage_meter_snapshot meter_memory = {0};
  cg_usage_meter meter;
  cg_warn_state warning;
  long thresholds[] = {5};
  const char key[] = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
  (void)module;
  if (!cg_proto_parse_poll(response, &parsed)) xsdk_plugin_log("poll parse failed");
  if (!cg_proto_parse_time("{\"utcMs\":1700000000000}", &utc)) xsdk_plugin_log("time parse failed");
  if (cg_proto_build_poll(&request, body, sizeof(body)) < 0) xsdk_plugin_log("poll build failed");
  if (cg_sign_request_headers(key, "POST", "/api/v1/agent/poll", body,
                              "nonce", "1700000000000", headers, sizeof(headers)) < 0)
    xsdk_plugin_log("request signing failed");
  if (cg_verify_response(key, "POST", "/api/v1/agent/poll", body,
                         "nonce", "1700000000000", 200, "{}", "") != 0)
    xsdk_plugin_log("response verification failed");
  if (cg_http_build_request(http, sizeof(http), "POST", "/api/v1/agent/poll", "localhost",
                            NULL, NULL, headers, body) < 0)
    xsdk_plugin_log("HTTP request build failed");
  if (cg_http_parse_signed_response(unsigned_response, sizeof(unsigned_response) - 1,
                                    http_body, sizeof(http_body), key, "POST",
                                    "/api/v1/agent/poll", body, "nonce", "1700000000000") != -1)
    xsdk_plugin_log("unsigned response was accepted");
  if (cg_outbox_open(&outbox, &memory, save_probe, &memory) != CG_OUTBOX_OK ||
      cg_outbox_prepare(&outbox, random_id, 1) != CG_OUTBOX_OK ||
      cg_outbox_body(&outbox, body, sizeof(body)) < 0)
    xsdk_plugin_log("outbox probe failed");
  if (cg_usage_meter_open(&meter, &meter_memory, 0, save_meter, &meter_memory) != CG_METER_OK ||
      cg_usage_meter_reserve(&meter, 0) != CG_METER_OK ||
      cg_usage_meter_seal(&meter, random_id) != CG_METER_OK ||
      cg_usage_meter_body(&meter, body, sizeof(body)) < 0 ||
      cg_usage_meter_ack(&meter, unsigned_response, sizeof(unsigned_response) - 1,
                         key, "nonce", "1700000000000") != CG_METER_BAD_RECEIPT)
    xsdk_plugin_log("meter probe failed");
  cg_warn_init(&warning, thresholds, 1);
  if (cg_warn_check(&warning, 300) != 5 ||
      cg_enforce_action("LOCKED", "hard", 1) != CG_ACT_FORCE_CLOSE)
    xsdk_plugin_log("enforcement probe failed");
}
