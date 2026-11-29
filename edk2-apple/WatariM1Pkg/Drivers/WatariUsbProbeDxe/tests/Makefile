# SPDX-License-Identifier: BSD-2-Clause-Patent
# Host test of the watari-usb G1b reader core (no cross toolchain). Run: make -C <this directory> test
CC ?= clang

test_core: test_core.c ../WatariUsbProbeCore.c ../WatariUsbProbeCore.h
	$(CC) -std=c11 -Wall -Wextra -Werror -O1 -g -DWUP_HOST -I.. test_core.c ../WatariUsbProbeCore.c -o $@

.PHONY: test clean
test: test_core
	./test_core

clean:
	rm -rf test_core test_core.dSYM
