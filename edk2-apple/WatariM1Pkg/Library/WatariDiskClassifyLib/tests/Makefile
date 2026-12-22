# SPDX-License-Identifier: MIT
# Host tests of WatariDiskClassify. Run: make -C <this directory> test
# Apple's cc with ASan hangs before main on macOS 26 [verified: measured 2026-12-14, see drivers/spi-hid/Makefile]; use the Homebrew clang when present.
ifeq ($(origin CC),default)
CC := $(firstword $(wildcard /opt/homebrew/opt/llvm/bin/clang) clang)
endif
CFLAGS := -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -DWDC_HOST -I../../../Include
SRC    := ../WatariDiskClassify.c
HDR    := ../../../Include/Library/WatariDiskClassifyLib.h
BUILD  := build

.PHONY: test clean freestanding
test: $(BUILD)/test_classify $(BUILD)/classify_file freestanding
	./$(BUILD)/test_classify
	python3 -I crosscheck.py $(BUILD)/classify_file
	@echo "ALL TESTS PASSED"

# The core must build without libc (and without the host switch only the header types differ).
freestanding: | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector -DWDC_HOST -I../../../Include -c $(SRC) -o $(BUILD)/fs.o
	@if nm $(BUILD)/fs.o | grep -q ' U '; then echo "undefined symbols in the core:"; nm $(BUILD)/fs.o | grep ' U '; exit 1; fi

$(BUILD)/test_classify: test_classify.c $(SRC) $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) test_classify.c $(SRC) -o $@

$(BUILD)/classify_file: classify_file.c $(SRC) $(HDR) | $(BUILD)
	$(CC) $(CFLAGS) classify_file.c $(SRC) -o $@

$(BUILD):
	@mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
