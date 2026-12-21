# SPDX-License-Identifier: MIT
# Host check of the portable glue of WatariSpiHid.sys (wshdrv_glue.c) against the libraries in drivers/spi-hid.
# The Windows-only files (Driver.c, Hw.c, Acpi.c, Vhf.c) are NOT built here: they need the WDK ("build not verified").
ifeq ($(origin CC),default)
CC := $(firstword $(wildcard /opt/homebrew/opt/llvm/bin/clang) clang)
endif
LIB    := ../../spi-hid
CFLAGS := -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I$(LIB)/include -I.
# The library file list of WatariSpiHid.vcxproj must match this wildcard (make check-list compares them).
SRC    := $(wildcard $(LIB)/src/*.c) wshdrv_glue.c
BUILD  := build

.PHONY: test clean check-list
check-list:
	@a=$$(ls $(LIB)/src/*.c | xargs -n1 basename | sort); b=$$(grep -o 'spi-hid.src.[a-z_]*\.c' WatariSpiHid.vcxproj | sed 's/.*[\\]//' | sort); \
	[ "$$a" = "$$b" ] || { echo "vcxproj library list differs from $(LIB)/src"; exit 1; }

test: check-list $(BUILD)/test_glue
	./$(BUILD)/test_glue

$(BUILD)/test_glue: tests/test_glue.c $(SRC) wshdrv_glue.h | $(BUILD)
	$(CC) $(CFLAGS) tests/test_glue.c $(SRC) -o $@
	$(CC) -std=c11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -I$(LIB)/include -I. -c wshdrv_glue.c -o $(BUILD)/fs_glue.o

$(BUILD):
	@mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
