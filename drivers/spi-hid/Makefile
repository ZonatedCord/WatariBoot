# SPDX-License-Identifier: MIT
# SPI HID libraries: host build and tests. Every tests/test_*.c is linked with every src/*.c.

CC     ?= clang
CFLAGS := -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -Iinclude
BUILD  := build
SRC    := $(wildcard src/*.c)
HDR    := $(wildcard include/*.h) $(wildcard tests/*.h)
TESTS  := $(patsubst tests/%.c,$(BUILD)/%,$(wildcard tests/test_*.c))

.PHONY: test clean freestanding
test: $(TESTS) freestanding
	@set -e; for t in $(TESTS); do ./$$t; done
	@echo "ALL TESTS PASSED"

# The libraries must build without libc.
freestanding: | $(BUILD)
	@set -e; for f in $(SRC); do $(CC) -std=c11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -Iinclude -c $$f -o $(BUILD)/fs_$$(basename $$f .c).o; done

$(BUILD)/%: tests/%.c $(SRC) $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) $< $(SRC) -o $@

$(BUILD):
	@mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
