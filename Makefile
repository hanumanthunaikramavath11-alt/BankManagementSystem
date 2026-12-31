CXX ?= g++
CPPFLAGS += -Iinclude
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic
LDLIBS += -lcrypto
BUILD := build
CORE := $(BUILD)/bank.o
.PHONY: all test benchmark clean
all: $(BUILD)/bank_app $(BUILD)/bank_tests $(BUILD)/bank_benchmark
$(BUILD):
	mkdir -p $@
$(CORE): src/bank.cpp include/bank/bank.hpp | $(BUILD)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
$(BUILD)/bank_app: src/main.cpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ $(LDLIBS) -o $@
$(BUILD)/bank_tests: tests/test_bank.cpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ $(LDLIBS) -o $@
$(BUILD)/bank_benchmark: benchmarks/workload.cpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ $(LDLIBS) -o $@
test: $(BUILD)/bank_tests $(BUILD)/bank_app
	./$(BUILD)/bank_tests
	bash tests/smoke.sh ./$(BUILD)/bank_app
benchmark: $(BUILD)/bank_benchmark
	./$(BUILD)/bank_benchmark
clean:
	rm -rf $(BUILD)
