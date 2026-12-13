#include "cg_proto.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>

#define JSON_MAX_DEPTH 32

static const char *skip_ws(const char *p) {
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
  return p;
}

static int hex_value(char ch) {
  if (ch >= '0' && ch <= '9') return ch - '0';
  if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
  if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
  return -1;
}

/* Returns the next decoded byte and advances over one validated string escape.
 * Like cg_json, non-ASCII Unicode escapes are represented as '?'. */
static unsigned char string_char(const char **p) {
  unsigned char ch = (unsigned char)*(*p)++;
  if (ch != '\\') return ch;
  ch = (unsigned char)*(*p)++;
  switch (ch) {
    case '"': case '\\': case '/': return ch;
    case 'b': return '\b';
    case 'f': return '\f';
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'u': {
      unsigned value = 0;
      for (int i = 0; i < 4; i++) value = value * 16 + (unsigned)hex_value(*(*p)++);
      return value > 0 && value <= 127 ? (unsigned char)value : '?';
    }
    default: return '?';
  }
}

static const char *scan_string(const char *p) {
  if (*p++ != '"') return NULL;
  while (*p && *p != '"') {
    unsigned char ch = (unsigned char)*p++;
    if (ch < 0x20) return NULL;
    if (ch != '\\') continue;
    ch = (unsigned char)*p++;
    if (!ch) return NULL;
    if (ch == 'u') {
      for (int i = 0; i < 4; i++) {
        if (!*p || hex_value(*p++) < 0) return NULL;
      }
    } else if (ch != '"' && ch != '\\' && ch != '/' && ch != 'b' &&
               ch != 'f' && ch != 'n' && ch != 'r' && ch != 't') {
      return NULL;
    }
  }
  return *p == '"' ? p + 1 : NULL;
}

static const char *scan_number(const char *p) {
  if (*p == '-') p++;
  if (*p == '0') {
    p++;
  } else {
    if (*p < '1' || *p > '9') return NULL;
    do { p++; } while (*p >= '0' && *p <= '9');
  }
  if (*p == '.') {
    p++;
    if (*p < '0' || *p > '9') return NULL;
    do { p++; } while (*p >= '0' && *p <= '9');
  }
  if (*p == 'e' || *p == 'E') {
    p++;
    if (*p == '+' || *p == '-') p++;
    if (*p < '0' || *p > '9') return NULL;
    do { p++; } while (*p >= '0' && *p <= '9');
  }
  return p;
}

static const char *scan_value(const char *p, int depth) {
  p = skip_ws(p);
  if (*p == '"') return scan_string(p);
  if (*p == '-' || (*p >= '0' && *p <= '9')) return scan_number(p);
  if (strncmp(p, "true", 4) == 0) return p + 4;
  if (strncmp(p, "false", 5) == 0) return p + 5;
  if (strncmp(p, "null", 4) == 0) return p + 4;
  if (*p != '{' && *p != '[') return NULL;
  if (depth >= JSON_MAX_DEPTH) return NULL;
  int object = *p == '{';
  char close = object ? '}' : ']';
  p = skip_ws(p + 1);
  if (*p == close) return p + 1;
  for (;;) {
    if (object) {
      p = scan_string(p);
      if (!p) return NULL;
      p = skip_ws(p);
      if (*p != ':') return NULL;
      p = skip_ws(p + 1);
    }
    p = scan_value(p, depth + 1);
    if (!p) return NULL;
    p = skip_ws(p);
    if (*p == close) return p + 1;
    if (*p != ',') return NULL;
    p = skip_ws(p + 1);
  }
}

static int key_equals(const char *p, const char *end, const char *key) {
  p++;
  while (p < end - 1 && *key) {
    if (string_char(&p) != (unsigned char)*key++) return 0;
  }
  return p == end - 1 && *key == '\0';
}

/* Called only after the whole document has passed scan_value. */
static const char *member(const char *object, const char *key) {
  if (!object || *object != '{') return NULL;
  const char *p = skip_ws(object + 1);
  while (*p != '}') {
    const char *end = scan_string(p);
    const char *value = skip_ws(skip_ws(end) + 1);
    if (key_equals(p, end, key)) return value;
    p = skip_ws(scan_value(value, 0));
    if (*p == ',') p = skip_ws(p + 1);
  }
  return NULL;
}

static int read_string(const char *p, char *out, size_t capacity) {
  if (!p || *p != '"') return 0;
  const char *end = scan_string(p);
  size_t len = 0;
  p++;
  while (p < end - 1) {
    unsigned char ch = string_char(&p);
    if (len + 1 >= capacity) return 0;
    out[len++] = (char)ch;
  }
  out[len] = '\0';
  return 1;
}

static int read_nonnegative(const char *p, int64_t max, int64_t *out) {
  if (!p || *p < '0' || *p > '9') return 0;
  int64_t value = 0;
  do {
    int digit = *p++ - '0';
    if (value > (max - digit) / 10) return 0;
    value = value * 10 + digit;
  } while (*p >= '0' && *p <= '9');
  if (*p == '.' || *p == 'e' || *p == 'E') return 0;
  *out = value;
  return 1;
}

static int optional_string(const char *object, const char *key, char *out, size_t size) {
  const char *p = member(object, key);
  return !p || read_string(p, out, size);
}

