# SPDX-License-Identifier: BSD-2-Clause-Patent
# Host tests of the watari-usb G2 host-init core (no cross toolchain). Run: make -C <this directory> test
CC ?= clang
CFLAGS = -std=c11 -Wall -Wextra -Werror -O1 -g -DWUH_HOST -DWATARI_M1_SUSPHY_TRIAL -I..

test_host: test_host.c ../WatariDwc3HostCore.c ../WatariDwc3HostCore.h ../WatariDwc3PortWatch.c ../WatariDwc3PortWatch.h
	$(CC) $(CFLAGS) test_host.c ../WatariDwc3HostCore.c ../WatariDwc3PortWatch.c -o $@

.PHONY: test clean
test: test_host
	./test_host

clean:
	rm -rf test_host test_host.dSYM
