/* Xenia-only loopback probe with disposable test credentials. Never install. */
#include <xsdk/kernel.h>
#include <stdint.h>
#include <string.h>

#include "cg_http.h"
#include "cg_session_journal.h"
#include "cg_proto.h"
#include "cg_sign.h"

#if !defined(CG_XENIA_TEST_PORT) || CG_XENIA_TEST_PORT < 1024 || CG_XENIA_TEST_PORT > 65535
#error "CG_XENIA_TEST_PORT must be an unprivileged TCP port"
#endif

typedef struct {
  uint16_t family, port;
  uint32_t address;
  uint8_t zero[8];
} guest_address;

static char raw[4096], body[2048];
static int raw_len;

static int exchange(const char *method, const char *path, const char *token,
                    const char *headers, const char *payload) {
  const int32_t yes = 1, timeout = 5000;
  const guest_address address = {2, CG_XENIA_TEST_PORT, 0x7f000001, {0}};
  int32_t socket = NetDll_socket(XNCALLER_TITLE, 2, 1, 6);
  char request[1280];
  int length, sent = 0, ok = 0;
  raw_len = 0;
  if (socket < 0 ||
      NetDll_setsockopt(XNCALLER_TITLE, socket, 0xffff, 0x5801, &yes, sizeof(yes)) != 0 ||
      NetDll_setsockopt(XNCALLER_TITLE, socket, 0xffff, 0x1006, &timeout, sizeof(timeout)) != 0 ||
      NetDll_setsockopt(XNCALLER_TITLE, socket, 0xffff, 0x1005, &timeout, sizeof(timeout)) != 0 ||
      NetDll_connect(XNCALLER_TITLE, socket, &address, sizeof(address)) != 0) goto done;
  length = cg_http_build_request(request, sizeof(request), method, path, "127.0.0.1",
                                 token, NULL, headers, payload);
  if (length < 0) goto done;
  while (sent < length) {
    int n = NetDll_send(XNCALLER_TITLE, socket, request + sent, length - sent, 0);
    if (n <= 0) goto done;
    sent += n;
  }
  while (raw_len < (int)sizeof(raw)) {
    int n = NetDll_recv(XNCALLER_TITLE, socket, raw + raw_len, (int)sizeof(raw) - raw_len, 0);
    if (n < 0) goto done;
    if (n == 0) break;
    raw_len += n;
  }
  ok = 1;
done:
  if (socket >= 0) NetDll_closesocket(XNCALLER_TITLE, socket);
  return ok;
}

static int unsigned_request(const char *method, const char *path,
                            const char *headers, const char *payload) {
  return exchange(method, path, NULL, headers, payload) &&
      cg_http_parse_response(raw, (size_t)raw_len, body, sizeof(body)) == 200;
}

static int signed_request(const char *path, const char *token, const char *key,
                          const char *nonce, const char *ts, const char *payload) {
  char headers[256];
  return cg_sign_request_headers(key, "POST", path, payload, nonce, ts,
                                 headers, sizeof(headers)) > 0 &&
      exchange("POST", path, token, headers, payload) &&
      cg_http_parse_signed_response(raw, (size_t)raw_len, body, sizeof(body),
                                    key, "POST", path, payload, nonce, ts) == 200;
}

static int field(const char *json, const char *prefix, char *out, size_t capacity) {
  const char *p = strstr(json, prefix);
  if (!p) return 0;
  p += strlen(prefix);
  size_t i = 0;
  while (p[i] && p[i] != '"') {
    if (i + 1 >= capacity || p[i] == '\\') return 0;
    out[i] = p[i];
    i++;
  }
  if (p[i] != '"' || !i) return 0;
  out[i] = '\0';
  return 1;
}

typedef struct {
  uint8_t pages[2][CG_JOURNAL_PAGE_BYTES];
  int present[2];
  uint64_t anchor;
  int fail_after_write;
} journal_memory;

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

