# agent-core — portable C, shared by the Wii and Xbox 360 agents.
# `make test` builds and runs the host unit suite with the system C compiler.

CC ?= gcc
CFLAGS ?= -std=c99 -Wall -Wextra -O2 -Iinclude -Itest
SRC = src/cg_json.c src/cg_proto.c src/cg_poll_parse.c src/cg_agent.c src/cg_enforce.c src/cg_http.c src/cg_hmac.c src/cg_sign.c src/cg_outbox.c src/cg_usage_meter.c src/cg_journal.c
TESTSRC = test/test_main.c test/test_json.c test/test_proto.c test/test_agent.c test/test_enforce.c test/test_http.c test/test_hmac.c test/test_outbox.c test/test_usage_meter.c test/test_journal.c
BUILD = build

# Experimental offline PIN verifier: Argon2 reference release 20190702,
# commit 62358ba2123abd17fccf2a108a301d4b52c01a7c (CC0-1.0 or Apache-2.0).
ARGON2 = third_party/argon2
PIN_SRC = src/cg_offline_pin.c src/cg_offline_override.c src/cg_offline_session.c src/cg_session_journal.c src/cg_journal.c src/cg_usage_meter.c \
	src/cg_outbox.c src/cg_http.c src/cg_sign.c src/cg_hmac.c src/cg_poll_parse.c src/cg_proto.c \
	$(ARGON2)/src/argon2.c $(ARGON2)/src/core.c \
	$(ARGON2)/src/ref.c $(ARGON2)/src/encoding.c $(ARGON2)/src/blake2/blake2b.c
PIN_FLAGS = -DARGON2_NO_THREADS -Wno-type-limits -I$(ARGON2)/include -I$(ARGON2)/src

.PHONY: test pin-test tool clean
test:
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SRC) $(TESTSRC) -o $(BUILD)/cgtest
	$(BUILD)/cgtest

pin-test:
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(PIN_FLAGS) $(PIN_SRC) test/test_offline_pin.c test/test_offline_session.c test/test_session_journal.c -o $(BUILD)/cgtest-pin
	$(BUILD)/cgtest-pin

# Cross-language check tool: parses a Hub /agent/poll response from stdin.
tool:
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SRC) tools/cg_parse_tool.c -o $(BUILD)/cg_parse_tool

clean:
	rm -rf $(BUILD)
