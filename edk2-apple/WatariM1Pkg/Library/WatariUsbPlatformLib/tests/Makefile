# SPDX-License-Identifier: BSD-2-Clause-Patent
# Host tests of WatariUsbPlatformLib (no cross toolchain). Run: make -C <this directory> test
CC ?= clang
CFLAGS = -std=c11 -Wall -Wextra -Werror -O1 -g -DWUPL_HOST -I../../../Include -I.

SRC = ../WatariUsbPlatformCore.c fake_mmio.c

test_lib: test_lib.c fake_mmio.h $(SRC) ../../../Include/Library/WatariUsbPlatformLib.h
	$(CC) $(CFLAGS) test_lib.c $(SRC) -o $@

.PHONY: test clean
test: test_lib
	./test_lib

clean:
	rm -rf test_lib test_lib.dSYM
