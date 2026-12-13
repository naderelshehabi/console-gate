#ifndef CG_BUFFER_H
#define CG_BUFFER_H

#include <stddef.h>
#include <string.h>

static int cg_buffer_append(char *buf, size_t capacity, size_t *length, const char *text) {
  size_t n = strlen(text);
  if (*length >= capacity || n >= capacity - *length) return 0;
  memcpy(buf + *length, text, n);
  *length += n;
  buf[*length] = '\0';
  return 1;
}

#endif
