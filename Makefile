CXX        := g++
CXXFLAGS   := -std=c++20 -O2 -Wall -Wextra -Wpedantic -Iinclude
ASAN_FLAGS := -std=c++20 -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Wpedantic -Iinclude

TARGET    := fata-g
SRC_DIR   := src
BUILD_DIR := build
ASAN_DIR  := build/asan

LIB_SRCS := \
	$(SRC_DIR)/cli.cpp \
	$(SRC_DIR)/circuit.cpp \
	$(SRC_DIR)/parser.cpp \
	$(SRC_DIR)/simulator.cpp \
	$(SRC_DIR)/fault.cpp \
	$(SRC_DIR)/fault_sim.cpp \
	$(SRC_DIR)/atpg.cpp \
	$(SRC_DIR)/reporter.cpp

MAIN_SRC  := $(SRC_DIR)/main.cpp
LIB_OBJS  := $(patsubst $(SRC_DIR)/%.cpp,$(BUILD_DIR)/%.o,$(LIB_SRCS))
ASAN_OBJS := $(patsubst $(SRC_DIR)/%.cpp,$(ASAN_DIR)/%.o,$(LIB_SRCS))
MAIN_OBJ  := $(BUILD_DIR)/main.o

.PHONY: all asan qt-gui gui test clean

all: $(TARGET)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(ASAN_DIR):
	mkdir -p $(ASAN_DIR)

HEADERS   := $(wildcard include/*.hpp)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.cpp $(HEADERS) | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(ASAN_DIR)/%.o: $(SRC_DIR)/%.cpp $(HEADERS) | $(ASAN_DIR)
	$(CXX) $(ASAN_FLAGS) -c $< -o $@

$(TARGET): $(LIB_OBJS) $(MAIN_OBJ)
	$(CXX) $(CXXFLAGS) $^ -o $@

asan: $(ASAN_OBJS) | $(ASAN_DIR)
	$(CXX) $(ASAN_FLAGS) $(ASAN_OBJS) $(MAIN_SRC) -o $(TARGET)-asan

qt-gui:
	cmake -S . -B $(BUILD_DIR)/qt
	cmake --build $(BUILD_DIR)/qt -j"$$(nproc)"

gui: qt-gui
	./$(BUILD_DIR)/qt/fata-g-qt

test: $(TARGET) asan $(ASAN_OBJS)
	$(CXX) $(ASAN_FLAGS) $(ASAN_OBJS) tests/test_m1.cpp -o $(BUILD_DIR)/test_m1
	./$(BUILD_DIR)/test_m1
	$(CXX) $(ASAN_FLAGS) $(ASAN_OBJS) tests/test_m2.cpp -o $(BUILD_DIR)/test_m2
	./$(BUILD_DIR)/test_m2
	$(CXX) $(ASAN_FLAGS) $(ASAN_OBJS) tests/test_m3.cpp -o $(BUILD_DIR)/test_m3
	./$(BUILD_DIR)/test_m3
	$(CXX) $(ASAN_FLAGS) $(ASAN_OBJS) tests/test_m4.cpp -o $(BUILD_DIR)/test_m4
	./$(BUILD_DIR)/test_m4
	$(CXX) $(CXXFLAGS) $(LIB_OBJS) tests/test_m5.cpp -o $(BUILD_DIR)/test_m5
	./$(BUILD_DIR)/test_m5
	$(CXX) $(ASAN_FLAGS) $(ASAN_OBJS) tests/test_m6.cpp -o $(BUILD_DIR)/test_m6
	./$(BUILD_DIR)/test_m6
	$(CXX) $(CXXFLAGS) tests/test_cli_e2e.cpp -o $(BUILD_DIR)/test_cli_e2e
	./$(BUILD_DIR)/test_cli_e2e

clean:
	rm -rf $(BUILD_DIR) $(TARGET) $(TARGET)-asan
