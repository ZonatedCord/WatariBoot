# SPDX-License-Identifier: BSD-2-Clause-Patent
# Host tests of the watari-usb G1b reader (no cross toolchain). Run: make -C <this directory> test
CC ?= clang
CFLAGS = -std=c11 -Wall -Wextra -Werror -O1 -g -DWUP_HOST -I..

test_core: test_core.c ../WatariUsbProbeCore.c ../WatariUsbProbeCore.h
	$(CC) $(CFLAGS) test_core.c ../WatariUsbProbeCore.c -o $@

test_block: test_block.c ../WatariUsbProbeBlock.c ../WatariUsbProbeBlock.h ../WatariUsbProbeFont.h ../WatariUsbProbeCore.c ../WatariUsbProbeCore.h
	$(CC) $(CFLAGS) test_block.c ../WatariUsbProbeBlock.c ../WatariUsbProbeCore.c -o $@

.PHONY: test clean
test: test_core test_block
	./test_core
	./test_block

clean:
	rm -rf test_core test_block test_core.dSYM test_block.dSYM
