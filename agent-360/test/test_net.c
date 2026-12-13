#include "xtl.h"
#include "winsockx.h"
#include "net.h"
#include "cg_hmac.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const char *incoming;
static size_t incoming_len, received;
static int send_calls, fail_send, fail_recv, closed, fail_timeout, pending, select_timeout, select_error;
static long long fake_ticks, tick_increment;
static char sent[2048];
static size_t sent_len;
static unsigned char last_random[16];
static unsigned int random_counter;
static int repeat_random, constant_random, no_random, generate_signed_response, tamper_response;
static char generated_response[512];
static long long mock_utc = 1700000000000LL;
static const char *test_key = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

void XeCryptRandom(void *buffer, unsigned int length) {
  assert(length == sizeof(last_random));
  if (no_random) return;
  if (!repeat_random) {
    for (unsigned int i = 0; i < length; i++)
      last_random[i] = constant_random ? 0xfd : (unsigned char)(i + ++random_counter);
  }
  memcpy(buffer, last_random, length);
}

static void make_signed_response(void) {
  char nonce[33], ts[24], request_hash_hex[65], response_hash_hex[65], sig_hex[65];
  char method[16], path[128];
  const char *nonce_header = strstr(sent, "\r\nX-CG-Nonce: ");
  const char *ts_header = strstr(sent, "\r\nX-CG-Ts: ");
  const char *body = strstr(sent, "\r\n\r\n");
  assert(nonce_header && ts_header && body);
  assert(sscanf(sent, "%15s %127s", method, path) == 2);
  assert(sscanf(nonce_header, "\r\nX-CG-Nonce: %32s", nonce) == 1);
  assert(sscanf(ts_header, "\r\nX-CG-Ts: %23s", ts) == 1);
  uint8_t hash[32], key[32], mac[32];
  cg_sha256((const uint8_t *)(body + 4), strlen(body + 4), hash);
  cg_hex_encode(hash, sizeof(hash), request_hash_hex);
  char time_body[64];
  int time_len = snprintf(time_body, sizeof(time_body), "{\"utcMs\":%lld}", mock_utc);
  assert(time_len > 0 && time_len < (int)sizeof(time_body));
  const char *response_body = strcmp(path, "/api/v1/agent/time") == 0 ? time_body : "{}";
  cg_sha256((const uint8_t *)response_body, strlen(response_body), hash);
  cg_hex_encode(hash, sizeof(hash), response_hash_hex);
  char canonical[512];
  int n = snprintf(canonical, sizeof(canonical), "CG-RESPONSE-V1\n%s\n%s\n%s\n%s\n%s\n200\n%s",
                   method, path, request_hash_hex, nonce, ts, response_hash_hex);
  assert(n > 0 && n < (int)sizeof(canonical));
  assert(cg_hex_decode(test_key, key, sizeof(key)) == 32);
  cg_hmac_sha256(key, sizeof(key), (const uint8_t *)canonical, (size_t)n, mac);
  cg_hex_encode(mac, sizeof(mac), sig_hex);
  if (tamper_response) response_body = "[]";
  n = snprintf(generated_response, sizeof(generated_response),
               "HTTP/1.1 200 OK\r\nContent-Length: %lu\r\nX-CG-Response-Sig: %s\r\n\r\n%s",
               (unsigned long)strlen(response_body), sig_hex, response_body);
  assert(n > 0 && n < (int)sizeof(generated_response));
  incoming = generated_response;
  incoming_len = (size_t)n;
}

