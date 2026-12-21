# SPDX-License-Identifier: MIT
# Host tests of the disk guard core (U-32b). Run: make -C <this directory> test
# Homebrew clang when present (Apple's cc with ASan hangs before main on macOS 26, see the classifier's Makefile).
ifeq ($(origin CC),default)
CC := $(firstword $(wildcard /opt/homebrew/opt/llvm/bin/clang) clang)
endif
PKG    := ../../..
CLS    := $(PKG)/Library/WatariDiskClassifyLib
CFLAGS := -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -DWDC_HOST -I$(PKG)/Include -I..
SRC    := ../WatariUsbGuardCore.c $(CLS)/WatariDiskClassify.c
BUILD  := build

.PHONY: test clean
test: $(BUILD)/test_guard freestanding
	rm -rf $(BUILD)/fx
	python3 -I gen_fixtures.py $(BUILD)/fx
	./$(BUILD)/test_guard $(BUILD)/fx
	@echo "ALL TESTS PASSED"

# The core must build without libc and leave no undefined symbol but WatariDiskClassify (the library).
.PHONY: freestanding
freestanding: | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector -DWDC_HOST -I$(PKG)/Include -I.. -c ../WatariUsbGuardCore.c -o $(BUILD)/core.o
	@if nm $(BUILD)/core.o | grep ' U ' | grep -qv 'WatariDiskClassify'; then echo "undefined symbols in the core:"; nm $(BUILD)/core.o | grep ' U '; exit 1; fi

$(BUILD)/test_guard: test_guard.c $(SRC) ../WatariUsbGuardCore.h | $(BUILD)
	$(CC) $(CFLAGS) test_guard.c $(SRC) -o $@

$(BUILD):
	@mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
