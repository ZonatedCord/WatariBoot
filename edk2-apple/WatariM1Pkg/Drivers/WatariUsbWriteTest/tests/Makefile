# SPDX-License-Identifier: MIT
# Host tests of the U-38 write-test core (fake device with a write log; also compared with the Python pattern). Run: make -C <this directory> test
ifeq ($(origin CC),default)
CC := $(firstword $(wildcard /opt/homebrew/opt/llvm/bin/clang) clang)
endif
BOT    := ../../WatariUsbRoReadDxe
CFLAGS := -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -DWUB_HOST -I.. -I$(BOT)
SRC    := ../WatariUsbWriteTestCore.c $(BOT)/WatariUsbBotCore.c
BUILD  := build

.PHONY: test clean
test: $(BUILD)/test_writetest freestanding
	rm -rf $(BUILD)/fx && mkdir -p $(BUILD)/fx
	python3 -I ../../../../../tools/usb-install/make-scratch-image.py --out $(BUILD)/fx/disk.img >/dev/null
	./$(BUILD)/test_writetest $(BUILD)/fx/disk.img $(BUILD)/fx/written.img
	python3 -I ../../../../../tools/usb-install/verify-write-test.py selftest-core $(BUILD)/fx/disk.img $(BUILD)/fx/written.img
	@echo "ALL TESTS PASSED"

# The core must build without libc: only the SHA-256 of the BOT core may be undefined.
.PHONY: freestanding
freestanding: | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector -DWUB_HOST -I.. -I$(BOT) -c ../WatariUsbWriteTestCore.c -o $(BUILD)/core.o
	@if nm $(BUILD)/core.o | grep ' U ' | grep -qv 'WubSha256'; then echo "undefined symbols in the core:"; nm $(BUILD)/core.o | grep ' U '; exit 1; fi

$(BUILD)/test_writetest: test_writetest.c $(SRC) ../WatariUsbWriteTestCore.h | $(BUILD)
	$(CC) $(CFLAGS) test_writetest.c $(SRC) -o $@

$(BUILD):
	@mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
