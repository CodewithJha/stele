# Stele host build. See docs/BUILDING.md section 4.
#
#   make host        build libstelecore.a and the test programs
#   make test        run every test program (TAP)
#   make asan        rebuild with ASan + UBSan and run the tests again
#   make ui-test    headless-browser tests of stele-inspect (separate from make test;
#                    needs python3 with playwright and Chrome, prints TAP SKIP without them;
#                    STELE_UI_PYTHON picks the interpreter, STELE_CHROME the browser)
#   make fuzz        build the libFuzzer targets (needs clang with libFuzzer)
#   make fuzz-run T=attr SECONDS=60
#   make qnx         cross-build steled, tools, ppsprobe and demo apps with qcc into
#                    build/qnx-$(QNX_ARCH)/ (source the SDP environment first;
#                    QNX_ARCH=x86_64 is the target of record, aarch64le is a build check)
#   make clean
#
# Use CC=clang to build with clang. Objects are rebuilt when CC changes.

ifeq ($(origin CC),default)
CC := gcc
endif

COMMA     := ,
WARN      := -std=c11 -Wall -Wextra -Werror -O2
INC       := -Iinclude -Itools/stele-bridge -Itools/stele-replay -Itools/stele-sim
BUILD     := build
CORE_SRC  := $(wildcard src/*.c)
SUPPORT   := $(wildcard tests/support/*.c)
BRG_ALL   := $(wildcard tools/stele-bridge/*.c)
BRG_LIB   := $(filter-out tools/stele-bridge/main.c,$(BRG_ALL))
RPL_ALL   := $(wildcard tools/stele-replay/*.c)
RPL_LIB   := $(filter-out tools/stele-replay/main.c,$(RPL_ALL))
SIM_ALL   := $(wildcard tools/stele-sim/*.c)
SIM_LIB   := $(filter-out tools/stele-sim/main.c,$(SIM_ALL))
EV_TEST   := $(wildcard tests/events/test_*.c)
RPL_TEST  := $(wildcard tests/replay/test_*.c)
SIM_TEST  := $(wildcard tests/sim/test_*.c)
UNIT_SRC  := $(wildcard tests/unit/test_*.c)
BRG_TEST  := $(wildcard tests/bridge/test_*.c)
HOST_SRC  := $(wildcard tests/host/test_*.c)
TEST_SRC  := $(UNIT_SRC) $(HOST_SRC) $(BRG_TEST) $(EV_TEST) $(RPL_TEST) $(SIM_TEST)
FUZZ_SRC  := $(wildcard tests/fuzz/fuzz_*.c)
FUZZ_CC   ?= clang
SECONDS   ?= 60
T         ?= attr

# $(call rules,mode,extra cflags,extra ldflags)
define rules
$(1)_DIR     := $(BUILD)/$(1)
$(1)_CFLAGS  := $(WARN) $(2) $(INC) -MMD -MP
$(1)_LDFLAGS := $(3)
$(1)_CORE    := $$(patsubst src/%.c,$$($(1)_DIR)/obj/%.o,$(CORE_SRC))
$(1)_SUP     := $$(patsubst tests/support/%.c,$$($(1)_DIR)/obj/support_%.o,$(SUPPORT))
$(1)_BRG     := $$(patsubst tools/stele-bridge/%.c,$$($(1)_DIR)/obj/brg_%.o,$(BRG_LIB))
$(1)_TESTS   := $$(patsubst tests/%.c,$$($(1)_DIR)/bin/%,$(TEST_SRC))
$(1)_RPL     := $$(patsubst tools/stele-replay/%.c,$$($(1)_DIR)/obj/rpl_%.o,$(RPL_LIB))
$(1)_SIM     := $$(patsubst tools/stele-sim/%.c,$$($(1)_DIR)/obj/sim_%.o,$(SIM_LIB))
$(1)_LIBS    := $$($(1)_DIR)/libstelesim.a $$($(1)_DIR)/libstelereplay.a $$($(1)_DIR)/libstelebridge.a $$($(1)_DIR)/libstelecore.a

$$($(1)_DIR)/.cc: FORCE
	@mkdir -p $$(dir $$@)
	@echo "$(CC) $(2)" > $$@.new; \
	if cmp -s $$@.new $$@; then rm $$@.new; else mv $$@.new $$@; fi

$$($(1)_DIR)/obj/%.o: src/%.c $$($(1)_DIR)/.cc
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) -c $$< -o $$@

$$($(1)_DIR)/obj/support_%.o: tests/support/%.c $$($(1)_DIR)/.cc
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) -c $$< -o $$@

$$($(1)_DIR)/obj/brg_%.o: tools/stele-bridge/%.c $$($(1)_DIR)/.cc
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) -c $$< -o $$@

$$($(1)_DIR)/obj/rpl_%.o: tools/stele-replay/%.c $$($(1)_DIR)/.cc
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) -c $$< -o $$@

$$($(1)_DIR)/obj/sim_%.o: tools/stele-sim/%.c $$($(1)_DIR)/.cc
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) -c $$< -o $$@

$$($(1)_DIR)/libstelereplay.a: $$($(1)_RPL)
	@rm -f $$@
	$(AR) rcs $$@ $$^

$$($(1)_DIR)/libstelesim.a: $$($(1)_SIM)
	@rm -f $$@
	$(AR) rcs $$@ $$^

$$($(1)_DIR)/libstelebridge.a: $$($(1)_BRG)
	@rm -f $$@
	$(AR) rcs $$@ $$^

$$($(1)_DIR)/bin/stele-bridge: $$($(1)_DIR)/obj/brg_main.o $$($(1)_LIBS)
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) $$< $$($(1)_LIBS) $$($(1)_LDFLAGS) -o $$@

$$($(1)_DIR)/bin/stele-replay: $$($(1)_DIR)/obj/rpl_main.o $$($(1)_LIBS)
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) $$< $$($(1)_LIBS) $$($(1)_LDFLAGS) -o $$@

$$($(1)_DIR)/bin/stele-sim: $$($(1)_DIR)/obj/sim_main.o $$($(1)_LIBS)
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) $$< $$($(1)_LIBS) $$($(1)_LDFLAGS) -o $$@

$$($(1)_DIR)/libstelecore.a: $$($(1)_CORE)
	@rm -f $$@
	$(AR) rcs $$@ $$^

$$($(1)_DIR)/bin/%: tests/%.c $$($(1)_LIBS) $$($(1)_SUP) $$($(1)_DIR)/.cc
	@mkdir -p $$(dir $$@)
	$(CC) $$($(1)_CFLAGS) $$< $$($(1)_SUP) $$($(1)_LIBS) $$($(1)_LDFLAGS) -o $$@

-include $$($(1)_RPL:.o=.d) $$($(1)_SIM:.o=.d) $$($(1)_CORE:.o=.d) $$($(1)_SUP:.o=.d) $$($(1)_BRG:.o=.d) $$($(1)_DIR)/obj/brg_main.d $$($(1)_DIR)/obj/rpl_main.d $$($(1)_DIR)/obj/sim_main.d
endef

$(eval $(call rules,host,-g,))
$(eval $(call rules,asan,-g -fsanitize=address$(COMMA)undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer,-fsanitize=address$(COMMA)undefined))

.PHONY: all host sim test asan ui-test fuzz fuzz-run clean FORCE qnx qnx-clean
FORCE:

all: host

host: $(host_DIR)/libstelecore.a $(host_DIR)/bin/stele-bridge $(host_DIR)/bin/stele-replay $(host_TESTS)

sim: $(host_DIR)/bin/stele-sim $(host_DIR)/bin/stele-replay

test: host $(host_DIR)/bin/stele-sim
	@STELE_BRIDGE_BIN=$(host_DIR)/bin/stele-bridge STELE_REPLAY_BIN=$(host_DIR)/bin/stele-replay STELE_SIM_BIN=$(host_DIR)/bin/stele-sim STELE_EVENTS_BIN=$(host_DIR)/bin/events/test_events sh tests/run-tests.sh $(host_DIR)/tap $(host_TESTS)

asan: $(asan_DIR)/libstelecore.a $(asan_DIR)/bin/stele-bridge $(asan_DIR)/bin/stele-replay $(asan_DIR)/bin/stele-sim $(asan_TESTS)
	@STELE_BRIDGE_BIN=$(asan_DIR)/bin/stele-bridge STELE_REPLAY_BIN=$(asan_DIR)/bin/stele-replay STELE_SIM_BIN=$(asan_DIR)/bin/stele-sim STELE_EVENTS_BIN=$(asan_DIR)/bin/events/test_events sh tests/run-tests.sh $(asan_DIR)/tap $(asan_TESTS)

ui-test:
	@mkdir -p $(host_DIR)/tap
	@$${STELE_UI_PYTHON:-python3} tests/ui/test_inspector_ui.py | tee $(host_DIR)/tap/inspector-ui.tap; \
	! grep -q '^not ok ' $(host_DIR)/tap/inspector-ui.tap

# Fuzz targets are optional: without clang's libFuzzer the target only says so.
FUZZ_OK := $(shell echo 'int LLVMFuzzerTestOneInput(const unsigned char *d, unsigned long n) { (void)d; (void)n; return 0; }' | $(FUZZ_CC) -x c -fsanitize=fuzzer - -o /dev/null 2>/dev/null && echo yes)
FUZZ_BINS := $(patsubst tests/fuzz/%.c,$(BUILD)/fuzz/%,$(FUZZ_SRC))

ifeq ($(FUZZ_OK),yes)
fuzz: $(FUZZ_BINS)

$(BUILD)/fuzz/%: tests/fuzz/%.c $(CORE_SRC) $(BRG_LIB) $(SUPPORT) FORCE
	@mkdir -p $(dir $@)
	$(FUZZ_CC) -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined $(INC) $< $(CORE_SRC) $(BRG_LIB) $(SUPPORT) -o $@

fuzz-run: $(BUILD)/fuzz/fuzz_$(T)
	@mkdir -p $(BUILD)/fuzz/corpus/$(T)
	$(BUILD)/fuzz/fuzz_$(T) -max_total_time=$(SECONDS) $(BUILD)/fuzz/corpus/$(T)
else
fuzz fuzz-run:
	@echo "fuzz: $(FUZZ_CC) with -fsanitize=fuzzer not available, skipping"
endif

# ---- QNX cross build (docs/BUILDING.md section 5) -------------------------
# Needs qcc: "source ~/qnx800/qnxsdp-env.sh" first. Nothing here is part of
# "make host test asan".
QNX_ARCH   ?= x86_64
QNX_CC     ?= qcc
QNX_VAR    := gcc_nto$(QNX_ARCH)
QNX_AR     ?= nto$(if $(filter aarch64le,$(QNX_ARCH)),aarch64,x86_64)-ar
QNX_DIR    := $(BUILD)/qnx-$(QNX_ARCH)
QNX_CFLAGS := -V$(QNX_VAR) -std=c11 -Wall -Wextra -Werror -O2 -g $(INC) -MMD -MP
QNX_GFLAGS := -V$(QNX_VAR) -std=gnu11 -Wall -Wextra -Werror -O2 -g $(INC) -Isrc/qnx -MMD -MP
QNX_LIBS   := -lsocket -lm
QNX_RM_SRC := $(wildcard src/qnx/*.c)
PROBE_SRC  := $(wildcard tests/conformance/*.c)
DEMO_SRC   := $(wildcard demo/*/*.c)
QNX_CORE   := $(patsubst src/%.c,$(QNX_DIR)/obj/core_%.o,$(CORE_SRC))
QNX_BRG    := $(patsubst tools/stele-bridge/%.c,$(QNX_DIR)/obj/brg_%.o,$(BRG_LIB))
QNX_RPL    := $(patsubst tools/stele-replay/%.c,$(QNX_DIR)/obj/rpl_%.o,$(RPL_LIB))
QNX_SIM    := $(patsubst tools/stele-sim/%.c,$(QNX_DIR)/obj/sim_%.o,$(SIM_LIB))
QNX_RMO    := $(patsubst src/qnx/%.c,$(QNX_DIR)/obj/qnx_%.o,$(QNX_RM_SRC))
QNX_LIBA   := $(QNX_DIR)/libstelesim.a $(QNX_DIR)/libstelereplay.a $(QNX_DIR)/libstelebridge.a $(QNX_DIR)/libstelecore.a
QNX_BINS   := $(QNX_DIR)/bin/steled $(QNX_DIR)/bin/stele-bridge $(QNX_DIR)/bin/stele-replay $(QNX_DIR)/bin/stele-sim \
              $(patsubst tests/conformance/%.c,$(QNX_DIR)/bin/%,$(PROBE_SRC)) \
              $(foreach d,$(DEMO_SRC),$(QNX_DIR)/bin/demo-$(subst /,-,$(patsubst demo/%.c,%,$(d))))
