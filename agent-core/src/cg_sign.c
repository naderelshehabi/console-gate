#include "cg_sign.h"
#include "cg_hmac.h"
#include "cg_buffer.h"
#include <string.h>

static int uppercase_method(const char *method, char *out, size_t capacity) {
  size_t i = 0;
  for (; method[i] && i + 1 < capacity; i++) {
    char ch = method[i];
    out[i] = ch >= 'a' && ch <= 'z' ? (char)(ch - ('a' - 'A')) : ch;
  }
  if (method[i]) return 0;
  out[i] = '\0';
  return 1;
}

int cg_sign(const char *key_hex, const char *method, const char *path, const char *body,
            const char *nonce, const char *ts, char *out_hex) {
  if (!key_hex || !method || !path || !nonce || !ts || !out_hex) return -1;
  const char *b = body ? body : "";

  /* SHA-256 of the body -> hex. */
  uint8_t bh[32];
  char bh_hex[65];
  cg_sha256((const uint8_t *)b, strlen(b), bh);
  cg_hex_encode(bh, 32, bh_hex);

  /* Build the canonical string with the method uppercased. */
  char canonical[1024];
  char upper[16];
  size_t n = 0;
  if (!uppercase_method(method, upper, sizeof(upper)) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, upper) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, path) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, bh_hex) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, nonce) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, ts)) return -1;

  /* Decode the signing key and HMAC the canonical string. */
  uint8_t key[64];
  int keylen = cg_hex_decode(key_hex, key, sizeof(key));
  if (keylen < 0) return -1;

  uint8_t mac[32];
  cg_hmac_sha256(key, (size_t)keylen, (const uint8_t *)canonical, n, mac);
  cg_hex_encode(mac, 32, out_hex);
  return 0;
}

int cg_sign_request_headers(const char *key_hex, const char *method, const char *path,
                            const char *body, const char *nonce, const char *ts,
                            char *out, int outlen) {
  char sig[65];
  if (!out || outlen <= 0) return -1;
  out[0] = '\0';
  if (cg_sign(key_hex, method, path, body, nonce, ts, sig) != 0) return -1;
  size_t n = 0;
  if (!cg_buffer_append(out, (size_t)outlen, &n, "X-CG-Nonce: ") ||
      !cg_buffer_append(out, (size_t)outlen, &n, nonce) ||
      !cg_buffer_append(out, (size_t)outlen, &n, "\r\nX-CG-Ts: ") ||
      !cg_buffer_append(out, (size_t)outlen, &n, ts) ||
      !cg_buffer_append(out, (size_t)outlen, &n, "\r\nX-CG-Sig: ") ||
      !cg_buffer_append(out, (size_t)outlen, &n, sig) ||
      !cg_buffer_append(out, (size_t)outlen, &n, "\r\n")) {
    out[0] = '\0';
    return -1;
  }
  return (int)n;
}

int cg_verify_response(const char *key_hex, const char *method, const char *path,
                       const char *request_body, const char *nonce, const char *ts,
                       int status, const char *response_body, const char *response_sig) {
  if (!key_hex || !method || !path || !nonce || !ts || !response_body || !response_sig ||
      status < 100 || status > 599 || strlen(response_sig) != 64) return 0;
  uint8_t key[32], given[32], request_hash[32], response_hash[32], expected[32];
  if (cg_hex_decode(key_hex, key, sizeof(key)) != 32 ||
      cg_hex_decode(response_sig, given, sizeof(given)) != 32) return 0;
  const char *request = request_body ? request_body : "";
  cg_sha256((const uint8_t *)request, strlen(request), request_hash);
  cg_sha256((const uint8_t *)response_body, strlen(response_body), response_hash);
  char request_hex[65], response_hex[65], upper[16], canonical[1024];
  cg_hex_encode(request_hash, 32, request_hex);
  cg_hex_encode(response_hash, 32, response_hex);
  char status_text[4] = { (char)('0' + status / 100), (char)('0' + status / 10 % 10),
                          (char)('0' + status % 10), '\0' };
  size_t n = 0;
  if (!uppercase_method(method, upper, sizeof(upper)) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "CG-RESPONSE-V1\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, upper) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, path) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, request_hex) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, nonce) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, ts) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, status_text) ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, "\n") ||
      !cg_buffer_append(canonical, sizeof(canonical), &n, response_hex)) return 0;
  cg_hmac_sha256(key, sizeof(key), (const uint8_t *)canonical, n, expected);
  unsigned int difference = 0;
  for (size_t i = 0; i < sizeof(expected); i++) difference |= (unsigned int)(expected[i] ^ given[i]);
  return difference == 0;
}
