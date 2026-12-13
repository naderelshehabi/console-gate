/*
 * cg_http — portable HTTP/1.1 request building and response splitting, so the
 * platform net layers (libogc on Wii, Winsock/XNet on the 360) only do socket
 * I/O. Pure string operations, host-unit-tested. Shared via agent-core.
 */
#ifndef CG_HTTP_H
#define CG_HTTP_H

#include <stddef.h>

/* Build a complete HTTP/1.1 request (headers + body) into `buf`. `token` and
 * `pin_session` are optional (NULL to omit). `extra_headers`, if non-NULL, is
 * inserted verbatim (each line CRLF-terminated) — used for the X-CG-* signing
 * headers. `json_body` may be NULL/empty. Always sends Connection: close.
 * Returns the byte length written (excluding NUL), or -1 on overflow. */
int cg_http_build_request(char *buf, int buflen, const char *method, const char *path,
                          const char *host, const char *token, const char *pin_session,
                          const char *extra_headers, const char *json_body);

/* Parse the numeric status code from an HTTP response's status line. 0 if absent. */
int cg_http_status(const char *response);

/* Return a pointer into `response` at the start of the body (after the CRLFCRLF
 * header terminator), or NULL if no body separator is present. */
const char *cg_http_find_body(const char *response);

/* Validate a complete, unchunked response with one Content-Length header and
 * copy its entire body. Returns its status, or -1 for invalid/incomplete data
 * or insufficient output space. The input need not be NUL-terminated. */
int cg_http_parse_response(const char *response, size_t response_len,
                           char *body, size_t body_capacity);

/* As above, but require one valid Hub MAC bound to the exact signed request.
 * The caller must use a fresh, unpredictable request nonce. */
int cg_http_parse_signed_response(const char *response, size_t response_len,
                                  char *body, size_t body_capacity, const char *key_hex,
                                  const char *method, const char *path, const char *request_body,
                                  const char *nonce, const char *ts);

#endif /* CG_HTTP_H */