static int optional_long(const char *object, const char *key, long *out) {
  const char *p = member(object, key);
  int64_t value;
  if (!p) return 1;
  if (!read_nonnegative(p, LONG_MAX, &value)) return 0;
  *out = (long)value;
  return 1;
}

static int read_warns(const char *p, cg_poll_response *out) {
  if (!p) return 1;
  if (*p != '[') return 0;
  p = skip_ws(p + 1);
  while (*p != ']') {
    int64_t value;
    if (!read_nonnegative(p, 1440, &value)) return 0;
    if (out->warn_count < CG_MAX_WARN) out->warn_thresholds[out->warn_count++] = (long)value;
    p = skip_ws(scan_value(p, 0));
    if (*p == ',') p = skip_ws(p + 1);
  }
  return 1;
}

static int read_commands(const char *p, cg_poll_response *out) {
  if (!p) return 1;
  if (*p != '[') return 0;
  p = skip_ws(p + 1);
  while (*p != ']') {
    if (*p != '{') return 0;
    if (out->command_count < CG_MAX_COMMANDS) {
      cg_command *cmd = &out->commands[out->command_count++];
      if (!optional_string(p, "type", cmd->type, sizeof(cmd->type)) ||
          !optional_string(p, "id", cmd->id, sizeof(cmd->id))) return 0;
    }
    p = skip_ws(scan_value(p, 0));
    if (*p == ',') p = skip_ws(p + 1);
  }
  return 1;
}

static int parse_poll(const char *json, cg_poll_response *out) {
  memset(out, 0, sizeof(*out));
  if (!json) return 0;
  const char *root = skip_ws(json);
  if (*root != '{') return 0;
  const char *end = scan_value(root, 0);
  if (!end || *skip_ws(end)) return 0;

  const char *eff = member(root, "effective");
  if (!eff || *eff != '{' ||
      !read_string(member(eff, "state"), out->state, sizeof(out->state)) ||
      !optional_string(eff, "reason", out->reason, sizeof(out->reason)) ||
      !optional_long(eff, "secondsToNextBoundary", &out->secs_to_boundary) ||
      !optional_long(eff, "quotaRemainingMin", &out->quota_remaining_min) ||
      !optional_long(eff, "graceSeconds", &out->grace_seconds) ||
      !read_warns(member(eff, "warnThresholdsMin"), out)) return 0;

  memcpy(out->enforcement, "hard", 5);
  if (!optional_string(eff, "enforcement", out->enforcement, sizeof(out->enforcement))) return 0;
  if (strcmp(out->state, "ALLOWED") && strcmp(out->state, "WARNING") &&
      strcmp(out->state, "GRACE") && strcmp(out->state, "LOCKED")) return 0;
  if (strcmp(out->enforcement, "hard") && strcmp(out->enforcement, "soft")) return 0;

  const char *auth = member(root, "authoritative");
  if (auth) {
    if (*auth != '{') return 0;
    const char *utc = member(auth, "utcMs");
    if ((utc && !read_nonnegative(utc, INT64_MAX, &out->authoritative_utc_ms)) ||
        !optional_string(auth, "source", out->auth_source, sizeof(out->auth_source))) return 0;
  }
  if (!read_commands(member(root, "commands"), out)) return 0;
  out->ok = 1;
  return 1;
}

int cg_proto_parse_poll(const char *json, cg_poll_response *out) {
  if (!out) return 0;
  memset(out, 0, sizeof(*out));
  cg_poll_response parsed;
  if (!parse_poll(json, &parsed)) return 0;
  *out = parsed;
  return 1;
}

int cg_proto_parse_time(const char *json, int64_t *utc_ms) {
  if (!json || !utc_ms) return 0;
  const char *root = skip_ws(json);
  if (*root != '{') return 0;
  const char *end = scan_value(root, 0);
  if (!end || *skip_ws(end)) return 0;
  int64_t value;
  if (!read_nonnegative(member(root, "utcMs"), INT64_MAX, &value) || value == 0) return 0;
  *utc_ms = value;
  return 1;
}

static int parse_receipt(const char *json, const char *expected_id,
                         const char *id_key, const char *expected_status) {
  if (!json || !cg_proto_usage_id_valid(expected_id)) return 0;
  const char *root = skip_ws(json);
  if (*root != '{') return 0;
  const char *end = scan_value(root, 0);
  if (!end || *skip_ws(end)) return 0;

  int have_id = 0, have_status = 0;
  char id[37], status[16];
  const char *p = skip_ws(root + 1);
  while (*p != '}') {
    const char *key_end = scan_string(p);
    const char *value = skip_ws(skip_ws(key_end) + 1);
    if (key_equals(p, key_end, id_key)) {
      if (have_id || !read_string(value, id, sizeof(id))) return 0;
      have_id = 1;
    } else if (key_equals(p, key_end, "status")) {
      if (have_status || !read_string(value, status, sizeof(status))) return 0;
      have_status = 1;
    }
    p = skip_ws(scan_value(value, 0));
    if (*p == ',') p = skip_ws(p + 1);
  }
  return have_id && have_status && strcmp(id, expected_id) == 0 &&
      strcmp(status, expected_status) == 0;
}

int cg_proto_parse_usage_receipt(const char *json, const char *report_id) {
  return parse_receipt(json, report_id, "reportId", "unresolved");
}

int cg_proto_parse_offline_override_receipt(const char *json, const char *override_id) {
  return parse_receipt(json, override_id, "overrideId", "retained");
}
