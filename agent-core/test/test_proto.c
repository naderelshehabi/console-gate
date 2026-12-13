#include "cg_test.h"
#include "cg_proto.h"
#include <string.h>

void run_proto_tests(void) {
  char buf[256];

  /* Build with all fields. */
  cg_poll_request req;
  req.minutes_used_delta = 5;
  req.local_utc_guess = 1700000000000LL;
  req.state = "ALLOWED";
  req.agent_version = "wii-0.1.0";
  req.is_playing = 1;
  int n = cg_proto_build_poll(&req, buf, sizeof(buf));
  CHECK(n > 0);
  CHECK(strstr(buf, "\"minutesUsedDelta\":5") != NULL);
  CHECK(strstr(buf, "\"localUtcGuess\":1700000000000") != NULL);
  CHECK(strstr(buf, "\"state\":\"ALLOWED\"") != NULL);
  CHECK(strstr(buf, "\"agentVersion\":\"wii-0.1.0\"") != NULL);
  CHECK(strstr(buf, "\"isPlaying\":true") != NULL);

  /* Build omitting optional fields. */
  cg_poll_request req2;
  req2.minutes_used_delta = 0;
  req2.local_utc_guess = -1;
  req2.state = NULL;
  req2.agent_version = NULL;
  req2.is_playing = -1;
  n = cg_proto_build_poll(&req2, buf, sizeof(buf));
  CHECK(n > 0);
  CHECK(strstr(buf, "localUtcGuess") == NULL);
  CHECK(strstr(buf, "\"minutesUsedDelta\":0") != NULL);
  CHECK(strstr(buf, "isPlaying") == NULL);

  /* Overflow guard. */
  char tiny[8];
  CHECK_INT(cg_proto_build_poll(&req, tiny, sizeof(tiny)), -1);

  req2.state = "quote\"slash\\line\n";
  req2.agent_version = "\x01";
  req2.local_utc_guess = INT64_MAX;
  n = cg_proto_build_poll(&req2, buf, sizeof(buf));
  CHECK(n > 0);
  CHECK_STR(buf, "{\"minutesUsedDelta\":0,\"localUtcGuess\":9223372036854775807,"
                 "\"state\":\"quote\\\"slash\\\\line\\u000a\",\"agentVersion\":\"\\u0001\"}");
  char exact[256];
  CHECK_INT(cg_proto_build_poll(&req2, exact, n + 1), n);
  CHECK_STR(exact, buf);
  CHECK_INT(cg_proto_build_poll(&req2, exact, n), -1);
  CHECK_STR(exact, "");
  req2.minutes_used_delta = -1;
  CHECK_INT(cg_proto_build_poll(&req2, exact, sizeof(exact)), -1);
  CHECK_STR(exact, "");

  /* Parse a realistic Hub poll response. */
  const char *resp =
      "{\"authoritative\":{\"utcMs\":1700000000500,\"source\":\"ntp\",\"monoToken\":\"abc\"},"
      "\"effective\":{\"state\":\"WARNING\",\"reason\":\"quota-end\","
      "\"secondsToNextBoundary\":300,\"quotaRemainingMin\":5,"
      "\"warnThresholdsMin\":[60,30,15,5],\"graceSeconds\":60,\"enforcement\":\"hard\"},"
      "\"commands\":[{\"id\":\"cmd-1\",\"type\":\"LOCK_NOW\",\"args\":{},\"nonce\":\"n\",\"ts\":1}]}";
  cg_poll_response out;
  int ok = cg_proto_parse_poll(resp, &out);
  CHECK_INT(ok, 1);
  CHECK_INT(out.ok, 1);
  CHECK_STR(out.state, "WARNING");
  CHECK_STR(out.reason, "quota-end");
  CHECK_INT(out.secs_to_boundary, 300);
  CHECK_INT(out.quota_remaining_min, 5);
  CHECK_STR(out.enforcement, "hard");
  CHECK_INT(out.grace_seconds, 60);
  CHECK_INT(out.warn_count, 4);
  CHECK_INT(out.warn_thresholds[0], 60);
  CHECK(out.authoritative_utc_ms == 1700000000500LL);
  CHECK_STR(out.auth_source, "ntp");
  CHECK_INT(out.command_count, 1);
  CHECK_STR(out.commands[0].type, "LOCK_NOW");
  CHECK_STR(out.commands[0].id, "cmd-1");

  /* Parse a LOCKED response with no commands. */
  const char *locked =
      "{\"authoritative\":{\"utcMs\":1,\"source\":\"host\"},"
      "\"effective\":{\"state\":\"LOCKED\",\"reason\":\"outside-window\","
      "\"secondsToNextBoundary\":0,\"quotaRemainingMin\":0,"
      "\"warnThresholdsMin\":[],\"graceSeconds\":60,\"enforcement\":\"hard\"},"
      "\"commands\":[]}";
  ok = cg_proto_parse_poll(locked, &out);
  CHECK_INT(ok, 1);
  CHECK_STR(out.state, "LOCKED");
  CHECK_INT(out.command_count, 0);

  /* Malformed response -> ok = 0. */
  ok = cg_proto_parse_poll("{not json", &out);
  CHECK_INT(ok, 0);
  CHECK_INT(out.ok, 0);

  /* Valid JSON but missing effective state -> ok = 0. */
  ok = cg_proto_parse_poll("{\"authoritative\":{\"utcMs\":1}}", &out);
  CHECK_INT(ok, 0);

  /* Unknown nested fields and JSON escapes must not change known fields. */
  const char *escaped =
      "{\"extra\":{\"nested\":[true,null,{\"n\":-1.25e+2}]},"
      "\"effective\":{\"st\\u0061te\":\"LOCKED\",\"reason\":\"quote\\\"ok\","
      "\"enforcement\":\"soft\",\"warnThresholdsMin\":[1440,0]},"
      "\"authoritative\":{\"utcMs\":9223372036854775807,\"source\":\"host\"},"
      "\"commands\":[{\"id\":\"cmd-1\",\"type\":\"LOCK_NOW\",\"args\":{\"v\":[1,2]}}]}";
  CHECK_INT(cg_proto_parse_poll(escaped, &out), 1);
  CHECK_STR(out.state, "LOCKED");
  CHECK_STR(out.reason, "quote\"ok");
  CHECK_STR(out.enforcement, "soft");
  CHECK(out.authoritative_utc_ms == INT64_MAX);
  CHECK_INT(out.warn_count, 2);
  CHECK_INT(out.warn_thresholds[0], 1440);
  CHECK_STR(out.commands[0].id, "cmd-1");

  /* Reject values which could produce ambiguous or unsafe enforcement. */
  const char *invalid[] = {
      "{\"effective\":{\"state\":\"UNKNOWN\"}}",
      "{\"effective\":{\"state\":\"LOCKED\",\"enforcement\":\"unknown\"}}",
      "{\"effective\":{\"state\":\"LOCKED\",\"secondsToNextBoundary\":-1}}",
      "{\"effective\":{\"state\":\"LOCKED\",\"secondsToNextBoundary\":1.5}}",
      "{\"effective\":{\"state\":\"LOCKED\",\"warnThresholdsMin\":[1441]}}",
      "{\"effective\":{\"state\":\"LOCKED\"},\"authoritative\":{\"utcMs\":9223372036854775808}}",
      "{\"effective\":{\"state\":\"LOCKED\"},\"commands\":[{\"id\":\"123456789012345678901234567890123456789012345678\"}]}",
      "{\"effective\":{\"state\":\"LOCKED\"},\"extra\":\"\\u12\"}",
      "{\"effective\":{\"state\":\"LOCKED\"},\"extra\":\"\\q\"}",
      "{\"effective\":{\"state\":\"LOCKED\"},\"extra\":[1,]}",
      "{\"effective\":{\"state\":\"LOCKED\"},\"extra\":01}",
      "{\"effective\":{\"state\":\"LOCKED\"}} trailing"
  };
  for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
    CHECK_INT(cg_proto_parse_poll(invalid[i], &out), 0);
    CHECK_INT(out.ok, 0);
    CHECK_INT(out.command_count, 0);
    CHECK_STR(out.state, "");
  }
  CHECK_INT(cg_proto_parse_poll(NULL, &out), 0);

  char truncated[512];
  size_t resp_len = strlen(resp);
  int accepted_prefix = 0;
  CHECK(resp_len < sizeof(truncated));
  for (size_t i = 0; i < resp_len && i < sizeof(truncated); i++) {
    memcpy(truncated, resp, i);
    truncated[i] = '\0';
    if (cg_proto_parse_poll(truncated, &out)) accepted_prefix = 1;
  }
  CHECK_INT(accepted_prefix, 0);

  char deep[128];
  size_t pos = 0;
  memcpy(deep + pos, "{\"x\":", 5); pos += 5;
  for (int i = 0; i < 33; i++) deep[pos++] = '[';
  deep[pos++] = '0';
  for (int i = 0; i < 33; i++) deep[pos++] = ']';
  memcpy(deep + pos, ",\"effective\":{\"state\":\"LOCKED\"}}",
         sizeof(",\"effective\":{\"state\":\"LOCKED\"}}"));
  CHECK_INT(cg_proto_parse_poll(deep, &out), 0);

  int64_t utc = 42;
  CHECK_INT(cg_proto_parse_time("{\"utcMs\":1700000000000}", &utc), 1);
  CHECK(utc == 1700000000000LL);
  const char *bad_times[] = {
    "{}", "{\"utcMs\":0}", "{\"utcMs\":-1}", "{\"utcMs\":1.5}",
    "{\"utcMs\":9223372036854775808}", "{\"utcMs\":1} trailing"
  };
  for (size_t i = 0; i < sizeof(bad_times) / sizeof(bad_times[0]); i++) {
    utc = 42;
    CHECK_INT(cg_proto_parse_time(bad_times[i], &utc), 0);
    CHECK(utc == 42);
  }

  const uint8_t random_id[16] = {
    0xc0, 0xd1, 0x34, 0x99, 0x7f, 0x10, 0x07, 0xa5,
    0x1d, 0x0b, 0xae, 0xe1, 0x80, 0xe9, 0x13, 0xc4
  };
  char id[37];
  CHECK_INT(cg_proto_usage_id(random_id, id), 1);
  CHECK_STR(id, "c0d13499-7f10-47a5-9d0b-aee180e913c4");
  CHECK_INT(cg_proto_usage_id_valid(id), 1);
  CHECK_INT(cg_proto_usage_id_valid("c0d13499-7f10-17a5-9d0b-aee180e913c4"), 0);
  CHECK_INT(cg_proto_usage_id_valid("c0d13499-7f10-47a5-1d0b-aee180e913c4"), 0);
  CHECK_INT(cg_proto_usage_id_valid("C0d13499-7f10-47a5-9d0b-aee180e913c4"), 0);
  CHECK_INT(cg_proto_usage_id_valid("short"), 0);
  n = cg_proto_build_usage(id, 1440, buf, sizeof(buf));
  CHECK_STR(buf, "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"minutes\":1440}");
  CHECK_INT(cg_proto_build_usage(id, 1440, exact, n + 1), n);
  CHECK_INT(cg_proto_build_usage(id, 1440, exact, n), -1);
  CHECK_STR(exact, "");
  CHECK_INT(cg_proto_build_usage(id, 0, exact, sizeof(exact)), -1);
  CHECK_INT(cg_proto_build_usage(id, 1441, exact, sizeof(exact)), -1);
  CHECK_INT(cg_proto_build_usage("invalid", 1, exact, sizeof(exact)), -1);
  CHECK_STR(exact, "");
  n = cg_proto_build_offline_override(id, 120, buf, sizeof(buf));
  CHECK_STR(buf, "{\"overrideId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"durationMinutes\":120}");
  CHECK_INT(cg_proto_build_offline_override(id, 120, exact, n + 1), n);
  CHECK_INT(cg_proto_build_offline_override(id, 120, exact, n), -1);
  CHECK_STR(exact, "");
  CHECK_INT(cg_proto_build_offline_override(id, 20, exact, sizeof(exact)), -1);
  CHECK_INT(cg_proto_build_offline_override("invalid", 15, exact, sizeof(exact)), -1);
  CHECK_STR(exact, "");

  const char *receipt = "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\","
                        "\"status\":\"unresolved\"}";
  CHECK_INT(cg_proto_parse_usage_receipt(receipt, id), 1);
  CHECK_INT(cg_proto_parse_usage_receipt(
      "{\"extra\":{\"n\":1},\"st\\u0061tus\":\"unresolved\","
      "\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\"}", id), 1);
  const char *bad_receipts[] = {
    "{}", "{\"reportId\":null,\"status\":\"unresolved\"}",
    "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c5\",\"status\":\"unresolved\"}",
    "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"status\":\"resolved\"}",
    "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"status\":\"unresolved\",\"st\\u0061tus\":\"resolved\"}",
    "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"reportId\":\"other\",\"status\":\"unresolved\"}",
    "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"status\":\"unresolved\"} trailing"
  };
  for (size_t i = 0; i < sizeof(bad_receipts) / sizeof(bad_receipts[0]); i++)
    CHECK_INT(cg_proto_parse_usage_receipt(bad_receipts[i], id), 0);
  CHECK_INT(cg_proto_parse_offline_override_receipt(
      "{\"overrideId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"status\":\"retained\"}", id), 1);
  CHECK_INT(cg_proto_parse_offline_override_receipt(
      "{\"overrideId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"status\":\"retained\","
      "\"st\\u0061tus\":\"deleted\"}", id), 0);
  CHECK_INT(cg_proto_parse_offline_override_receipt(
      "{\"reportId\":\"c0d13499-7f10-47a5-9d0b-aee180e913c4\",\"status\":\"retained\"}", id), 0);
}
