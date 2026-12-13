# ConsoleGate Xbox 360 agent.
#
# The real plugin (cg_agent.xex) is built with the Microsoft Xbox 360 XDK (XeDK)
# and its Visual Studio integration, with _XBOX defined — that toolchain is not a
# plain Make/gcc build and is not present in CI.
#
# `make check` host-compiles the NON-XDK code paths (platform code is under
# #ifdef _XBOX) against agent-core, to catch integration/type errors early.

CC ?= gcc
CFLAGS ?= -std=c99 -Wall -Wextra -I../agent-core/include -Iplugin
BUILD = build

.PHONY: check net-test xsdk-check xsdk-xenia-smoke xsdk-xenia-network xsdk-xenia-pin xsdk-xenia-storage xsdk-xenia-journal-storage xsdk-xenia-pin-plugin clean
check:
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c plugin/main.c -o $(BUILD)/main.o
	$(CC) $(CFLAGS) -c plugin/net.c  -o $(BUILD)/net.o
	@echo "host compile-check OK (non-XDK paths)"

net-test:
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -D_XBOX -Itest/fake-xdk plugin/net.c ../agent-core/src/cg_http.c \
		../agent-core/src/cg_sign.c ../agent-core/src/cg_hmac.c ../agent-core/src/cg_poll_parse.c ../agent-core/src/cg_proto.c \
		test/test_net.c -o $(BUILD)/test-net
	$(BUILD)/test-net

# Link-only compatibility probe; the ELF is not an installable console XEX.
xsdk-check:
	@test -n "$(XSDK_ROOT)" && test -n "$(XSDK_TOOLCHAIN)" || \
		(echo "Set XSDK_ROOT and XSDK_TOOLCHAIN to the built xsdk checkout and compiler"; exit 1)
	@test -f "$(XSDK_ROOT)/build/libxsdk_plugin.a" || \
		(echo "Build xsdk's libxsdk_plugin.a first"; exit 1)
	@mkdir -p $(BUILD)/xsdk-check
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-I../agent-core/include -I"$(XSDK_ROOT)/include" -c test/xsdk_parse_probe.c -o $(BUILD)/xsdk-check/probe.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-I../agent-core/include -c ../agent-core/src/cg_poll_parse.c -o $(BUILD)/xsdk-check/parser.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns -ffunction-sections -fdata-sections \
		-I../agent-core/include -c ../agent-core/src/cg_proto.c -o $(BUILD)/xsdk-check/builder.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-I../agent-core/include -c ../agent-core/src/cg_sign.c -o $(BUILD)/xsdk-check/sign.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-I../agent-core/include -c ../agent-core/src/cg_hmac.c -o $(BUILD)/xsdk-check/hmac.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-I../agent-core/include -c ../agent-core/src/cg_http.c -o $(BUILD)/xsdk-check/http.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-I../agent-core/include -c ../agent-core/src/cg_enforce.c -o $(BUILD)/xsdk-check/enforce.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns -ffunction-sections \
		-I../agent-core/include -c ../agent-core/src/cg_outbox.c -o $(BUILD)/xsdk-check/outbox.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns -ffunction-sections \
		-I../agent-core/include -c ../agent-core/src/cg_usage_meter.c -o $(BUILD)/xsdk-check/meter.o
	@"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-nm" -u $(BUILD)/xsdk-check/parser.o > $(BUILD)/xsdk-check/parser-undefined.txt
	@if grep -Eq '[[:space:]](malloc|calloc|realloc|free|strtod|__[[:alnum:]_]*(df|sf)[[:alnum:]_]*)$$' \
		$(BUILD)/xsdk-check/parser-undefined.txt; then \
		echo "Parser unexpectedly depends on heap allocation or floating-point parsing"; exit 1; fi
	@"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-nm" -u $(BUILD)/xsdk-check/builder.o > $(BUILD)/xsdk-check/builder-undefined.txt
	@if grep -Eq '[[:space:]](malloc|calloc|realloc|free|snprintf|strtod|__[[:alnum:]_]*(df|sf)[[:alnum:]_]*)$$' \
		$(BUILD)/xsdk-check/builder-undefined.txt; then \
		echo "Builder unexpectedly depends on heap allocation, formatting, or floating point"; exit 1; fi
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -static -nostdlib -T "$(XSDK_ROOT)/src/xsdk_plugin.ld" \
		-Wl,--defsym=xsdk_plugin_base=0x90000000 -o $(BUILD)/xsdk-check/probe.elf \
		$(BUILD)/xsdk-check/probe.o $(BUILD)/xsdk-check/parser.o $(BUILD)/xsdk-check/builder.o \
		$(BUILD)/xsdk-check/sign.o $(BUILD)/xsdk-check/hmac.o $(BUILD)/xsdk-check/http.o \
		$(BUILD)/xsdk-check/enforce.o $(BUILD)/xsdk-check/outbox.o $(BUILD)/xsdk-check/meter.o \
		"$(XSDK_ROOT)/build/libxsdk_plugin.a" -lc -lgcc
	@"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-objdump" -d $(BUILD)/xsdk-check/probe.elf | \
		python3 "$(XSDK_ROOT)/tools/check_plugin.py"
	@echo "xsdk poll codec, HTTP and signing link check OK (not an XEX; do not install)"

