# SPDX-License-Identifier: MIT
# Host tests of WatariUsbSsdtCore (U-40). Run: make -C <this directory> test
ifeq ($(origin CC),default)
CC := $(firstword $(wildcard /opt/homebrew/opt/llvm/bin/clang) clang)
endif
CFLAGS := -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -I..
BUILD  := build
.PHONY: test clean
test: $(BUILD)/test_ssdt
	rm -rf $(BUILD)/aml && mkdir -p $(BUILD)/aml
	./$(BUILD)/test_ssdt $(BUILD)/aml
	python3 -I compare_aml.py $(BUILD)/aml $(BUILD)/ref
	$(CC) -std=c11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -c ../WatariUsbSsdtCore.c -o $(BUILD)/core.o
	@if nm $(BUILD)/core.o | grep -q ' U '; then echo "undefined symbols in the core"; exit 1; fi
	@echo "ALL TESTS PASSED"
$(BUILD)/test_ssdt: test_ssdt.c ../WatariUsbSsdtCore.c ../WatariUsbSsdtCore.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) test_ssdt.c ../WatariUsbSsdtCore.c -o $@
clean:
	rm -rf $(BUILD)