int XNetStartup(const XNetStartupParams *params) { (void)params; return 0; }
int WSAStartup(int version, WSADATA *data) { (void)version; (void)data; return 0; }
int QueryPerformanceCounter(LARGE_INTEGER *counter) {
  counter->QuadPart = fake_ticks;
  fake_ticks += tick_increment;
  return 1;
}
int QueryPerformanceFrequency(LARGE_INTEGER *frequency) { frequency->QuadPart = 1000; return 1; }
SOCKET socket(int family, int type, int protocol) { (void)family; (void)type; (void)protocol; return 1; }
int setsockopt(SOCKET s, int level, int option, const char *value, int length) {
  (void)s; (void)level; (void)value; (void)length;
  return fail_timeout && option == SO_RCVTIMEO ? -1 : 0;
}
int getsockopt(SOCKET s, int level, int option, char *value, int *length) {
  (void)s; (void)level; (void)option; (void)value; (void)length;
  return -1;
}
int ioctlsocket(SOCKET s, unsigned long command, u_long *value) {
  (void)s; (void)command; (void)value; return 0;
}
int WSAGetLastError(void) { return WSAEWOULDBLOCK; }
int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds, struct timeval *timeout) {
  (void)nfds; (void)readfds; (void)writefds; (void)timeout;
  FD_ZERO(exceptfds);
  if (select_error) FD_SET(1, exceptfds);
  return select_timeout ? 0 : 1;
}
int connect(SOCKET s, const struct sockaddr *address, int length) {
  (void)s; (void)address; (void)length; return pending ? -1 : 0;
}
int closesocket(SOCKET s) { (void)s; closed++; return 0; }
int send(SOCKET s, const char *buffer, int length, int flags) {
  (void)s; (void)flags;
  send_calls++;
  if (fail_send && send_calls == 2) return -1;
  if (length > 7) length = 7;
  assert(sent_len + (size_t)length < sizeof(sent));
  memcpy(sent + sent_len, buffer, (size_t)length);
  sent_len += (size_t)length;
  sent[sent_len] = '\0';
  return length;
}
int recv(SOCKET s, char *buffer, int length, int flags) {
  (void)s; (void)flags;
  if (generate_signed_response && received == 0) make_signed_response();
  if (fail_recv && received >= 3) return -1;
  size_t remaining = incoming_len - received;
  if (!remaining) return 0;
  if (length > 3) length = 3;
  if ((size_t)length > remaining) length = (int)remaining;
  memcpy(buffer, incoming + received, (size_t)length);
  received += (size_t)length;
  return length;
}
int sendto(SOCKET s, const char *buffer, int length, int flags,
           const struct sockaddr *address, int address_length) {
  (void)s; (void)buffer; (void)length; (void)flags; (void)address; (void)address_length; return -1;
}
int recvfrom(SOCKET s, char *buffer, int length, int flags, struct sockaddr *address, int *address_length) {
  (void)s; (void)buffer; (void)length; (void)flags; (void)address; (void)address_length; return -1;
}
unsigned short htons(unsigned short value) { return value; }
unsigned long inet_addr(const char *text) { (void)text; return 1; }
char *inet_ntoa(struct in_addr address) { (void)address; return "127.0.0.1"; }

static void reset(const char *response) {
  incoming = response;
  incoming_len = strlen(response);
  received = sent_len = 0;
  sent[0] = '\0';
  send_calls = fail_send = fail_recv = closed = fail_timeout = pending = select_timeout = select_error = 0;
  generate_signed_response = tamper_response = repeat_random = constant_random = no_random = 0;
  fake_ticks = tick_increment = 0;
}

int main(void) {
  char out[64];
  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == 200);
  assert(strcmp(out, "{}") == 0 && send_calls > 1 && closed == 1);
  assert(strstr(sent, "\r\n\r\n{}") != NULL);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0 && closed == 0);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\n{}");
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(out[0] == '\0' && closed == 1);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  fail_send = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(closed == 1);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  fail_recv = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(out[0] == '\0' && closed == 1);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  fail_timeout = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(closed == 1 && send_calls == 0);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  pending = select_timeout = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(closed == 1 && send_calls == 0);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  pending = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == 200);
  assert(closed == 1);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  pending = select_error = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(closed == 1 && send_calls == 0);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  tick_increment = 1000;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(closed == 1 && out[0] == '\0');

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  cg360_set_signing_key("not-hex");
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0 && closed == 0);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  cg360_set_signing_key("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef0");
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0 && closed == 0);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  cg360_set_signing_key(test_key);
  generate_signed_response = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0);

  reset("");
  generate_signed_response = 1;
  assert(cg360_sync_time("127.0.0.1", 8088, "token") == 0);
  assert(strstr(sent, "\r\nX-CG-Ts: 0\r\n") != NULL);

  reset("");
  generate_signed_response = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == 200);
  assert(strstr(sent, "\r\nX-CG-Sig: ") != NULL);
  assert(strstr(sent, "\r\nX-CG-Ts: 1700000000000\r\n") != NULL);
  char captured[512];
  strcpy(captured, generated_response);

  reset(captured);
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(out[0] == '\0');

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(out[0] == '\0');

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  generate_signed_response = 1;
  tamper_response = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(out[0] == '\0');

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  repeat_random = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0 && closed == 1);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  constant_random = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0 && closed == 1);

  reset("");
  no_random = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0 && closed == 1);

  reset("");
  generate_signed_response = tamper_response = 1;
  assert(cg360_sync_time("127.0.0.1", 8088, "token") == -1);
  reset("");
  generate_signed_response = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0);

  reset("");
  fake_ticks = 1000;
  mock_utc += 1000;
  generate_signed_response = 1;
  assert(cg360_sync_time("127.0.0.1", 8088, "token") == 0);
  reset("");
  fake_ticks = 2000;
  generate_signed_response = 1;
  assert(cg360_sync_time("127.0.0.1", 8088, "token") == -1);
  reset("");
  fake_ticks = 3000;
  generate_signed_response = 1;
  assert(cg360_sync_time("127.0.0.1", 8088, "token") == -1);
  reset("");
  fake_ticks = 3000;
  generate_signed_response = 1;
  assert(cg360_request("127.0.0.1", 8088, "POST", "/test", "token", NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0);
  cg360_set_signing_key(NULL);

  reset("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
  assert(cg360_request("a-hostname-that-cannot-fit-the-host-header-buffer", 8088,
                       "POST", "/test", NULL, NULL, "{}", out, sizeof(out)) == -1);
  assert(send_calls == 0 && closed == 1);
  puts("Xbox transport mock checks passed");
  return 0;
}
