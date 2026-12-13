/*
 * net.c — Xbox 360 plugin networking over XNet/Winsock. HARDWARE LAYER (_XBOX).
 * Uses the host-tested cg_http for request building + response splitting.
 */
#include "net.h"
#include "cg_http.h"
#include "cg_sign.h"
#include "cg_hmac.h"
#include "cg_proto.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>

#ifdef _XBOX
#include <xtl.h>
#include <winsockx.h>
#endif

#define NETWORK_TIMEOUT_MS 5000

#ifdef _XBOX
typedef struct {
  int64_t start;
  int64_t frequency;
} network_deadline;

static int deadline_start(network_deadline *deadline) {
  LARGE_INTEGER counter, frequency;
  if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&counter) ||
      frequency.QuadPart <= 0 || frequency.QuadPart > INT64_MAX / NETWORK_TIMEOUT_MS ||
      counter.QuadPart < 0) return 0;
  deadline->start = counter.QuadPart;
  deadline->frequency = frequency.QuadPart;
  return 1;
}

static int deadline_remaining(const network_deadline *deadline) {
  LARGE_INTEGER counter;
  if (!QueryPerformanceCounter(&counter) || counter.QuadPart < deadline->start) return 0;
  int64_t elapsed = counter.QuadPart - deadline->start;
  if (elapsed >= deadline->frequency * (NETWORK_TIMEOUT_MS / 1000)) return 0;
  return NETWORK_TIMEOUT_MS - (int)(elapsed * 1000 / deadline->frequency);
}

static int set_remaining_timeout(SOCKET s, int option, const network_deadline *deadline) {
  int timeout = deadline_remaining(deadline);
  return timeout > 0 && setsockopt(s, SOL_SOCKET, option, (const char *)&timeout, sizeof(timeout)) == 0;
}
#endif

/* HMAC signing key (hex) for LAN request integrity (R-04), set after pairing. */
static char g_signing_key[65] = {0};
static int g_signing_key_valid = 1;
#ifdef _XBOX
static uint8_t g_previous_nonce[16];
static int g_have_previous_nonce = 0;
static int64_t g_clock_utc, g_clock_counter, g_clock_frequency;
static int g_clock_valid = 0;
static int g_have_clock_anchor = 0;
#endif

void cg360_set_signing_key(const char *key_hex) {
#ifdef _XBOX
  g_clock_valid = 0;
  g_have_clock_anchor = 0;
#endif
  g_signing_key_valid = 1;
  if (key_hex && key_hex[0]) {
    uint8_t key[32];
    if (strlen(key_hex) != 64 || cg_hex_decode(key_hex, key, sizeof(key)) != 32) {
      g_signing_key[0] = '\0';
      g_signing_key_valid = 0;
      return;
    }
    strncpy(g_signing_key, key_hex, sizeof(g_signing_key) - 1);
    g_signing_key[sizeof(g_signing_key) - 1] = '\0';
  } else {
    g_signing_key[0] = '\0';
  }
}

#ifdef _XBOX
static int new_nonce(char out[33]) {
  uint8_t bytes[16] = {0};
  XeCryptRandom(bytes, sizeof(bytes));
  int different = 0;
  for (size_t i = 1; i < sizeof(bytes); i++) different |= bytes[i] ^ bytes[0];
  if (!different || (g_have_previous_nonce && memcmp(bytes, g_previous_nonce, sizeof(bytes)) == 0)) return -1;
  memcpy(g_previous_nonce, bytes, sizeof(bytes));
  g_have_previous_nonce = 1;
  cg_hex_encode(bytes, sizeof(bytes), out);
  return 0;
}

static int anchored_time_ms(int64_t *out) {
  LARGE_INTEGER now;
  if (!g_have_clock_anchor || !QueryPerformanceCounter(&now) || now.QuadPart < g_clock_counter) return 0;
  int64_t elapsed = now.QuadPart - g_clock_counter;
  int64_t seconds = elapsed / g_clock_frequency;
  if (seconds > (INT64_MAX - g_clock_utc) / 1000) return 0;
  int64_t value = g_clock_utc + seconds * 1000;
  int64_t remainder = (elapsed % g_clock_frequency) * 1000 / g_clock_frequency;
  if (value > INT64_MAX - remainder) return 0;
  *out = value + remainder;
  return 1;
}

