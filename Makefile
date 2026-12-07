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

.PHONY: all host sim test asan ui-test fuzz fuzz-run clean FORCE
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

clean:
	rm -rf $(BUILD)
