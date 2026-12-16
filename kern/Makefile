# KERN MVP build (ADR-0006: GNU Make, GCC and Clang).
#
#   make                         desktop, gcc: build/desktop-gcc/{kern-engine,kern-ui,kern-vsurface}
#   make TOOLCHAIN=clang         same with clang
#   make test                    host tests (kern/tests/test_*.cpp, one binary each), runs them
#   make cheatsheet              refresh the tracked binding map and print guide (Node + Playwright)
#   make run                     desktop: engine + ui + virtual surface through launch/kern-launch.sh
#   make TARGET=force            armhf cross-build (needs tools/make-sysroot.sh and tools/build-sdl3-force.sh)
#   make TARGET=force check-glibc   no GLIBC_ symbol newer than $(GLIBC_MAX), no unexpected NEEDED
#   make TARGET=force dist       card folder layout (02 §8) under build/force/card/KERN
#   make update-tools            host kern-sign / kern-fetch (build/host), for the release maker
#   make test-update             the card updater's tests (kern/update/tests; part of make test on the desktop)
#
# Sources are globbed per directory, so a directory that is empty or missing just contributes
# nothing. Each binary compiles its own objects (build/<target>-<toolchain>/obj/<binary>/...), so a
# file shared by two binaries (platform/posix) may get different flags in each.
#
# Platform file naming: platform/posix/*.cpp and platform/<target>/sys_*.cpp go into every binary;
# platform/<target>/ui_*.cpp only into kern-ui; every other platform/<target>/*.cpp only into
# kern-engine (audio, surface port).

TARGET    ?= desktop
TOOLCHAIN ?= gcc
V         ?= 0

ROOT   := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
BUILD  ?= $(ROOT)/build/$(TARGET)-$(TOOLCHAIN)
OBJ    := $(BUILD)/obj

ifeq ($(V),0)
Q := @
else
Q :=
endif

# ---------------------------------------------------------------- toolchain

ifeq ($(TARGET),desktop)
  ifeq ($(TOOLCHAIN),gcc)
    CC  := gcc
    CXX := g++
  else ifeq ($(TOOLCHAIN),clang)
    CC  := clang
    CXX := clang++
  else
    $(error TOOLCHAIN must be gcc or clang)
  endif
  SDL3_PREFIX ?= $(HOME)/ws/deps/sdl3-desktop
  ARCH_FLAGS  :=
  OPT         ?= -O2 -g
  SYS_LIBS    := -pthread -lm -lrt
  STATIC_RT   :=