static int build_signing_headers(const char *method, const char *path, const char *body,
                                 int bootstrap, char *nonce, char *ts, char *out, int outlen) {
  out[0] = '\0';
  if (!g_signing_key_valid) return -1;
  if (g_signing_key[0] == '\0') return 0;
  if (new_nonce(nonce) != 0) return -1;
  int64_t now_ms = 0;
  if (!bootstrap && (!g_clock_valid || !anchored_time_ms(&now_ms))) return -1;
  int n = snprintf(ts, 24, "%lld", (long long)now_ms);
  if (n < 0 || n >= 24) return -1;
  return cg_sign_request_headers(g_signing_key, method, path, body, nonce, ts, out, outlen) < 0 ? -1 : 0;
}
#endif

int cg360_net_init(void) {
#ifdef _XBOX
  XNetStartupParams xnsp;
  memset(&xnsp, 0, sizeof(xnsp));
  xnsp.cfgSizeOfStruct = sizeof(XNetStartupParams);
  xnsp.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;
  if (XNetStartup(&xnsp) != 0) return -1;
  WSADATA wsd;
  if (WSAStartup(MAKEWORD(2, 2), &wsd) != 0) return -1;
  return 0;
#else
  return 0;
#endif
}

#ifdef _XBOX
static SOCKET connect_tcp(const char *host, int port, const network_deadline *deadline) {
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) return INVALID_SOCKET;
  BOOL on = TRUE;
  int timeout = NETWORK_TIMEOUT_MS;
  if (setsockopt(s, SOL_SOCKET, 0x5801 /* insecure */, (const char *)&on, sizeof(on)) != 0 ||
      setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout)) != 0 ||
      setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&timeout, sizeof(timeout)) != 0) {
    closesocket(s);
    return INVALID_SOCKET;
  }
  u_long nonblocking = 1;
  if (ioctlsocket(s, FIONBIO, &nonblocking) != 0) {
    closesocket(s);
    return INVALID_SOCKET;
  }
  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons((u_short)port);
  addr.sin_addr.s_addr = inet_addr(host);
  if (connect(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    int error = WSAGetLastError();
    if (error != WSAEWOULDBLOCK && error != WSAEINPROGRESS) {
      closesocket(s);
      return INVALID_SOCKET;
    }
    fd_set writable, exceptional;
    FD_ZERO(&writable);
    FD_ZERO(&exceptional);
    FD_SET(s, &writable);
    FD_SET(s, &exceptional);
    int remaining = deadline_remaining(deadline);
    if (remaining <= 0) { closesocket(s); return INVALID_SOCKET; }
    struct timeval limit;
    limit.tv_sec = remaining / 1000;
    limit.tv_usec = (remaining % 1000) * 1000;
    if (select(0, NULL, &writable, &exceptional, &limit) <= 0 ||
        FD_ISSET(s, &exceptional) || !FD_ISSET(s, &writable)) {
      closesocket(s);
      return INVALID_SOCKET;
    }
    /* XAM rejects SO_ERROR; select reports failed connects in the exception set. */
  }
  nonblocking = 0;
  if (ioctlsocket(s, FIONBIO, &nonblocking) != 0) {
    closesocket(s);
    return INVALID_SOCKET;
  }
  return s;
}
#endif

int cg360_discover_hub(int discovery_port, char *host_out, int host_out_len) {
#ifdef _XBOX
  if (!host_out || host_out_len <= 0 || discovery_port < 1 || discovery_port > 65535) return 0;
  host_out[0] = '\0';
  network_deadline deadline;
  if (!deadline_start(&deadline)) return 0;
  SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) return 0;
  BOOL yes = TRUE;
  int timeout = NETWORK_TIMEOUT_MS;
  if (setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, sizeof(yes)) != 0 ||
      setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout)) != 0) {
    closesocket(s);
    return 0;
  }
  struct sockaddr_in to;
  memset(&to, 0, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons((u_short)discovery_port);
  to.sin_addr.s_addr = INADDR_BROADCAST;
  const char *probe = "CG_DISCOVER?v1";
  if (!set_remaining_timeout(s, SO_SNDTIMEO, &deadline) ||
      sendto(s, probe, (int)strlen(probe), 0, (struct sockaddr *)&to, sizeof(to)) != (int)strlen(probe)) {
    closesocket(s);
    return 0;
  }

  char buf[256];
  struct sockaddr_in from;
  int fromlen = sizeof(from);
  if (!set_remaining_timeout(s, SO_RCVTIMEO, &deadline)) { closesocket(s); return 0; }
  int n = recvfrom(s, buf, sizeof(buf) - 1, 0, (struct sockaddr *)&from, &fromlen);
  closesocket(s);
  if (n <= 0 || deadline_remaining(&deadline) <= 0) return 0;
  buf[n] = '\0';
  strncpy(host_out, inet_ntoa(from.sin_addr), host_out_len - 1);
  host_out[host_out_len - 1] = '\0';
  const char *p = strstr(buf, "\"port\":");
  return p ? atoi(p + 7) : 0;
#else
  (void)discovery_port; (void)host_out; (void)host_out_len;
  return 0;
#endif
}

