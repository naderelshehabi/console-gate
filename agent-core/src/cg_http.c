#include "cg_http.h"
#include "cg_sign.h"
#include "cg_buffer.h"
#include <limits.h>
#include <string.h>
#include <stdint.h>

int cg_http_build_request(char *buf, int buflen, const char *method, const char *path,
                          const char *host, const char *token, const char *pin_session,
                          const char *extra_headers, const char *json_body) {
  if (!buf || buflen <= 0 || !method || !path || !host) return -1;
  buf[0] = '\0';
  const char *parts[] = { method, path, host, token, pin_session };
  for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
    if (parts[i] && (strchr(parts[i], '\r') || strchr(parts[i], '\n'))) return -1;
  }
  size_t body_len = json_body ? strlen(json_body) : 0;
  if (body_len > INT_MAX) return -1;
  char digits[3 * sizeof(size_t) + 1];
  size_t count = 0, number = body_len;
  do { digits[count++] = (char)('0' + number % 10); number /= 10; } while (number);
  for (size_t i = 0; i < count / 2; i++) {
    char tmp = digits[i]; digits[i] = digits[count - 1 - i]; digits[count - 1 - i] = tmp;
  }
  digits[count] = '\0';
  size_t n = 0, capacity = (size_t)buflen;
  if (!cg_buffer_append(buf, capacity, &n, method) ||
      !cg_buffer_append(buf, capacity, &n, " ") ||
      !cg_buffer_append(buf, capacity, &n, path) ||
      !cg_buffer_append(buf, capacity, &n, " HTTP/1.1\r\nHost: ") ||
      !cg_buffer_append(buf, capacity, &n, host) ||
      !cg_buffer_append(buf, capacity, &n, "\r\nConnection: close\r\n") ||
      (token && (!cg_buffer_append(buf, capacity, &n, "Authorization: Bearer ") ||
                 !cg_buffer_append(buf, capacity, &n, token) ||
                 !cg_buffer_append(buf, capacity, &n, "\r\n"))) ||
      (pin_session && (!cg_buffer_append(buf, capacity, &n, "X-Pin-Session: ") ||
                       !cg_buffer_append(buf, capacity, &n, pin_session) ||
                       !cg_buffer_append(buf, capacity, &n, "\r\n"))) ||
      (extra_headers && !cg_buffer_append(buf, capacity, &n, extra_headers)) ||
      !cg_buffer_append(buf, capacity, &n, "Content-Type: application/json\r\nContent-Length: ") ||
      !cg_buffer_append(buf, capacity, &n, digits) ||
      !cg_buffer_append(buf, capacity, &n, "\r\n\r\n") ||
      (json_body && !cg_buffer_append(buf, capacity, &n, json_body))) {
    buf[0] = '\0';
    return -1;
  }
  return (int)n;
}

int cg_http_status(const char *response) {
  if (!response) return 0;
  const char *sp = strchr(response, ' ');
  if (!sp) return 0;
  while (*sp == ' ') sp++;
  if (sp[0] < '1' || sp[0] > '5' || sp[1] < '0' || sp[1] > '9' ||
      sp[2] < '0' || sp[2] > '9' ||
      (sp[3] != ' ' && sp[3] != '\r' && sp[3] != '\n' && sp[3] != '\0')) return 0;
  return (sp[0] - '0') * 100 + (sp[1] - '0') * 10 + sp[2] - '0';
}

const char *cg_http_find_body(const char *response) {
  if (!response) return NULL;
  const char *sep = strstr(response, "\r\n\r\n");
  if (sep) return sep + 4;
  /* Tolerate bare-LF terminators. */
  sep = strstr(response, "\n\n");
  if (sep) return sep + 2;
  return NULL;
}

static int header_name_equals(const char *name, size_t len, const char *expected) {
  size_t i = 0;
  for (; i < len && expected[i]; i++) {
    char ch = name[i];
    if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + ('a' - 'A'));
    if (ch != expected[i]) return 0;
  }
  return i == len && expected[i] == '\0';
}

