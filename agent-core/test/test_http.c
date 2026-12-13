#include "cg_test.h"
#include "cg_http.h"
#include <string.h>

void run_http_tests(void) {
  char buf[1024];

  /* Full request with auth + body. */
  int n = cg_http_build_request(buf, sizeof(buf), "POST", "/api/v1/agent/poll",
                                "192.168.1.10:8088", "tok123", NULL, NULL, "{\"minutesUsedDelta\":5}");
  CHECK(n > 0);
  CHECK(strstr(buf, "POST /api/v1/agent/poll HTTP/1.1\r\n") == buf);
  CHECK(strstr(buf, "Host: 192.168.1.10:8088\r\n") != NULL);
  CHECK(strstr(buf, "Connection: close\r\n") != NULL);
  CHECK(strstr(buf, "Authorization: Bearer tok123\r\n") != NULL);
  CHECK(strstr(buf, "Content-Length: 22\r\n") != NULL);
  CHECK(strstr(buf, "\r\n\r\n{\"minutesUsedDelta\":5}") != NULL);
  CHECK(strstr(buf, "X-Pin-Session") == NULL);

  /* With a PIN session header and no body. */
  n = cg_http_build_request(buf, sizeof(buf), "POST", "/x", "h", "t", "pinsess", NULL, NULL);
  CHECK(n > 0);
  CHECK(strstr(buf, "X-Pin-Session: pinsess\r\n") != NULL);
  CHECK(strstr(buf, "Content-Length: 0\r\n") != NULL);

  /* With signing (extra) headers injected. */
  n = cg_http_build_request(buf, sizeof(buf), "POST", "/x", "h", "tok", NULL,
                            "X-CG-Nonce: n1\r\nX-CG-Sig: abcd\r\n", "{}");
  CHECK(n > 0);
  CHECK(strstr(buf, "X-CG-Nonce: n1\r\n") != NULL);
  CHECK(strstr(buf, "X-CG-Sig: abcd\r\n") != NULL);

  /* Overflow guard. */
  char tiny[16];
  CHECK_INT(cg_http_build_request(tiny, sizeof(tiny), "POST", "/api/v1/agent/poll", "host", NULL, NULL, NULL, "{}"), -1);
  CHECK_STR(tiny, "");
  CHECK_INT(cg_http_build_request(buf, sizeof(buf), "POST", "/x", "host", "bad\r\nX-Injected: y",
                                  NULL, NULL, "{}"), -1);
  CHECK_STR(buf, "");

  /* Status parsing. */
  CHECK_INT(cg_http_status("HTTP/1.1 200 OK\r\n\r\n{}"), 200);
  CHECK_INT(cg_http_status("HTTP/1.1 401 Unauthorized\r\n\r\n"), 401);
  CHECK_INT(cg_http_status("garbage"), 0);
  CHECK_INT(cg_http_status("HTTP/1.1 2"), 0);
  CHECK_INT(cg_http_status("HTTP/1.1 2000"), 0);

  /* Body splitting. */
  const char *resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n{\"a\":1}";
  const char *body = cg_http_find_body(resp);
  CHECK(body != NULL);
  CHECK_STR(body, "{\"a\":1}");
  CHECK(cg_http_find_body("no separator here") == NULL);

  const char *complete = "HTTP/1.1 200 OK\r\ncontent-length: 7\r\nContent-Type: application/json\r\n\r\n{\"a\":1}";
  CHECK_INT(cg_http_parse_response(complete, strlen(complete), buf, sizeof(buf)), 200);
  CHECK_STR(buf, "{\"a\":1}");
  CHECK_INT(cg_http_parse_response(complete, strlen(complete) - 1, buf, sizeof(buf)), -1);
  CHECK_INT(cg_http_parse_response(complete, strlen(complete), buf, 7), -1);
  const char *invalid[] = {
      "garbage 200 OK\r\nContent-Length: 2\r\n\r\n{}",
      "HTTP/1.1 200 OK\r\n\r\n{}",
      "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\n{}",
      "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\n{}",
      "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 2\r\n\r\n{}",
      "HTTP/1.1 200 OK\r\nContent-Length: 999999999999999999999999\r\n\r\n{}",
      "HTTP/1.1 200 OK\r\nContent-Length: +2\r\n\r\n{}",
      "HTTP/1.1 200 OK\r\nContent-Length : 2\r\n\r\n{}",
  };
  for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
    CHECK_INT(cg_http_parse_response(invalid[i], strlen(invalid[i]), buf, sizeof(buf)), -1);
    CHECK_STR(buf, "");
  }
  const char binary[] = "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\n{\0}";
  CHECK_INT(cg_http_parse_response(binary, sizeof(binary) - 1, buf, sizeof(buf)), -1);

  const char *key = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
  const char *signed_response = "HTTP/1.1 200 OK\r\nContent-Length: 11\r\n"
      "X-CG-Response-Sig: 99069448a93382c9ae69799ee07c7df82ca8786779950cbcebae007dedb2fbb6\r\n"
      "\r\n{\"ok\":true}";
  CHECK_INT(cg_http_parse_signed_response(signed_response, strlen(signed_response), buf, sizeof(buf), key,
             "POST", "/api/v1/agent/poll", "{\"minutesUsedDelta\":0}", "n1", "1700000000000"), 200);
  CHECK_STR(buf, "{\"ok\":true}");
  CHECK_INT(cg_http_parse_signed_response(signed_response, strlen(signed_response), buf, sizeof(buf), key,
             "POST", "/api/v1/agent/poll", "{\"minutesUsedDelta\":0}", "n2", "1700000000000"), -1);
  CHECK_STR(buf, "");
  const char *duplicate = "HTTP/1.1 200 OK\r\nContent-Length: 11\r\n"
      "X-CG-Response-Sig: 99069448a93382c9ae69799ee07c7df82ca8786779950cbcebae007dedb2fbb6\r\n"
      "x-cg-response-sig: 99069448a93382c9ae69799ee07c7df82ca8786779950cbcebae007dedb2fbb6\r\n"
      "\r\n{\"ok\":true}";
  CHECK_INT(cg_http_parse_signed_response(duplicate, strlen(duplicate), buf, sizeof(buf), key,
             "POST", "/api/v1/agent/poll", "{\"minutesUsedDelta\":0}", "n1", "1700000000000"), -1);
  CHECK_INT(cg_http_parse_signed_response(complete, strlen(complete), buf, sizeof(buf), key,
             "POST", "/api/v1/agent/poll", "{\"minutesUsedDelta\":0}", "n1", "1700000000000"), -1);
}
