# Default: dynamic build
CXX = g++
CXXFLAGS = -O3 -Wall -Wextra -fopenmp -flto=auto -fmerge-all-constants -fdata-sections -ffunction-sections -fno-plt -fno-rtti
LDFLAGS = -fopenmp -flto -ffunction-sections -fdata-sections -fno-plt -Wl,--gc-sections -Wl,--strip-all -Wl,--as-needed -Wl,-z,relro -Wl,-z,now

# Static build flags (enabled with STATIC=1)
ifeq ($(STATIC),1)
    CXXFLAGS += -static
    LDFLAGS = -static -fopenmp -flto=auto -ffunction-sections -fdata-sections -fno-plt -Wl,--gc-sections -Wl,--strip-all -Wl,--as-needed -Wl,-z,relro -Wl,-z,now
endif

# Use the number of available processors from nproc
NUM_PROCESSORS := $(shell nproc 2>/dev/null || sysctl -n hw.ncpu)

# Set the default number of jobs to the number of available processors
MAKEFLAGS = -j$(NUM_PROCESSORS)

SRC_DIR = $(CURDIR)/src
OBJ_DIR = $(CURDIR)/obj
INSTALL_DIR = $(HOME)/.local/bin

SRC_FILES = bulk_rename++.cpp case_modes.cpp rename.cpp journal.cpp
OBJ_FILES = $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(SRC_FILES))

all: bulk_rename++

bulk_rename++: $(OBJ_FILES)
	$(CXX) $(LDFLAGS) $^ -o $@ $(LIBS)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp $(SRC_DIR)/headers.h $(SRC_DIR)/journal.h
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c $< -o $@

TEST_DIR = $(OBJ_DIR)/tests

$(TEST_DIR)/%: tests/%.cpp tests/test_support.hpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -std=c++17 $< $(LDFLAGS) -o $@

test: bulk_rename++ $(TEST_DIR)/regression
	$(TEST_DIR)/regression ./bulk_rename++

benchmark-runner: $(TEST_DIR)/benchmark_threads

clean:
	rm -rf $(OBJ_DIR) bulk_rename++

.PHONY: clean test benchmark-runner

install: bulk_rename++
	install -m 755 bulk_rename++ $(INSTALL_DIR)

uninstall:
	rm -f $(INSTALL_DIR)/bulk_rename++