void xsdk_start(void);

void xsdk_start(void) {
  const uint8_t startup[13] = {13};
  uint8_t wsa[400] = {0};
  const uint8_t random_id[16] = {
    0xc0, 0xd1, 0x34, 0x99, 0x7f, 0x10, 0x07, 0xa5,
    0x1d, 0x0b, 0xae, 0xe1, 0x80, 0xe9, 0x13, 0xc4
  };
  const char *bootstrap_nonce = "0123456789abcdef0123456789abcdef";
  const char *first_nonce = "1123456789abcdef0123456789abcdef";
  const char *retry_nonce = "2123456789abcdef0123456789abcdef";
  const char *poll_nonce = "3123456789abcdef0123456789abcdef";
  const char *override_nonce = "4123456789abcdef0123456789abcdef";
  const char *override_retry_nonce = "5123456789abcdef0123456789abcdef";
  const char *ts = "1704276000000"; /* makeHarness's frozen clock */
  const char *usage_path = "/api/v1/agent/usage";
  const cg_journal_io io = {read_slot, write_slot, read_anchor, advance_anchor};
  const uint8_t journal_key[32] = {1, 2, 3};
  const uint8_t salt[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  const uint8_t digest[32] = {
    0x59, 0x34, 0x48, 0xb1, 0x6d, 0xf7, 0x27, 0x64,
    0x80, 0x3a, 0x26, 0xbf, 0xd8, 0x62, 0x39, 0x42,
    0x50, 0x1d, 0xd5, 0x79, 0xb4, 0x1b, 0x73, 0xa0,
    0x3d, 0xdf, 0xd8, 0x03, 0xa5, 0x24, 0xc6, 0xab
  };
  const uint8_t override_id[16] = {1, 2, 3};
  int stage = 1;
  char code[7], token[128], key[65], claim[256], usage[96];
  static journal_memory memory;
  static cg_journal journal;
  static cg_offline_session session;
  cg_offline_session_snapshot initial;
  cg_poll_response poll;
  int64_t utc;
  if (NetDll_XNetStartup(XNCALLER_TITLE, startup) != 0 ||
      NetDll_WSAStartup(XNCALLER_TITLE, 0x0202, wsa) != 0) goto fail;
  stage = 2;
  if (!unsigned_request("GET", "/api/v1/hello", NULL, NULL) ||
      !strstr(body, "\"hubId\"")) goto fail;
  stage = 3;
  if (!unsigned_request("POST", "/api/v1/setup/pin", NULL, "{\"pin\":\"4242\"}") ||
      !unsigned_request("POST", "/api/v1/pair/start", "X-Parent-Pin: 4242\r\n", "{}") ||
      !field(body, "\"code\":\"", code, sizeof(code)) || strlen(code) != 6) goto fail;
  for (size_t i = 0; i < 6; i++) if (code[i] < '0' || code[i] > '9') goto fail;
  strcpy(claim, "{\"code\":\"");
  strcat(claim, code);
  strcat(claim, "\",\"deviceKind\":\"agent\",\"deviceName\":\"Xenia test\","
                "\"consoleKind\":\"xbox360\",\"consoleName\":\"Xenia test\"}");
  stage = 4;
  if (!unsigned_request("POST", "/api/v1/pair/claim", NULL, claim) ||
      !field(body, "\"deviceToken\":\"", token, sizeof(token)) ||
      !field(body, "\"signingKey\":\"", key, sizeof(key)) || strlen(key) != 64) goto fail;
  stage = 5;
  if (!signed_request("/api/v1/agent/time", token, key, bootstrap_nonce, "0", "{}") ||
      !cg_proto_parse_time(body, &utc) || utc != 1704276000000LL) goto fail;
  stage = 6;
  memset(&initial, 0, sizeof(initial));
  initial.overrides.pin.version = CG_OFFLINE_PIN_VERSION;
  memcpy(initial.overrides.pin.salt, salt, sizeof(salt));
  memcpy(initial.overrides.pin.hash, digest, sizeof(digest));
  if (cg_session_journal_create(&journal, &session, &io, &memory, journal_key, 0, &initial) !=
          CG_JOURNAL_OK ||
      cg_offline_session_authorize(&session, (const uint8_t *)"4242", 4, 15, override_id, 0,
                                   allocate, release) != CG_SESSION_OK || heap_fallback_used)
    goto fail;
  for (int i = 0; i < 5; i++) {
    if (cg_offline_session_reserve(&session, i * 60000) != CG_SESSION_OK ||
        !cg_offline_session_permitted(&session, i * 60000)) goto fail;
  }
  if (cg_offline_session_seal(&session, random_id) != CG_SESSION_OK ||
      cg_offline_session_body(&session, usage, sizeof(usage)) < 0 ||
      !signed_request(usage_path, token, key, first_nonce, ts, usage)) goto fail;
  /* Retain another reservation and simulate a restart after a lost response. */
  stage = 7;
  if (cg_offline_session_reserve(&session, 300000) != CG_SESSION_OK ||
      cg_session_journal_open(&journal, &session, &io, &memory, journal_key, 0) != CG_JOURNAL_OK ||
      cg_offline_session_permitted(&session, 0) ||
      cg_offline_session_body(&session, usage, sizeof(usage)) < 0 ||
      !signed_request(usage_path, token, key, retry_nonce, ts, usage) ||
      cg_offline_session_ack(&session, raw, (size_t)raw_len, key, "wrong", ts) !=
          CG_SESSION_BAD_RECEIPT || session.snapshot.usage.report.minutes != 5) goto fail;
  memory.fail_after_write = 1;
  if (cg_offline_session_ack(&session, raw, (size_t)raw_len, key, retry_nonce, ts) !=
          CG_SESSION_STORAGE_UNCERTAIN || cg_offline_session_permitted(&session, 0)) goto fail;
  memory.fail_after_write = 0;
  if (cg_session_journal_open(&journal, &session, &io, &memory, journal_key, 0) != CG_JOURNAL_OK ||
      session.snapshot.usage.report.minutes != 0 || session.snapshot.usage.reserved_minutes != 1 ||
      session.snapshot.overrides.record_count != 1 || cg_offline_session_permitted(&session, 0))
    goto fail;
  if (cg_offline_session_override_body(&session, 0, usage, sizeof(usage)) < 0 ||
      !signed_request("/api/v1/agent/offline-override", token, key, override_nonce, ts, usage) ||
      cg_offline_session_override_receipt(&session, 0, raw, (size_t)raw_len, key, "wrong", ts) !=
          CG_SESSION_BAD_RECEIPT ||
      cg_offline_session_override_receipt(&session, 0, raw, (size_t)raw_len, key, override_nonce, ts) !=
          CG_SESSION_OK ||
      !signed_request("/api/v1/agent/offline-override", token, key, override_retry_nonce, ts, usage) ||
      cg_offline_session_override_receipt(&session, 0, raw, (size_t)raw_len, key, override_retry_nonce, ts) !=
          CG_SESSION_OK ||
      session.snapshot.overrides.record_count != 1) goto fail;
  stage = 8;
  if (!signed_request("/api/v1/agent/poll", token, key, poll_nonce, ts, "{}") ||
      !cg_proto_parse_poll(body, &poll) || strcmp(poll.state, "LOCKED") != 0 ||
      strcmp(poll.reason, "usage-unresolved") != 0) goto fail;
  DbgPrint("CG_XENIA_LIVE_HUB_PASS\n");
  ExTerminateThread(0);
  return;
fail:
  DbgPrint("CG_XENIA_LIVE_HUB_FAIL stage=%d\n", stage);
  ExTerminateThread(0);
}
