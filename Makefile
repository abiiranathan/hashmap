# Makefile for Swiss Table Hashmap
# Supports Linux, macOS, and Windows (with MinGW)

# Compiler settings
CC = gcc
CFLAGS = -std=c23 -Wall -Wextra -Werror -O3 -march=native -flto -msse2 -mavx2
DEBUG_CFLAGS = -std=c23 -Wall -Wextra -Werror -pedantic -g -O0 -DDEBUG -fsanitize=address -fsanitize=undefined -msse2 -mavx2

# Platform-specific settings
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Linux)
    LDFLAGS = -lm
endif
ifeq ($(UNAME_S),Darwin)
    LDFLAGS = -lm
endif
ifeq ($(OS),Windows_NT)
    LDFLAGS = -lm
    EXE_SUFFIX = .exe
endif

# Installation directories
PREFIX ?= /usr/local
INCLUDEDIR = $(PREFIX)/include
LIBDIR = $(PREFIX)/lib

# Source files
HASHMAP_SRC = swiss_hashmap.c
TEST_SRC = swiss_hashmap_test.c
HEADER = swiss_hashmap.h

# Object files
HASHMAP_OBJ = $(HASHMAP_SRC:.c=.o)
TEST_OBJ = $(TEST_SRC:.c=.o)
DEBUG_HASHMAP_OBJ = $(HASHMAP_SRC:.c=_debug.o)
DEBUG_TEST_OBJ = $(TEST_SRC:.c=_debug.o)

# Library files
STATIC_LIB = libswiss_hashmap.a
SHARED_LIB = libswiss_hashmap.so

# Executables
TEST_EXE = swiss_test$(EXE_SUFFIX)
DEBUG_TEST_EXE = swiss_test_debug$(EXE_SUFFIX)

# Default target
.PHONY: all
all: $(TEST_EXE) $(STATIC_LIB)

# Release build
$(TEST_EXE): $(HASHMAP_OBJ) $(TEST_OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(HASHMAP_OBJ): $(HASHMAP_SRC) $(HEADER)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TEST_OBJ): $(TEST_SRC) $(HEADER)
	$(CC) $(CFLAGS) -c -o $@ $<

# Static library
$(STATIC_LIB): $(HASHMAP_OBJ)
	ar rcs $@ $^

# Shared library (Linux/macOS)
$(SHARED_LIB): $(HASHMAP_SRC) $(HEADER)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $< $(LDFLAGS)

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

# Memory check with valgrind (Linux/macOS only)
.PHONY: memcheck
memcheck: debug
	@if command -v valgrind >/dev/null 2>&1; then \
		echo "Running memory leak check..."; \
		valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes ./$(DEBUG_TEST_EXE); \
	else \
		echo "Valgrind not found, skipping memory check"; \
	fi

# Performance profiling (requires perf on Linux)
.PHONY: profile
profile: $(TEST_EXE)
	@if command -v perf >/dev/null 2>&1; then \
		echo "Running performance profile..."; \
		perf record -g ./$(TEST_EXE); \
		perf report; \
	else \
		echo "perf not found, skipping profiling"; \
	fi

# Install library and headers
.PHONY: install
install: $(STATIC_LIB) $(HEADER)
	@echo "Installing to $(PREFIX)..."
	@install -d $(INCLUDEDIR) $(LIBDIR)
	@install -m 644 $(HEADER) $(INCLUDEDIR)/
	@install -m 644 $(STATIC_LIB) $(LIBDIR)/
	@if [ -f $(SHARED_LIB) ]; then \
		install -m 755 $(SHARED_LIB) $(LIBDIR)/; \
	fi
	@echo "Installation complete"

# Uninstall library and headers
.PHONY: uninstall
uninstall:
	@echo "Removing installed files..."
	@rm -f $(INCLUDEDIR)/$(HEADER)
	@rm -f $(LIBDIR)/$(STATIC_LIB)
	@rm -f $(LIBDIR)/$(SHARED_LIB)
	@echo "Uninstall complete"

# Clean build artifacts
.PHONY: clean
clean:
	@echo "Cleaning build artifacts..."
	@rm -f $(HASHMAP_OBJ) $(TEST_OBJ) $(DEBUG_HASHMAP_OBJ) $(DEBUG_TEST_OBJ)
	@rm -f $(TEST_EXE) $(DEBUG_TEST_EXE)
	@rm -f $(STATIC_LIB) $(SHARED_LIB)
	@rm -f perf.data perf.data.old
	@echo "Clean complete"

# Show help
.PHONY: help
help:
	@echo "Swiss Table Hashmap Makefile"
	@echo ""
	@echo "Targets:"
	@echo "  all        - Build test executable and static library (default)"
	@echo "  debug      - Build debug version with sanitizers"
	@echo "  test       - Run release tests"
	@echo "  test-debug - Run debug tests"
	@echo "  memcheck   - Run valgrind memory check (requires valgrind)"
	@echo "  profile    - Run performance profiling (requires perf)"
	@echo "  install    - Install library and headers to $(PREFIX)"
	@echo "  uninstall  - Remove installed files"
	@echo "  clean      - Remove all build artifacts"
	@echo "  help       - Show this help message"
	@echo ""
	@echo "Variables:"
	@echo "  PREFIX     - Installation prefix (default: /usr/local)"
	@echo "  CC         - Compiler (default: gcc)"
