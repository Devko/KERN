# Included after kern/Makefile: make -f kern/Makefile -f bench.mk TARGET=force ... bench
# Builds $(BUILD)/kern-bench with exactly the engine's flags (ENGINE_CXX, LDFLAGS).
SPIKE ?= $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
SUBWERK ?= 1
BENCH_FLAGS = $(CPPFLAGS) -I$(SPIKE) $(TGT_DEF) -DKERN_ENGINE=1 $(ENGINE_CXX) -DKERN_BENCH_SUBWERK=$(SUBWERK)
BENCH_OBJS := $(OBJ)/bench/bench.o $(if $(filter 1,$(SUBWERK)),$(OBJ)/bench/subwerk.o)
$(OBJ)/bench/bench.o: $(SPIKE)/bench.cpp $(ENGINE_LIB)
	@mkdir -p $(@D)
	$(CXX) $(BENCH_FLAGS) -c $< -o $@
# SubWerk as its own Makefile builds it (C++17), without -Werror: not our code to fix.
$(OBJ)/bench/subwerk.o: $(SPIKE)/subwerk/synth.cpp
	@mkdir -p $(@D)
	$(CXX) $(filter-out -std=c++20 -Werror -MMD -MP,$(BENCH_FLAGS)) -std=c++17 -Wno-psabi -c $< -o $@
$(BUILD)/kern-bench: $(BENCH_OBJS) $(call objs,engine,$(COMPAT_SRCS)) $(ENGINE_LIB)
	$(CXX) $(LDFLAGS) $(BENCH_LDFLAGS) -o $@ $(filter %.o,$^) $(ENGINE_LIB) $(ENGINE_LDLIBS)
.PHONY: bench
bench: $(BUILD)/kern-bench
