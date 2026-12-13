#include "cg_proto.h"
#include <stddef.h>

typedef struct {
  char *buf;
  size_t len;
  size_t capacity;
  int failed;
} poll_writer;

static void put_char(poll_writer *writer, char ch) {
  if (writer->failed) return;
  if (writer->len >= writer->capacity - 1) {
    writer->failed = 1;
    return;
  }
  writer->buf[writer->len++] = ch;
}

static void put_text(poll_writer *writer, const char *text) {
  while (*text && !writer->failed) put_char(writer, *text++);
}

static void put_uint(poll_writer *writer, uint64_t value) {
  char digits[20];
  size_t count = 0;
  do {
    digits[count++] = (char)('0' + value % 10);
    value /= 10;
  } while (value);
  while (count) put_char(writer, digits[--count]);
}

static void put_json_string(poll_writer *writer, const char *text) {
  static const char hex[] = "0123456789abcdef";
  put_char(writer, '"');
  while (*text && !writer->failed) {
    unsigned char ch = (unsigned char)*text++;
    if (ch == '"' || ch == '\\') {
      put_char(writer, '\\');
      put_char(writer, (char)ch);
    } else if (ch < 0x20) {
      put_text(writer, "\\u00");
      put_char(writer, hex[ch >> 4]);
      put_char(writer, hex[ch & 15]);
    } else {
      put_char(writer, (char)ch);
    }
  }
  put_char(writer, '"');
}

int cg_proto_build_poll(const cg_poll_request *req, char *buf, int buflen) {
  if (!req || !buf || buflen <= 0) return -1;
  buf[0] = '\0';
  if (req->minutes_used_delta < 0) return -1;

  poll_writer writer = {buf, 0, (size_t)buflen, 0};
  put_text(&writer, "{\"minutesUsedDelta\":");
  put_uint(&writer, (uint64_t)req->minutes_used_delta);
  if (req->local_utc_guess >= 0) {
    put_text(&writer, ",\"localUtcGuess\":");
    put_uint(&writer, (uint64_t)req->local_utc_guess);
  }
  if (req->state) {
    put_text(&writer, ",\"state\":");
    put_json_string(&writer, req->state);
  }
  if (req->agent_version) {
    put_text(&writer, ",\"agentVersion\":");
    put_json_string(&writer, req->agent_version);
  }
  if (req->is_playing >= 0) {
    put_text(&writer, req->is_playing ? ",\"isPlaying\":true" : ",\"isPlaying\":false");
  }
  put_char(&writer, '}');
  if (writer.failed) {
    buf[0] = '\0';
    return -1;
  }
  buf[writer.len] = '\0';
  return (int)writer.len;
}

int cg_proto_usage_id(const uint8_t random_bytes[16], char out[37]) {
  static const char hex[] = "0123456789abcdef";
  if (!random_bytes || !out) return 0;
  size_t pos = 0;
  for (size_t i = 0; i < 16; i++) {
    uint8_t b = random_bytes[i];
    if (i == 6) b = (uint8_t)((b & 0x0f) | 0x40);
    if (i == 8) b = (uint8_t)((b & 0x3f) | 0x80);
    if (i == 4 || i == 6 || i == 8 || i == 10) out[pos++] = '-';
    out[pos++] = hex[b >> 4];
    out[pos++] = hex[b & 15];
  }
  out[pos] = '\0';
  return 1;
}

int cg_proto_usage_id_valid(const char *id) {
  if (!id) return 0;
  for (size_t i = 0; i < 36; i++) {
    char ch = id[i];
    if (!ch) return 0;
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (ch != '-') return 0;
    } else if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
      return 0;
    }
  }
  return id[36] == '\0' && id[14] == '4' &&
      (id[19] == '8' || id[19] == '9' || id[19] == 'a' || id[19] == 'b');
}

int cg_proto_build_usage(const char *report_id, int minutes, char *buf, int buflen) {
  if (!buf || buflen <= 0) return -1;
  buf[0] = '\0';
  if (!cg_proto_usage_id_valid(report_id) || minutes < 1 || minutes > 1440) return -1;
  poll_writer writer = {buf, 0, (size_t)buflen, 0};
  put_text(&writer, "{\"reportId\":");
  put_json_string(&writer, report_id);
  put_text(&writer, ",\"minutes\":");
  put_uint(&writer, (uint64_t)minutes);
  put_char(&writer, '}');
  if (writer.failed) {
    buf[0] = '\0';
    return -1;
  }
  buf[writer.len] = '\0';
  return (int)writer.len;
}

int cg_proto_build_offline_override(const char *override_id, uint32_t duration_minutes,
                                   char *buf, int buflen) {
  if (!buf || buflen <= 0) return -1;
  buf[0] = '\0';
  if (!cg_proto_usage_id_valid(override_id) ||
      (duration_minutes != 15 && duration_minutes != 30 &&
       duration_minutes != 60 && duration_minutes != 120)) return -1;
  poll_writer writer = {buf, 0, (size_t)buflen, 0};
  put_text(&writer, "{\"overrideId\":");
  put_json_string(&writer, override_id);
  put_text(&writer, ",\"durationMinutes\":");
  put_uint(&writer, duration_minutes);
  put_char(&writer, '}');
  if (writer.failed) {
    buf[0] = '\0';
    return -1;
  }
  buf[writer.len] = '\0';
  return (int)writer.len;
}