#ifdef _XBOX
static int request(const char *host, int port, const char *method, const char *path,
                   const char *token, const char *pin_session, const char *json_body,
                   char *resp, int resp_len, int bootstrap) {
  if (!resp || resp_len <= 0 || !host || port < 1 || port > 65535) return -1;
  resp[0] = '\0';
  if (!g_signing_key_valid || (token && token[0] && !g_signing_key[0])) return -1;
  network_deadline deadline;
  if (!deadline_start(&deadline)) return -1;
  SOCKET s = connect_tcp(host, port, &deadline);
  if (s == INVALID_SOCKET) return -1;

  char hostport[32];
  int hostport_len = _snprintf(hostport, sizeof(hostport), "%s:%d", host, port);
  if (hostport_len < 0 || hostport_len >= (int)sizeof(hostport)) { closesocket(s); return -1; }
  char sighdr[256], nonce[33], ts[24];
  if (build_signing_headers(method, path, json_body, bootstrap, nonce, ts, sighdr, sizeof(sighdr)) != 0) {
    closesocket(s);
    return -1;
  }
  char req[1280];
  int rlen = cg_http_build_request(req, sizeof(req), method, path, hostport, token, pin_session,
                                   sighdr[0] ? sighdr : NULL, json_body);
  if (rlen < 0) { closesocket(s); return -1; }
  int sent = 0;
  while (sent < rlen) {
    if (!set_remaining_timeout(s, SO_SNDTIMEO, &deadline)) { closesocket(s); return -1; }
    int n = send(s, req + sent, rlen - sent, 0);
    if (n <= 0) { closesocket(s); return -1; }
    sent += n;
  }

  char raw[4096];
  int total = 0;
  for (;;) {
    if (total == (int)sizeof(raw)) { closesocket(s); return -1; }
    if (!set_remaining_timeout(s, SO_RCVTIMEO, &deadline)) { closesocket(s); return -1; }
    int n = recv(s, raw + total, sizeof(raw) - total, 0);
    if (n < 0) { closesocket(s); return -1; }
    if (n == 0) break;
    total += n;
  }
  closesocket(s);
  if (deadline_remaining(&deadline) <= 0) return -1;
  if (sighdr[0]) {
    return cg_http_parse_signed_response(raw, (size_t)total, resp, (size_t)resp_len,
                                         g_signing_key, method, path, json_body, nonce, ts);
  }
  return cg_http_parse_response(raw, (size_t)total, resp, (size_t)resp_len);
}
#endif

int cg360_sync_time(const char *host, int port, const char *token) {
#ifdef _XBOX
  int64_t previous_utc = 0;
  if (g_have_clock_anchor && !anchored_time_ms(&previous_utc)) {
    g_clock_valid = 0;
    return -1;
  }
  g_clock_valid = 0;
  if (!token || !token[0] || !g_signing_key_valid || !g_signing_key[0]) return -1;
  char response[128];
  if (request(host, port, "POST", "/api/v1/agent/time", token, NULL, "{}",
              response, sizeof(response), 1) != 200) return -1;
  int64_t utc;
  LARGE_INTEGER counter, frequency;
  if (!cg_proto_parse_time(response, &utc) || utc < previous_utc ||
      !QueryPerformanceCounter(&counter) || !QueryPerformanceFrequency(&frequency) ||
      counter.QuadPart < 0 || frequency.QuadPart <= 0 ||
      frequency.QuadPart > INT64_MAX / NETWORK_TIMEOUT_MS) return -1;
  g_clock_utc = utc;
  g_clock_counter = counter.QuadPart;
  g_clock_frequency = frequency.QuadPart;
  g_have_clock_anchor = 1;
  g_clock_valid = 1;
  return 0;
#else
  (void)host; (void)port; (void)token;
  return -1;
#endif
}

int cg360_request(const char *host, int port, const char *method, const char *path,
                  const char *token, const char *pin_session, const char *json_body,
                  char *resp, int resp_len) {
#ifdef _XBOX
  return request(host, port, method, path, token, pin_session, json_body, resp, resp_len, 0);
#else
  (void)host; (void)port; (void)method; (void)path; (void)token; (void)pin_session;
  (void)json_body; (void)resp; (void)resp_len;
  return -1;
#endif
}