else ifeq ($(TARGET),force)
  SYSROOT     ?= $(ROOT)/build/force/sysroot
  SDL3_PREFIX ?= $(ROOT)/build/force/sdl3
  CROSS       ?= arm-linux-gnueabihf-
  TRIPLE      := arm-linux-gnueabihf
  # Ubuntu's cross GCC is not a sysroot toolchain: it searches /usr/arm-linux-gnueabihf (glibc 2.39)
  # before --sysroot. So the standard include and library dirs are spelled out: the compiler's own
  # (libstdc++ headers, crtbegin, libgcc, libstdc++.a) from the cross GCC, everything of glibc's
  # (headers, crt1, libc.so) from the 2.31 sysroot. Clang uses the same GCC installation.
  GCC_LIBDIR  ?= $(patsubst %/,%,$(dir $(shell $(CROSS)gcc -print-libgcc-file-name)))
  GCC_VER     ?= $(shell $(CROSS)gcc -dumpversion)
  GXX_INC     ?= $(abspath $(GCC_LIBDIR)/../../../../$(TRIPLE)/include/c++/$(GCC_VER))
  CXX_INC     := -isystem $(GXX_INC) -isystem $(GXX_INC)/$(TRIPLE) -isystem $(GXX_INC)/backward
  SYS_INC     := -isystem $(SYSROOT)/usr/include/$(TRIPLE) -isystem $(SYSROOT)/usr/include
  ifeq ($(TOOLCHAIN),gcc)
    CC  := $(CROSS)gcc
    CXX := $(CROSS)g++
    TC_FLAGS := -nostdinc
    TC_INC   := -isystem $(GCC_LIBDIR)/include
    TC_LDFLAGS :=
  else ifeq ($(TOOLCHAIN),clang)
    CC  := clang
    CXX := clang++
    TC_FLAGS := --target=$(TRIPLE) -nostdinc
    TC_INC   := -isystem $(shell clang -print-resource-dir)/include
    TC_LDFLAGS := --gcc-install-dir=$(GCC_LIBDIR) -fuse-ld=lld
  else
    $(error TOOLCHAIN must be gcc or clang)
  endif
  AR := $(CROSS)ar
  ARCH_FLAGS := --sysroot=$(SYSROOT) -march=armv7-a -mtune=cortex-a17 -mfpu=neon-vfpv4 -mfloat-abi=hard -mthumb
  LIBDIRS    := $(SYSROOT)/lib/$(TRIPLE) $(SYSROOT)/usr/lib/$(TRIPLE)
  TC_LDFLAGS += -B$(SYSROOT)/usr/lib/$(TRIPLE)/ $(patsubst %,-L%,$(LIBDIRS)) \
                -Wl,-rpath-link,$(subst $(eval) ,:,$(LIBDIRS))
  OPT        ?= -O2 -g
  # The engine's own optimisation on the Force (spikes/compiler-flags/README.md, 2026-12-12).
  # On ARMv7 GCC emits NEON for float vectors only under -funsafe-math-optimizations (NEON
  # flushes denormals); without it PolyWerk's and SubWerk's simd.h code runs as scalar VFP. The
  # sub-flags that change results are switched back off: no reassociation, no x/y -> x*(1/y),
  # signed zeros kept. -fno-trapping-math only drops the assumption that FP exceptions trap (KERN
  # never enables them) and lets GCC if-convert the select-heavy *.ti.c loops; -fno-math-errno lets
  # sqrtf inline. -ffinite-math-only stays off: the engine relies on its NaN and inf checks.
  # Denormals do not change: the audio thread sets FPSCR.FZ (sys::set_flush_denormals), so VFP
  # flushes as NEON does. Measured under qemu against -O2 -g: engine -8% (null test -89 dB, under
  # the dither), PolyWerk -45%, SubWerk -16%. LTO and PGO would add more; not yet.
  ENGINE_OPT ?= -O3 -g -funsafe-math-optimizations -fno-associative-math -fno-reciprocal-math \
                -fsigned-zeros -fno-trapping-math -fno-math-errno
  SYS_LIBS   := -pthread -lm -lrt -ldl
  STATIC_RT  := -static-libstdc++ -static-libgcc
  ifeq ($(wildcard $(SYSROOT)/usr/include/stdio.h),)
    $(warning no sysroot at $(SYSROOT): run tools/make-sysroot.sh)
  endif
else
  $(error TARGET must be desktop or force)
endif

GLIBC_MAX ?= 2.31
# Shared libraries the Force binaries may need (05 §2): glibc, ALSA, DRM/GBM/EGL/GLES, bundled SDL3.
ALLOWED_NEEDED := libc.so.6 libm.so.6 libpthread.so.0 librt.so.1 libdl.so.2 ld-linux-armhf.so.3 \
                  libasound.so.2 libdrm.so.2 libgbm.so.1 libEGL.so.1 libGLESv2.so.2 libSDL3.so.0