# demo/<name>/<prog>.c builds to bin/demo-<name>-<prog>

qnx: $(QNX_BINS)

qnx-clean:
	rm -rf $(QNX_DIR)

$(QNX_DIR)/obj/core_%.o: src/%.c
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_CFLAGS) -c $< -o $@
$(QNX_DIR)/obj/brg_%.o: tools/stele-bridge/%.c
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_CFLAGS) -c $< -o $@
$(QNX_DIR)/obj/rpl_%.o: tools/stele-replay/%.c
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_CFLAGS) -c $< -o $@
$(QNX_DIR)/obj/sim_%.o: tools/stele-sim/%.c
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_CFLAGS) -c $< -o $@
$(QNX_DIR)/obj/qnx_%.o: src/qnx/%.c src/qnx/steled.h
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_GFLAGS) -c $< -o $@

$(QNX_DIR)/libstelecore.a: $(QNX_CORE)
	@rm -f $@
	$(QNX_AR) rcs $@ $^
$(QNX_DIR)/libstelebridge.a: $(QNX_BRG)
	@rm -f $@
	$(QNX_AR) rcs $@ $^
$(QNX_DIR)/libstelereplay.a: $(QNX_RPL)
	@rm -f $@
	$(QNX_AR) rcs $@ $^
$(QNX_DIR)/libstelesim.a: $(QNX_SIM)
	@rm -f $@
	$(QNX_AR) rcs $@ $^