static int parse_response(const char *response, size_t response_len,
                          char *body, size_t body_capacity, char *signature) {
  if (!response || !body || body_capacity == 0) return -1;
  body[0] = '\0';
  if (response_len < 14 || (memcmp(response, "HTTP/1.1 ", 9) != 0 &&
                            memcmp(response, "HTTP/1.0 ", 9) != 0)) return -1;
  if (response[9] < '1' || response[9] > '5' ||
      response[10] < '0' || response[10] > '9' ||
      response[11] < '0' || response[11] > '9' ||
      (response[12] != ' ' && response[12] != '\r')) return -1;
  int status = (response[9] - '0') * 100 + (response[10] - '0') * 10 + response[11] - '0';
  size_t pos = 12;
  while (pos + 1 < response_len && response[pos] != '\r') {
    if ((unsigned char)response[pos] < 0x20 && response[pos] != '\t') return -1;
    pos++;
  }
  if (pos + 1 >= response_len || response[pos + 1] != '\n') return -1;
  pos += 2;
  int have_length = 0;
  int have_signature = 0;
  size_t content_length = 0;
  for (;;) {
    if (pos + 1 >= response_len) return -1;
    if (response[pos] == '\r' && response[pos + 1] == '\n') {
      pos += 2;
      break;
    }
    size_t start = pos;
    while (pos < response_len && response[pos] != ':' && response[pos] != '\r') {
      unsigned char ch = (unsigned char)response[pos];
      if (ch <= 0x20 || ch >= 0x7f) return -1;
      pos++;
    }
    if (pos == start || pos >= response_len || response[pos] != ':') return -1;
    size_t name_len = pos - start;
    pos++;
    while (pos < response_len && (response[pos] == ' ' || response[pos] == '\t')) pos++;
    size_t value_start = pos;
    while (pos + 1 < response_len && response[pos] != '\r') {
      unsigned char ch = (unsigned char)response[pos];
      if (ch < 0x20 && ch != '\t') return -1;
      pos++;
    }
    if (pos + 1 >= response_len || response[pos + 1] != '\n') return -1;
    size_t value_end = pos;
    while (value_end > value_start &&
           (response[value_end - 1] == ' ' || response[value_end - 1] == '\t')) value_end--;
    if (header_name_equals(response + start, name_len, "transfer-encoding")) return -1;
    if (signature && header_name_equals(response + start, name_len, "x-cg-response-sig")) {
      if (have_signature || value_end - value_start != 64) return -1;
      memcpy(signature, response + value_start, 64);
      signature[64] = '\0';
      have_signature = 1;
    }
    if (header_name_equals(response + start, name_len, "content-length")) {
      if (have_length || value_start == value_end) return -1;
      have_length = 1;
      for (size_t i = value_start; i < value_end; i++) {
        if (response[i] < '0' || response[i] > '9') return -1;
        size_t digit = (size_t)(response[i] - '0');
        if (content_length > (SIZE_MAX - digit) / 10) return -1;
        content_length = content_length * 10 + digit;
      }
    }
    pos += 2;
  }
  if (!have_length || (signature && !have_signature) ||
      content_length != response_len - pos || content_length >= body_capacity) return -1;
  for (size_t i = 0; i < content_length; i++) if (response[pos + i] == '\0') return -1;
  memcpy(body, response + pos, content_length);
  body[content_length] = '\0';
  return status;
}

int cg_http_parse_response(const char *response, size_t response_len,
                           char *body, size_t body_capacity) {
  return parse_response(response, response_len, body, body_capacity, NULL);
}

int cg_http_parse_signed_response(const char *response, size_t response_len,
                                  char *body, size_t body_capacity, const char *key_hex,
                                  const char *method, const char *path, const char *request_body,
                                  const char *nonce, const char *ts) {
  char signature[65];
  int status = parse_response(response, response_len, body, body_capacity, signature);
  if (status < 0) return -1;
  if (!cg_verify_response(key_hex, method, path, request_body, nonce, ts, status, body, signature)) {
    body[0] = '\0';
    return -1;
  }
  return status;
}