# A standalone emulator-only title, not a resident plugin or a console build.
xsdk-xenia-smoke: xsdk-check
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-I../agent-core/include -I"$(XSDK_ROOT)/include" -c test/xenia_codec_smoke.c -o $(BUILD)/xsdk-check/xenia-smoke.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -static -nostdlib -T "$(XSDK_ROOT)/src/xsdk.ld" \
		-o $(BUILD)/xsdk-check/xenia-smoke.elf $(BUILD)/xsdk-check/xenia-smoke.o \
		$(BUILD)/xsdk-check/parser.o $(BUILD)/xsdk-check/builder.o \
		$(BUILD)/xsdk-check/sign.o $(BUILD)/xsdk-check/hmac.o $(BUILD)/xsdk-check/http.o \
		$(BUILD)/xsdk-check/enforce.o $(BUILD)/xsdk-check/outbox.o $(BUILD)/xsdk-check/meter.o \
		"$(XSDK_ROOT)/build/libxsdk_plugin.a" -lc -lgcc
	python3 "$(XSDK_ROOT)/tools/elf2xex.py" --title-id 43474731 --title-name "ConsoleGate Xenia smoke" \
		$(BUILD)/xsdk-check/xenia-smoke.elf $(BUILD)/xsdk-check/xenia-only-do-not-install.xex
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-I../agent-core/include -I"$(XSDK_ROOT)/include" -c test/xenia_plugin_smoke.c -o $(BUILD)/xsdk-check/xenia-plugin.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -static -nostdlib -T "$(XSDK_ROOT)/src/xsdk_plugin.ld" \
		-Wl,--gc-sections -Wl,--defsym=xsdk_plugin_base=0x90000000 -o $(BUILD)/xsdk-check/xenia-plugin.elf \
		$(BUILD)/xsdk-check/xenia-plugin.o $(BUILD)/xsdk-check/parser.o $(BUILD)/xsdk-check/builder.o \
		$(BUILD)/xsdk-check/enforce.o $(BUILD)/xsdk-check/outbox.o $(BUILD)/xsdk-check/meter.o \
		"$(XSDK_ROOT)/build/libxsdk_plugin.a" -lc -lgcc
	@"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-objdump" -d $(BUILD)/xsdk-check/xenia-plugin.elf | \
		python3 "$(XSDK_ROOT)/tools/check_plugin.py"
	python3 "$(XSDK_ROOT)/tools/elf2xex.py" --dll 0x90000000 \
		$(BUILD)/xsdk-check/xenia-plugin.elf $(BUILD)/xsdk-check/xenia-plugin-do-not-install.xex
	@echo "Emulator-only test title and plugin built; never install them on a console"

# The local test harness supplies the ephemeral loopback port.
xsdk-xenia-network: xsdk-xenia-pin
	@test -n "$(XENIA_HUB_PORT)" || (echo "Set XENIA_HUB_PORT to the local test Hub port"; exit 1)
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 -Wall -Wextra -Werror \
		-msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-DCG_XENIA_TEST_PORT=$(XENIA_HUB_PORT) -I../agent-core/include -I"$(XSDK_ROOT)/include" \
		-c test/xenia_network_smoke.c -o $(BUILD)/xsdk-check/xenia-network.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -static -nostdlib -T "$(XSDK_ROOT)/src/xsdk.ld" \
		-Wl,--gc-sections -Wl,--wrap=malloc -Wl,--wrap=free \
		-o $(BUILD)/xsdk-check/xenia-network.elf $(BUILD)/xsdk-check/xenia-network.o \
		$(BUILD)/xsdk-check/http.o $(BUILD)/xsdk-check/sign.o $(BUILD)/xsdk-check/hmac.o \
		$(BUILD)/xsdk-check/parser.o $(BUILD)/xsdk-check/builder.o $(BUILD)/xsdk-check/outbox.o \
		$(BUILD)/xsdk-check/meter.o $(BUILD)/xsdk-check/pin-cg_offline_pin.o \
		$(BUILD)/xsdk-check/pin-cg_offline_override.o $(BUILD)/xsdk-check/pin-cg_offline_session.o \
		$(BUILD)/xsdk-check/pin-cg_session_journal.o $(BUILD)/xsdk-check/pin-cg_journal.o \
		$(BUILD)/xsdk-check/pin-argon2.o $(BUILD)/xsdk-check/pin-core.o $(BUILD)/xsdk-check/pin-ref.o \
		$(BUILD)/xsdk-check/pin-encoding.o $(BUILD)/xsdk-check/pin-blake2b.o \
		"$(XSDK_ROOT)/build/libxsdk_plugin.a" -lc -lgcc
	python3 "$(XSDK_ROOT)/tools/elf2xex.py" --title-id 43474732 --title-name "ConsoleGate Xenia network" \
		$(BUILD)/xsdk-check/xenia-network.elf $(BUILD)/xsdk-check/xenia-network-do-not-install.xex