$(QNX_DIR)/bin/steled: $(QNX_RMO) $(QNX_DIR)/libstelecore.a
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_GFLAGS) $(QNX_RMO) $(QNX_DIR)/libstelecore.a $(QNX_LIBS) -o $@
$(QNX_DIR)/bin/stele-bridge: $(QNX_DIR)/obj/brg_main.o $(QNX_LIBA)
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_CFLAGS) $< $(QNX_LIBA) $(QNX_LIBS) -o $@
$(QNX_DIR)/bin/stele-replay: $(QNX_DIR)/obj/rpl_main.o $(QNX_LIBA)
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_CFLAGS) $< $(QNX_LIBA) $(QNX_LIBS) -o $@
$(QNX_DIR)/bin/stele-sim: $(QNX_DIR)/obj/sim_main.o $(QNX_LIBA)
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_CFLAGS) $< $(QNX_LIBA) $(QNX_LIBS) -o $@
$(QNX_DIR)/bin/%: tests/conformance/%.c $(QNX_DIR)/libstelecore.a
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_GFLAGS) $< $(QNX_DIR)/libstelecore.a $(QNX_LIBS) -o $@

define demo_rule
$(QNX_DIR)/bin/demo-$(subst /,-,$(patsubst demo/%.c,%,$(1))): $(1) $(QNX_DIR)/libstelecore.a
	@mkdir -p $(dir $@)
	$(QNX_CC) $(QNX_GFLAGS) $< $(QNX_DIR)/libstelecore.a $(QNX_LIBS) -o $@
endef
$(foreach d,$(DEMO_SRC),$(eval $(call demo_rule,$(d))))

-include $(QNX_CORE:.o=.d) $(QNX_BRG:.o=.d) $(QNX_RPL:.o=.d) $(QNX_SIM:.o=.d) $(QNX_RMO:.o=.d)

clean:
	rm -rf $(BUILD)
