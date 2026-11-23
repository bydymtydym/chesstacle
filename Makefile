CXX      ?= g++
CXXFLAGS ?= -O3 -march=native -std=c++20 -Wall -Wextra -Wshadow -DNDEBUG -fno-omit-frame-pointer
DEPFLAGS := -MMD -MP
LDFLAGS  ?= -flto
LDLIBS   ?= -pthread

BUILD := build
OBJ   := $(BUILD)/obj
ENGINE_SRC := src/bitboard.cpp src/board.cpp src/movegen.cpp src/types.cpp src/output.cpp src/eval.cpp src/see.cpp src/search.cpp src/book.cpp src/uci.cpp
ENGINE_OBJ := $(ENGINE_SRC:src/%.cpp=$(OBJ)/%.o)

all: $(BUILD)/chesstacle

$(OBJ)/%.o: src/%.cpp | $(OBJ)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c $< -o $@

$(BUILD)/chesstacle: $(ENGINE_OBJ) | $(BUILD)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) $(ENGINE_OBJ) -o $@ $(LDLIBS)

$(BUILD)/perft: tests/perft.cpp $(filter-out $(OBJ)/uci.o $(OBJ)/search.o $(OBJ)/eval.o $(OBJ)/book.o,$(ENGINE_OBJ)) | $(BUILD)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

$(BUILD)/tuner: tools/tuner.cpp $(filter-out $(OBJ)/uci.o $(OBJ)/search.o $(OBJ)/book.o,$(ENGINE_OBJ)) | $(BUILD)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

$(BUILD)/see_test: tests/see_test.cpp $(filter-out $(OBJ)/uci.o $(OBJ)/search.o,$(ENGINE_OBJ)) | $(BUILD)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

$(BUILD)/polyglot_test: tests/polyglot_test.cpp $(filter-out $(OBJ)/uci.o,$(ENGINE_OBJ)) | $(BUILD)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)

$(OBJ) $(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD)

-include $(wildcard $(OBJ)/*.d)

.PHONY: all clean

# Full verification gate: rules, SEE, tactics, endgames, clocks, Lichess protocol.
test: $(BUILD)/chesstacle $(BUILD)/perft $(BUILD)/see_test
	./$(BUILD)/perft
	./$(BUILD)/see_test
	python3 tools/tactics_test.py $(BUILD)/chesstacle 10
	python3 tests/endgame_test.py
	python3 tests/time_control_test.py
	python3 tests/lichess_mock_test.py
	python3 tests/smp_stale_test.py
	python3 tests/tc_budget_test.py
	python3 tests/keymap_test.py
	python3 tools/ui_arrow_test.py

.PHONY: test

$(BUILD)/pst_fit: tools/pst_fit.cpp $(filter-out $(OBJ)/uci.o $(OBJ)/search.o $(OBJ)/book.o,$(ENGINE_OBJ)) | $(BUILD)
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDLIBS)