# Experimental standalone title only. The wrapper deliberately forbids the
# reference implementation's default libc heap; the probe supplies its own
# emulator allocator. This does not validate resident-plugin memory safety.
xsdk-xenia-pin: xsdk-check
	@set -e; for src in ../agent-core/src/cg_offline_pin.c ../agent-core/src/cg_offline_override.c \
		../agent-core/src/cg_offline_session.c ../agent-core/src/cg_session_journal.c ../agent-core/src/cg_journal.c \
		../agent-core/src/cg_proto.c \
		../agent-core/third_party/argon2/src/argon2.c ../agent-core/third_party/argon2/src/core.c \
		../agent-core/third_party/argon2/src/ref.c ../agent-core/third_party/argon2/src/encoding.c \
		../agent-core/third_party/argon2/src/blake2/blake2b.c test/xenia_pin_smoke.c; do \
		obj=$$(basename "$$src" .c); \
		"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 \
			-Wall -Wextra -Werror -Wno-type-limits -msoft-float -mno-altivec \
			-fno-tree-loop-distribute-patterns -ffunction-sections -fdata-sections -DARGON2_NO_THREADS \
			-I../agent-core/include -I../agent-core/third_party/argon2/include \
			-I../agent-core/third_party/argon2/src -I"$(XSDK_ROOT)/include" \
			-c "$$src" -o "$(BUILD)/xsdk-check/pin-$$obj.o"; \
	done
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -static -nostdlib -T "$(XSDK_ROOT)/src/xsdk.ld" \
		-Wl,--gc-sections -Wl,--wrap=malloc -Wl,--wrap=free \
		-o $(BUILD)/xsdk-check/xenia-pin.elf $(BUILD)/xsdk-check/pin-xenia_pin_smoke.o \
		$(BUILD)/xsdk-check/pin-cg_offline_pin.o $(BUILD)/xsdk-check/pin-cg_offline_override.o \
		$(BUILD)/xsdk-check/pin-cg_proto.o $(BUILD)/xsdk-check/pin-argon2.o \
		$(BUILD)/xsdk-check/pin-core.o $(BUILD)/xsdk-check/pin-ref.o \
		$(BUILD)/xsdk-check/pin-encoding.o $(BUILD)/xsdk-check/pin-blake2b.o \
		$(BUILD)/xsdk-check/pin-cg_offline_session.o $(BUILD)/xsdk-check/pin-cg_session_journal.o \
		$(BUILD)/xsdk-check/pin-cg_journal.o $(BUILD)/xsdk-check/hmac.o \
		$(BUILD)/xsdk-check/meter.o $(BUILD)/xsdk-check/outbox.o \
		"$(XSDK_ROOT)/build/libxsdk_plugin.a" -lc -lgcc
	python3 "$(XSDK_ROOT)/tools/elf2xex.py" --title-id 43474733 --title-name "ConsoleGate Xenia PIN" \
		$(BUILD)/xsdk-check/xenia-pin.elf $(BUILD)/xsdk-check/xenia-pin-do-not-install.xex

xsdk-xenia-storage: xsdk-xenia-pin
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 \
		-Wall -Wextra -Werror -msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-ffunction-sections -fdata-sections -I../agent-core/include -I"$(XSDK_ROOT)/include" \
		-c test/xenia_storage_smoke.c -o $(BUILD)/xsdk-check/storage-smoke.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -static -nostdlib -T "$(XSDK_ROOT)/src/xsdk.ld" \
		-Wl,--gc-sections -Wl,--wrap=malloc -Wl,--wrap=free \
		-o $(BUILD)/xsdk-check/xenia-storage.elf $(BUILD)/xsdk-check/storage-smoke.o \
		$(BUILD)/xsdk-check/pin-cg_offline_pin.o $(BUILD)/xsdk-check/pin-cg_offline_override.o \
		$(BUILD)/xsdk-check/pin-cg_proto.o $(BUILD)/xsdk-check/pin-argon2.o \
		$(BUILD)/xsdk-check/pin-core.o $(BUILD)/xsdk-check/pin-ref.o \
		$(BUILD)/xsdk-check/pin-encoding.o $(BUILD)/xsdk-check/pin-blake2b.o \
		$(BUILD)/xsdk-check/hmac.o "$(XSDK_ROOT)/build/libxsdk_plugin.a" -lc -lgcc
	python3 "$(XSDK_ROOT)/tools/elf2xex.py" --title-id 43474734 --title-name "ConsoleGate Xenia storage" \
		$(BUILD)/xsdk-check/xenia-storage.elf $(BUILD)/xsdk-check/xenia-storage-do-not-install.xex

