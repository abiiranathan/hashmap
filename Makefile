# Makefile for Swiss Table Hashmap
# Supports Linux, macOS, and Windows (with MinGW)

# Compiler settings
CC = gcc
CFLAGS = -std=c23 -Wall -Wextra -Werror -O3 -march=native -flto
DEBUG_CFLAGS = -std=c23 -Wall -Wextra -Werror -pedantic -g -O0 -DDEBUG -fsanitize=address -fsanitize=undefined

# Platform-specific settings
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Linux)
    LDFLAGS = -lm -lxxhash
    SIMD_FLAGS = -msse2 -mavx2
endif
ifeq ($(UNAME_S),Darwin)
    LDFLAGS = -lm -lxxhash
    SIMD_FLAGS = -msse2 -mavx2
endif
ifeq ($(OS),Windows_NT)
    LDFLAGS = -lm -lxxhash
    SIMD_FLAGS = -msse2 -mavx2
    EXE_SUFFIX = .exe
endif

# Add SIMD flags
CFLAGS += $(SIMD_FLAGS)
DEBUG_CFLAGS += $(SIMD_FLAGS)

# Source files
HASHMAP_SRC = swiss_hashmap.c
TEST_SRC = swiss_hashmap_test.c
HEADER = swiss_hashmap.h

# Object files
HASHMAP_OBJ = $(HASHMAP_SRC:.c=.o)
TEST_OBJ = $(TEST_SRC:.c=.o)
DEBUG_HASHMAP_OBJ = $(HASHMAP_SRC:.c=_debug.o)
DEBUG_TEST_OBJ = $(TEST_SRC:.c=_debug.o)

# Executables
TEST_EXE = swiss_test$(EXE_SUFFIX)
DEBUG_TEST_EXE = swiss_test_debug$(EXE_SUFFIX)

# Default target
.PHONY: all
all: $(TEST_EXE)

# Release build
$(TEST_EXE): $(HASHMAP_OBJ) $(TEST_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(HASHMAP_OBJ): $(HASHMAP_SRC) $(HEADER)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TEST_OBJ): $(TEST_SRC) $(HEADER)
	$(CC) $(CFLAGS) -c -o $@ $<

# Debug build
.PHONY: debug
debug: $(DEBUG_TEST_EXE)

$(DEBUG_TEST_EXE): $(DEBUG_HASHMAP_OBJ) $(DEBUG_TEST_OBJ)
	$(CC) $(DEBUG_CFLAGS) -o $@ $^ $(LDFLAGS)

$(DEBUG_HASHMAP_OBJ): $(HASHMAP_SRC) $(HEADER)
	$(CC) $(DEBUG_CFLAGS) -c -o $@ $<

$(DEBUG_TEST_OBJ): $(TEST_SRC) $(HEADER)
	$(CC) $(DEBUG_CFLAGS) -c -o $@ $<

# Run tests
.PHONY: test
test: $(TEST_EXE)
	./$(TEST_EXE)

.PHONY: test-debug
test-debug: $(DEBUG_TEST_EXE)
	./$(DEBUG_TEST_EXE)

# Valgrind memory check (Linux/macOS only)
.PHONY: memcheck
memcheck: debug
	@if command -v valgrind >/dev/null 2>&1; then \
		echo "Running memory leak check..."; \
		valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes ./$(DEBUG_TEST_EXE); \
	else \
		echo "Valgrind not found, skipping memory check"; \
	fi

# Performance profiling (Linux only, requires perf)
.PHONY: profile
profile: $(TEST_EXE)
	@if command -v perf >/dev/null 2>&1; then \
		echo "Running performance profile..."; \
		perf record -g ./$(TEST_EXE); \
		perf report; \
	else \
		echo "perf not found, skipping profiling"; \
	fi

# Static analysis with clang-tidy (if available)
.PHONY: lint
lint:
	@if command -v clang-tidy >/dev/null 2>&1; then \
		echo "Running static analysis..."; \
		clang-tidy $(HASHMAP_SRC) $(TEST_SRC) -- $(CFLAGS); \
	else \
		echo "clang-tidy not found, skipping static analysis"; \
	fi

# Format code with clang-format (if available)
.PHONY: format
format:
	@if command -v clang-format >/dev/null 2>&1; then \
		echo "Formatting code..."; \
		clang-format -i $(HASHMAP_SRC) $(TEST_SRC) $(HEADER); \
	else \
		echo "clang-format not found, skipping formatting"; \
	fi

# Benchmark specific targets
.PHONY: bench-insert
bench-insert: $(TEST_EXE)
	@echo "Running insertion benchmark..."
	@./$(TEST_EXE) 2>/dev/null | grep -A 10 "Benchmarking insertions"

.PHONY: bench-lookup
bench-lookup: $(TEST_EXE)
	@echo "Running lookup benchmark..."
	@./$(TEST_EXE) 2>/dev/null | grep -A 15 "Benchmarking lookups"

# Assembly output (for optimization inspection)
.PHONY: asm
asm: $(HASHMAP_SRC)
	$(CC) $(CFLAGS) -S -o swiss_hashmap.s $<
	@echo "Assembly output written to swiss_hashmap.s"

