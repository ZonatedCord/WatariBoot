# SPDX-License-Identifier: BSD-2-Clause-Patent
# Host tests of WatariSpiKbdSsdtDxe's AML builder. Run: make -C <this directory> test
# test_ssdt checks the bytes by hand-decoding; test_aml.py decompiles them with iasl (skipped with a notice if iasl is not installed)
# and runs tools/check-dsdt-spikbd.py on the result.
CC ?= clang
CFLAGS = -std=c11 -Wall -Wextra -Werror -O1 -g -DWSKP_HOST -I../../../Include -I..

CORE = ../WatariSpiKbdSsdtCore.c ../../../Library/WatariSpiKbdPlatformLib/WatariSpiKbdPlatformCore.c

test_ssdt: test_ssdt.c $(CORE) ../WatariSpiKbdSsdtCore.h
	$(CC) $(CFLAGS) test_ssdt.c $(CORE) -o $@

.PHONY: test clean
test: test_ssdt
	./test_ssdt
	mkdir -p build && ./test_ssdt --dump build
	python3 -I test_aml.py build

clean:
	rm -rf test_ssdt test_ssdt.dSYM build