xsdk-xenia-journal-storage: xsdk-xenia-pin
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 \
		-Wall -Wextra -Werror -msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-ffunction-sections -fdata-sections -I../agent-core/include -I"$(XSDK_ROOT)/include" \
		-c test/xenia_journal_storage_smoke.c -o $(BUILD)/xsdk-check/journal-storage-smoke.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -static -nostdlib -T "$(XSDK_ROOT)/src/xsdk.ld" \
		-Wl,--gc-sections -Wl,--wrap=malloc -Wl,--wrap=free \
		-o $(BUILD)/xsdk-check/xenia-journal-storage.elf $(BUILD)/xsdk-check/journal-storage-smoke.o \
		$(BUILD)/xsdk-check/pin-cg_offline_pin.o $(BUILD)/xsdk-check/pin-cg_offline_override.o \
		$(BUILD)/xsdk-check/pin-cg_offline_session.o $(BUILD)/xsdk-check/pin-cg_session_journal.o \
		$(BUILD)/xsdk-check/pin-cg_journal.o $(BUILD)/xsdk-check/meter.o $(BUILD)/xsdk-check/outbox.o \
		$(BUILD)/xsdk-check/pin-cg_proto.o $(BUILD)/xsdk-check/pin-argon2.o \
		$(BUILD)/xsdk-check/pin-core.o $(BUILD)/xsdk-check/pin-ref.o \
		$(BUILD)/xsdk-check/pin-encoding.o $(BUILD)/xsdk-check/pin-blake2b.o \
		$(BUILD)/xsdk-check/hmac.o "$(XSDK_ROOT)/build/libxsdk_plugin.a" -lc -lgcc
	python3 "$(XSDK_ROOT)/tools/elf2xex.py" --title-id 43474735 --title-name "ConsoleGate Xenia journal" \
		$(BUILD)/xsdk-check/xenia-journal-storage.elf $(BUILD)/xsdk-check/xenia-journal-storage-do-not-install.xex

xsdk-xenia-pin-plugin: xsdk-xenia-pin xsdk-xenia-smoke
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -mcpu=cell -fno-pic -std=gnu17 -O2 \
		-Wall -Wextra -Werror -msoft-float -mno-altivec -fno-tree-loop-distribute-patterns \
		-ffunction-sections -fdata-sections -I../agent-core/include -I"$(XSDK_ROOT)/include" \
		-c test/xenia_pin_plugin_smoke.c -o $(BUILD)/xsdk-check/pin-plugin-smoke.o
	"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-gcc" -static -nostdlib -T "$(XSDK_ROOT)/src/xsdk_plugin.ld" \
		-Wl,--gc-sections -Wl,--wrap=malloc -Wl,--wrap=free -Wl,--defsym=xsdk_plugin_base=0x90000000 \
		-o $(BUILD)/xsdk-check/pin-plugin.elf $(BUILD)/xsdk-check/pin-plugin-smoke.o \
		$(BUILD)/xsdk-check/pin-cg_offline_pin.o $(BUILD)/xsdk-check/pin-argon2.o \
		$(BUILD)/xsdk-check/pin-core.o $(BUILD)/xsdk-check/pin-ref.o \
		$(BUILD)/xsdk-check/pin-encoding.o $(BUILD)/xsdk-check/pin-blake2b.o \
		"$(XSDK_ROOT)/build/libxsdk_plugin.a" -lc -lgcc
	@"$(XSDK_TOOLCHAIN)/bin/powerpc-xsdk-elf-objdump" -d $(BUILD)/xsdk-check/pin-plugin.elf | \
		python3 "$(XSDK_ROOT)/tools/check_plugin.py"
	python3 "$(XSDK_ROOT)/tools/elf2xex.py" --dll 0x90000000 \
		$(BUILD)/xsdk-check/pin-plugin.elf $(BUILD)/xsdk-check/pin-plugin-do-not-install.xex

clean:
	rm -rf $(BUILD)