# Names the shm segments (ipc/shm.hpp): a hash of the ipc/ contracts, not the commit, so a kern-ui
# rebuilt from any commit with the same contracts re-attaches to the running engine (kern-launch
# restarts it; the audio never stops), and one with different contracts never maps the old layout.
BUILD_ID ?= $(shell cat $(sort $(wildcard $(ROOT)/ipc/*.hpp)) | sha256sum | cut -c1-8)

WARN      := -Wall -Wextra -Werror
# Every third_party/<lib>/include is on the include path (enaga-dsp: <enaga/dsp.hpp>).
CPPFLAGS  := -I$(ROOT) -I$(ROOT)/third_party/nanovg $(patsubst %,-I%,$(wildcard $(ROOT)/third_party/*/include)) -MMD -MP
CXXSTD    := -std=c++20
# Force: include order libstdc++, compiler, C library (#include_next in <cstdlib> etc. needs it).
ARCH_FLAGS += $(TC_FLAGS)
CXX_ARCH   := $(ARCH_FLAGS) $(CXX_INC) $(TC_INC) $(SYS_INC)
C_ARCH     := $(ARCH_FLAGS) $(TC_INC) $(SYS_INC)
# The engine (and the tests built on its library) may be optimised apart from the UI: ENGINE_OPT,
# which defaults to OPT (the Force sets its own above).
ENGINE_OPT ?= $(OPT)
ENGINE_CXX := $(CXXSTD) $(ENGINE_OPT) $(CXX_ARCH) $(WARN) -fno-exceptions -fno-rtti
UI_CXX     := $(CXXSTD) $(OPT) $(CXX_ARCH) $(WARN) -fno-exceptions -fno-rtti
C_FLAGS    := -std=c11 $(OPT) $(C_ARCH) $(WARN)
ENGINE_C   := -std=c11 $(ENGINE_OPT) $(C_ARCH) $(WARN)
# NanoVG is vendored as is, not ours to fix: compiled without warnings. Every other third_party/
# library (enaga-dsp) builds with warnings as errors, as STRATA built it.
NANOVG_CC  := -std=c11 $(OPT) $(C_ARCH) -w
LDFLAGS    += $(ARCH_FLAGS) $(TC_LDFLAGS) $(STATIC_RT)

SDL3_CFLAGS := -I$(SDL3_PREFIX)/include
ifeq ($(TARGET),desktop)
  SDL3_LIBS := -L$(SDL3_PREFIX)/lib -Wl,-rpath,$(SDL3_PREFIX)/lib -lSDL3
  GL_LIBS   := -lGLESv2 -lEGL
else
  # Linked against the bundled SDL3; found at run time through LD_LIBRARY_PATH (kern-launch).
  SDL3_LIBS := -L$(SDL3_PREFIX)/lib -lSDL3
  GL_LIBS   := -lGLESv2 -lEGL
endif

# ---------------------------------------------------------------- sources

# Recursive glob that tolerates missing directories.
srcs = $(sort $(foreach d,$(1),$(shell find $(ROOT)/$(d) \( -name '*.cpp' -o -name '*.c' \) -type f 2>/dev/null)))

PLAT_T      := $(ROOT)/platform/$(TARGET)
PLAT_ALL    := $(call srcs,platform/posix platform/$(TARGET))
PLAT_COMMON := $(call srcs,platform/posix) $(filter $(PLAT_T)/sys_%,$(PLAT_ALL))
PLAT_UI     := $(filter $(PLAT_T)/ui_%,$(PLAT_ALL))
PLAT_ENGINE := $(filter-out $(PLAT_COMMON) $(PLAT_UI),$(PLAT_ALL))

NANOVG := $(ROOT)/third_party/nanovg/nanovg.c

ENGINE_MAIN := $(ROOT)/engine/main.cpp
ENGINE_SRCS := $(filter-out $(ENGINE_MAIN), \
                 $(call srcs,core machines engine surface personalities/step third_party/enaga-dsp third_party/polywerk third_party/subwerk)) \
               $(PLAT_COMMON) $(PLAT_ENGINE)

UI_MAIN := $(ROOT)/ui/main.cpp
# The machine registry (core/machines.cpp and the param tables it points at) only so the demo can
# publish the engine's catalogue (14 MR5); the pages read names from the published catalogue.
# core/mod.cpp: the MOD page's shape names and free rates (knobs.hpp, the strip).
# core/sample_edit.cpp: the SAMPLE EDIT page names the AMOUNT of each edit (sample_edit_amount_text, ED3).
UI_CORE := $(ROOT)/core/machines.cpp $(ROOT)/core/params.cpp $(ROOT)/core/sample_edit.cpp $(ROOT)/core/sample_zones.cpp $(ROOT)/core/mod.cpp
UI_SRCS := $(filter-out $(UI_MAIN),$(call srcs,ui)) $(UI_CORE) $(PLAT_COMMON) $(PLAT_UI) $(NANOVG)

VSURF_MAIN := $(ROOT)/vsurface/main.cpp
# kern-vsurface --demo runs the STEP control map in-process against SimEngine: it needs surface/
# and the personality as well as the protocol, and the machine names for the browser pads and OLEDs.
VSURF_SRCS := $(filter-out $(VSURF_MAIN),$(call srcs,vsurface surface personalities/step)) \
              $(UI_CORE) $(PLAT_COMMON) $(NANOVG)

TEST_SRCS := $(sort $(wildcard $(ROOT)/tests/test_*.cpp))

# Object path per binary: $(OBJ)/<bin>/<path relative to ROOT>.o
objs = $(patsubst $(ROOT)/%,$(OBJ)/$(1)/%.o,$(2))

ENGINE_OBJS := $(call objs,engine,$(ENGINE_SRCS))
UI_OBJS     := $(call objs,ui,$(UI_SRCS))
VSURF_OBJS  := $(call objs,vsurface,$(VSURF_SRCS))

ENGINE_LIB := $(BUILD)/libkern-engine.a
UI_LIB     := $(BUILD)/libkern-ui.a
VSURF_LIB  := $(BUILD)/libkern-vsurface.a

BINS := $(BUILD)/kern-engine $(BUILD)/kern-ui $(BUILD)/kern-fetch
ifeq ($(TARGET),desktop)
  BINS += $(BUILD)/kern-vsurface
endif

ENGINE_LDLIBS := $(SYS_LIBS)
ifeq ($(TARGET),desktop)
  ENGINE_LDLIBS := $(SDL3_LIBS) $(SYS_LIBS)    # SDL3 audio
endif
UI_LDLIBS    := $(SDL3_LIBS) $(GL_LIBS) $(SYS_LIBS)
VSURF_LDLIBS := $(SDL3_LIBS) $(GL_LIBS) $(SYS_LIBS)

# ---------------------------------------------------------------- rules

.PHONY: all test run clean check-glibc dist info
all: $(BINS)

info:
	@echo "TARGET=$(TARGET) TOOLCHAIN=$(TOOLCHAIN) BUILD=$(BUILD) BUILD_ID=$(BUILD_ID)"
	@echo "engine: $(words $(ENGINE_SRCS)) sources, ui: $(words $(UI_SRCS)), vsurface: $(words $(VSURF_SRCS)), tests: $(words $(TEST_SRCS))"

# Re-evaluate the exact options once per object family. An unchanged stamp
# keeps its mtime. Switching back to an older configuration must rebuild too.
.PHONY: check-config
quote = '$(subst ','"'"',$(1))'
$(addprefix $(BUILD)/flags/,engine ui vsurface test link fetch): $(BUILD)/flags/%: check-config
	@mkdir -p $(@D)
	@set -e; temp=$@.$$$$; printf '%s\n' $(call quote,$(config_$*)) > "$$temp"; \
	  if cmp -s "$$temp" "$@"; then rm -f "$$temp"; else mv -f "$$temp" "$@"; fi

common_config = $(TARGET) $(TOOLCHAIN) $(CC) $(CXX) $(CPPFLAGS) $(SDL3_CFLAGS)
config_link = $(CXX) $(LDFLAGS) $(ENGINE_LDLIBS) $(UI_LDLIBS) $(VSURF_LDLIBS)
config_fetch = $(CC) $(UPD_CC) $(WARN) $(FETCH_TLS) $(FETCH_LIB) $(LDFLAGS)
$(BUILD)/kern-fetch: $(BUILD)/flags/fetch

# Per-binary compile flags. -DKERN_BUILD_ID only on the files that need it, so a new commit does not
# rebuild everything.
define compile_rules
config_$(1) := $(common_config) $(2) $(3) $(4) $(if $(filter ui vsurface,$(1)),$(NANOVG_CC))
$(OBJ)/$(1)/%.cpp.o: $(ROOT)/%.cpp $(BUILD)/flags/$(1)
	@mkdir -p $$(@D)
	@$(if $(filter 0,$(V)),echo "  CXX  [$(1)] $$*.cpp")
	$(Q)$(CXX) $(CPPFLAGS) $(2) $(SDL3_CFLAGS) $(3) \
	    $$(if $$(filter platform/posix/shm%,$$*),-DKERN_BUILD_ID='"$(BUILD_ID)"') -c $$< -o $$@
$(OBJ)/$(1)/%.c.o: $(ROOT)/%.c $(BUILD)/flags/$(1)
	@mkdir -p $$(@D)
	@$(if $(filter 0,$(V)),echo "  CC   [$(1)] $$*.c")
	$(Q)$(CC) $(CPPFLAGS) $(2) $(SDL3_CFLAGS) $$(if $$(filter third_party/nanovg/%,$$*),$(NANOVG_CC),$(4)) -c $$< -o $$@
endef

# -DKERN_<binary> lets shared files know which process they are in; -DKERN_TARGET_<target> the platform.
TGT_DEF := -DKERN_TARGET_$(shell echo $(TARGET) | tr a-z A-Z)=1
# BENCH_DEFS: the poly bench's larger pools (tools/bench-poly.sh: BENCH_DEFS='-DKERN_POLYWERK_POOL=16 -DKERN_SUBWERK_POOL=32'),
# included in the engine configuration stamp.
$(eval $(call compile_rules,engine,$(TGT_DEF) -DKERN_ENGINE=1 $(BENCH_DEFS),$(ENGINE_CXX),$(ENGINE_C)))
$(eval $(call compile_rules,ui,$(TGT_DEF) -DKERN_UI=1,$(UI_CXX),$(C_FLAGS)))
$(eval $(call compile_rules,vsurface,$(TGT_DEF) -DKERN_VSURFACE=1,$(UI_CXX),$(C_FLAGS)))
$(eval $(call compile_rules,test,$(TGT_DEF) -DKERN_TEST=1,$(ENGINE_CXX),$(ENGINE_C)))

# The shm name embeds BUILD_ID: recompile those objects when the id changes.
BUILD_ID_STAMP := $(BUILD)/build-id.$(BUILD_ID)
$(BUILD_ID_STAMP):
	@mkdir -p $(@D)
	@rm -f $(BUILD)/build-id.*
	@touch $@
SHM_SRCS := $(filter $(ROOT)/platform/posix/shm%,$(PLAT_COMMON))
$(foreach b,engine ui vsurface test,$(call objs,$(b),$(SHM_SRCS))): $(BUILD_ID_STAMP)

$(ENGINE_LIB): $(ENGINE_OBJS)
	@mkdir -p $(@D)
	@rm -f $@
	$(Q)$(if $(ENGINE_OBJS),$(AR) rcs $@ $^,$(AR) rcs $@)
$(UI_LIB): $(UI_OBJS)
	@mkdir -p $(@D)
	@rm -f $@
	$(Q)$(if $(UI_OBJS),$(AR) rcs $@ $^,$(AR) rcs $@)
$(VSURF_LIB): $(VSURF_OBJS)
	@mkdir -p $(@D)
	@rm -f $@
	$(Q)$(if $(VSURF_OBJS),$(AR) rcs $@ $^,$(AR) rcs $@)

# *_compat.c objects (glibc shims) go on the link line as objects, not through the archive: the
# references to them come from libstdc++.a, which the linker reads after our archives.
COMPAT_SRCS := $(filter %_compat.c,$(PLAT_COMMON))

# A binary whose main.cpp does not exist yet is skipped with a note, so `make` works on a partial tree.
define link_rule
$(BUILD)/$(1): $(BUILD)/flags/link $(if $(wildcard $(2)),$(call objs,$(1:kern-%=%),$(2) $(COMPAT_SRCS))) $(3)
	@$(if $(wildcard $(2)),echo "  LD   $(1)",echo "  SKIP $(1): $(patsubst $(ROOT)/%,%,$(2)) does not exist yet")
	$(Q)$(if $(wildcard $(2)),$(CXX) $(LDFLAGS) -o $$@ $$(filter %.o,$$^) $(3) $(4))
endef
$(eval $(call link_rule,kern-engine,$(ENGINE_MAIN),$(ENGINE_LIB),$(ENGINE_LDLIBS)))
$(eval $(call link_rule,kern-ui,$(UI_MAIN),$(UI_LIB),$(UI_LDLIBS)))
$(eval $(call link_rule,kern-vsurface,$(VSURF_MAIN),$(VSURF_LIB),$(VSURF_LDLIBS)))

# kern-fetch: the card updater's download and checking helper (update/, docs/concept/54). Plain C, no
# engine or UI code. HTTPS needs Mbed TLS (tools/build-mbedtls.sh <target>); without it the helper
# is built for http:// only and `make dist` says so.
UPD_C     := $(ROOT)/update/update_common.c $(ROOT)/third_party/monocypher/monocypher.c \
             $(ROOT)/third_party/monocypher/monocypher-ed25519.c
MBEDTLS   ?= $(ROOT)/build/$(TARGET)/mbedtls
HAVE_TLS  := $(wildcard $(MBEDTLS)/lib/libmbedtls.a)
FETCH_TLS := $(if $(HAVE_TLS),-DKERN_FETCH_TLS -DMBEDTLS_CONFIG_FILE='"kern_mbedtls_config.h"' -I$(MBEDTLS)/include,)
FETCH_LIB := $(if $(HAVE_TLS),$(MBEDTLS)/lib/libmbedtls.a,)
UPD_CC    := -std=gnu11 $(OPT) $(C_ARCH)
UPD_OBJ   := $(OBJ)/update
# Monocypher is vendored as is: compiled without warnings; our own files with them as errors.
$(BUILD)/kern-fetch: $(ROOT)/update/kern-fetch.c $(UPD_C) $(ROOT)/update/update_common.h $(FETCH_LIB)
	@mkdir -p $(@D) $(UPD_OBJ)
	@echo "  CC   kern-fetch$(if $(HAVE_TLS), (TLS), (no TLS: run tools/build-mbedtls.sh $(TARGET)))"
	$(Q)$(CC) $(UPD_CC) $(WARN) $(FETCH_TLS) -I$(ROOT) -c $(ROOT)/update/kern-fetch.c -o $(UPD_OBJ)/kern-fetch.o
	$(Q)$(CC) $(UPD_CC) $(WARN) -I$(ROOT) -c $(ROOT)/update/update_common.c -o $(UPD_OBJ)/update_common.o
	$(Q)$(CC) $(UPD_CC) -w -c $(ROOT)/third_party/monocypher/monocypher.c -o $(UPD_OBJ)/monocypher.o
	$(Q)$(CC) $(UPD_CC) -w -c $(ROOT)/third_party/monocypher/monocypher-ed25519.c -o $(UPD_OBJ)/monocypher-ed25519.o
	$(Q)$(CC) $(LDFLAGS) -o $@ $(UPD_OBJ)/kern-fetch.o $(UPD_OBJ)/update_common.o $(UPD_OBJ)/monocypher.o \
	    $(UPD_OBJ)/monocypher-ed25519.o $(FETCH_LIB)

# The release maker's tools on the host, whatever TARGET is: build/host/{kern-sign,kern-fetch}.
HOSTCC    ?= cc
HOST_OUT  := $(ROOT)/build/host
HOST_TLS  := $(wildcard $(ROOT)/build/desktop/mbedtls/lib/libmbedtls.a)
.PHONY: update-tools test-update
update-tools: $(HOST_OUT)/kern-sign $(HOST_OUT)/kern-fetch
$(HOST_OUT)/kern-sign: $(ROOT)/update/kern-sign.c $(UPD_C) $(ROOT)/update/update_common.h
	@mkdir -p $(@D)
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra -o $@ $(ROOT)/update/kern-sign.c $(UPD_C)
$(HOST_OUT)/kern-fetch: $(ROOT)/update/kern-fetch.c $(UPD_C) $(ROOT)/update/update_common.h $(HOST_TLS)
	@mkdir -p $(@D)
	$(HOSTCC) -std=gnu11 -O2 -Wall -Wextra $(if $(HOST_TLS),-DKERN_FETCH_TLS -DMBEDTLS_CONFIG_FILE='"kern_mbedtls_config.h"' -I$(ROOT)/build/desktop/mbedtls/include) \
	    -o $@ $(ROOT)/update/kern-fetch.c $(UPD_C) $(HOST_TLS)
test-update: update-tools
	sh $(ROOT)/update/tests/run.sh $(HOST_OUT)
	sh $(ROOT)/launch/tests/trial-health.sh
	sh $(ROOT)/launch/tests/trial-minimum.sh

# Tests: tests/test_<name>.cpp is one binary with its own main(). test_ui_* link the UI library
# (and SDL3/GL); test_vsurface_* the vsurface library; everything else the engine library.
TEST_BINS := $(patsubst $(ROOT)/tests/%.cpp,$(BUILD)/tests/%,$(TEST_SRCS))
test_lib  = $(if $(filter test_ui_%,$(1)),$(UI_LIB) $(UI_LDLIBS),$(if $(filter test_vsurface_%,$(1)),$(VSURF_LIB) $(VSURF_LDLIBS),$(ENGINE_LIB) $(ENGINE_LDLIBS)))
test_dep  = $(if $(filter test_ui_%,$(1)),$(UI_LIB),$(if $(filter test_vsurface_%,$(1)),$(VSURF_LIB),$(ENGINE_LIB)))
test_bin  = $(if $(filter test_ui_%,$(1)),ui,$(if $(filter test_vsurface_%,$(1)),vsurface,engine))

define test_rule
$(BUILD)/tests/$(1): $(BUILD)/flags/link $(OBJ)/test/tests/$(1).cpp.o $(call objs,$(call test_bin,$(1)),$(COMPAT_SRCS)) $(call test_dep,$(1))
	@mkdir -p $$(@D)
	@echo "  LD   tests/$(1)"
	$(Q)$(CXX) $(LDFLAGS) -o $$@ $$(filter %.o,$$^) $(call test_lib,$(1))
endef
$(foreach t,$(TEST_SRCS:$(ROOT)/tests/%.cpp=%),$(eval $(call test_rule,$(t))))

# Force: the armhf tests run under qemu-arm against the sysroot's glibc 2.31 (apt install qemu-user).
ifeq ($(TARGET),force)
  TEST_RUNNER ?= qemu-arm -L $(SYSROOT)
endif
# The test binaries run in parallel (TEST_JOBS, default: every core); the long ones are split into
# shards, separate processes that each take every n-th case (KERN_TEST_SHARD=i/n, engine_check.hpp
# shard_take). Under qemu-arm the suite took 20-25 min one by one, test_werk_clicks alone ~11 min.
# Each process writes its own log (bin.log, or bin.i.log for a shard) and a .status file; failures
# print their log tail at the end. Status files live in a private directory for this invocation.
TEST_JOBS ?= $(shell nproc 2>/dev/null || echo 4)
TEST_SHARDS ?= test_werk_clicks=12 test_engine_clicks=6 test_surface_audit=4
TEST_PLAN = for t in $(TEST_BINS); do n=1; for s in $(TEST_SHARDS); do \
	  [ "$${s%%=*}" = "$$(basename $$t)" ] && n=$${s\#*=}; done; \
	  case "$$n" in ''|*[!0-9]*) echo "Invalid shard count $$n" >&2; exit 1;; esac; \
	  [ "$$n" -gt 0 ] || exit 1; \
	  i=0; while [ $$i -lt $$n ]; do echo "$$t $$i $$n"; i=$$((i+1)); done; done
# The complete desktop checkout verifies the published guide and emits a fresh copy.
# Card cross-builds and standalone kern/ source bundles need no browser or host test runner.
ifeq ($(TARGET),desktop)
ifneq ($(wildcard $(ROOT)/../docs/tools/cheatsheet.py),)
.PHONY: cheatsheet guide-build guide-test
all: guide-build
test: guide-test
guide-test: guide-build
	$(Q)python3 "$(ROOT)/tools/test-build.py"
	$(Q)python3 "$(ROOT)/../docs/tools/test_cheatsheet.py"
guide-build: $(BUILD)/tests/test_surface_binding_dump
	$(Q)$<
	$(Q)python3 "$(ROOT)/../docs/tools/cheatsheet.py" --build "$(BUILD)/cheatsheet"
cheatsheet: $(BUILD)/tests/test_surface_binding_dump
	$(Q)$< --write
	$(Q)python3 "$(ROOT)/../docs/tools/cheatsheet.py"
endif
endif

test: $(TEST_BINS) $(if $(filter desktop,$(TARGET)),test-update)
	@set -eu; run=$$(mktemp -d); export run; \
	trap 'rm -f "$$run"/*; rmdir "$$run"' EXIT; \
	{ $(TEST_PLAN); } > "$$run/plan"; \
	test -s "$$run/plan" || { echo "Empty test plan" >&2; exit 1; }; \
	xargs -P $(TEST_JOBS) -n 3 sh -c \
	  'b=$$0; i=$$1; n=$$2; if [ $$n = 1 ]; then o=$$b; else o=$$b.$$i; fi; \
	   if KERN_TEST_SHARD=$$i/$$n KERN_SHM_PREFIX=kern-test-$$$$ $(TEST_RUNNER) $$b > $$o.log 2>&1; \
	   then status=PASS; else status=FAIL; fi; \
	   echo "  $$status $$(basename $$o)"; echo $$status > "$$run/$${o##*/}.status"' < "$$run/plan"; \
	fail=0; while read -r b i n; do if [ $$n = 1 ]; then o=$$b; else o=$$b.$$i; fi; \
	  if [ "$$(cat "$$run/$${o##*/}.status")" != PASS ]; then fail=1; echo "--- $$o.log"; tail -n 20 "$$o.log" || :; fi; done < "$$run/plan"; \
	[ $$fail = 0 ] && echo "all $(words $(TEST_BINS)) test binaries passed"; exit $$fail

run: all
ifneq ($(TARGET),desktop)
	@echo "run is desktop only; on the Force use tools/force-run.sh"; exit 1
else
	KERN_BIN=$(BUILD) SDL3_LIB=$(SDL3_PREFIX)/lib sh $(ROOT)/launch/kern-launch.sh desktop
endif

clean:
	rm -rf $(BUILD)

# ---------------------------------------------------------------- force: checks and card folder

READELF ?= $(CROSS)readelf
check-glibc: all
	@status=0; for b in $(BINS); do \
	  [ -f $$b ] || { echo "  SKIP $$(basename $$b): not built"; continue; }; \
	  max=$$($(READELF) -V $$b | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -t. -k1,1n -k2,2n -k3,3n -u | tail -n 1); \
	  newest=$$(printf '%s\n%s\n' "$$max" "$(GLIBC_MAX)" | sort -t. -k1,1n -k2,2n -k3,3n | tail -n 1); \
	  if [ "$$newest" != "$(GLIBC_MAX)" ]; then echo "  FAIL $$(basename $$b): needs GLIBC_$$max > $(GLIBC_MAX)"; \
	    $(READELF) -V $$b | grep -o 'GLIBC_[0-9.]*' | sort -u | tr '\n' ' '; echo; status=1; \
	  else echo "  OK   $$(basename $$b): newest GLIBC_$$max"; fi; \
	  for n in $$($(READELF) -d $$b | sed -n 's/.*Shared library: \[\(.*\)\]/\1/p'); do \
	    case " $(ALLOWED_NEEDED) " in *" $$n "*) ;; *) echo "  FAIL $$(basename $$b): unexpected NEEDED $$n"; status=1;; esac; \
	  done; \
	  if $(READELF) -d $$b | grep -q 'libstdc++\|libgcc_s'; then echo "  FAIL $$(basename $$b): libstdc++/libgcc not static"; status=1; fi; \
	done; exit $$status

CARD := $(ROOT)/build/force/card/KERN
# The starter's card files (spikes/starter/card/: KERN/install/STARTER_ABI, tested-firmware,
# KERN-DATA/), copied first so the build's own files win. KERN-DATA/ is never deleted here.
STARTER_CARD := $(ROOT)/../spikes/starter/card
dist: all
ifneq ($(TARGET),force)
	@echo "dist is for TARGET=force"; exit 1
else
	rm -rf $(CARD)
	mkdir -p $(CARD)/bin $(CARD)/lib $(CARD)/share $(CARD)/install $(CARD)/dev
	if [ -d $(STARTER_CARD) ]; then cp -r $(STARTER_CARD)/. $(dir $(CARD)); \
	else echo "  WARN no $(STARTER_CARD): the card lacks the starter files (STARTER_ABI)"; fi
	cp $(ROOT)/launch/kern-launch.sh $(CARD)/bin/kern-launch
	cp $(ROOT)/update/kern-update.sh $(CARD)/bin/kern-update
	chmod 755 $(CARD)/bin/kern-launch $(CARD)/bin/kern-update
	# The card updater (docs/concept/54): the release key and the CA roots that https checks, the default server.
	mkdir -p $(CARD)/share/update
	[ ! -f $(ROOT)/update/release.pub ] || cp $(ROOT)/update/release.pub $(CARD)/share/update/release.pub
	cp $(ROOT)/update/roots.pem $(CARD)/share/update/roots.pem
	cp $(ROOT)/update/update-url $(CARD)/install/update-url
	@[ -f $(CARD)/share/update/release.pub ] || echo "  WARN no update/release.pub: this card has no release key, so it cannot install updates (docs/concept/54 §3)"
	@[ -n "$(HAVE_TLS)" ] || echo "  WARN kern-fetch has no TLS (tools/build-mbedtls.sh force): this card can update over http:// only"
	for b in $(BINS); do [ -f $$b ] && cp $$b $(CARD)/bin/ && $(CROSS)strip $(CARD)/bin/$$(basename $$b) || true; done
	# exFAT has no symlinks: the library goes under its soname (02 §8).
	cp -L $(SDL3_PREFIX)/lib/libSDL3.so.0 $(CARD)/lib/libSDL3.so.0
	[ ! -d $(ROOT)/ui/assets ] || cp -r $(ROOT)/ui/assets $(CARD)/share/
	# SETTINGS > SCREEN > THEME (docs/concept/23): kern-ui finds ../share/theme/default.theme and
	# switches to graphite.theme beside it.
	mkdir -p $(CARD)/share/theme && cp $(ROOT)/ui/theme/default.theme $(ROOT)/ui/theme/graphite.theme $(CARD)/share/theme/
	[ ! -d $(ROOT)/share ] || cp -r $(ROOT)/share/. $(CARD)/share/
	# The licence and the third-party notices travel with the binaries (MIT and zlib parts).
	cp $(ROOT)/../LICENSE $(ROOT)/../THIRD_PARTY_NOTICES.md $(CARD)/share/
	# The licences of what the update tools carry (THIRD_PARTY_NOTICES.md): Monocypher always, Mbed TLS when kern-fetch has TLS.
	mkdir -p $(CARD)/share/licenses && cp $(ROOT)/third_party/monocypher/LICENCE.md $(CARD)/share/licenses/monocypher-LICENCE.md
	[ -z "$(HAVE_TLS)" ] || cp $(MBEDTLS)/LICENSE $(CARD)/share/licenses/mbedtls-LICENSE
	# Demo content (content/KERN-DATA: the showcase project NOCTURNE, tools/showcase). -n: a project the
	# player saved over on this card stays theirs.
	[ ! -d $(ROOT)/content ] || cp -rn $(ROOT)/content/. $(dir $(CARD))
	echo "$(BUILD_ID) $(TOOLCHAIN) $$(date -u +%Y-%m-%dT%H:%MZ)" > $(CARD)/kern.id
	@[ -f $(CARD)/install/STARTER_ABI ] && echo "  OK   install/STARTER_ABI: $$(cat $(CARD)/install/STARTER_ABI)" \
	  || echo "  WARN install/STARTER_ABI missing"
	@echo "card folder: $(CARD)"; du -sh $(CARD)
endif

-include $(shell find $(OBJ) -name '*.d' 2>/dev/null)
