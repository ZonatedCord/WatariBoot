# SPDX-License-Identifier: BSD-2-Clause-Patent
# Host tests of WatariSpiKbdSsdtDxe's AML builder. Run: make -C <this directory> test
# test_ssdt checks the bytes by hand-decoding; test_aml.py decompiles them with iasl (skipped with a notice if iasl is not installed)
# and runs tools/check-dsdt-spikbd.py on the result.
CC ?= clang
CFLAGS = -std=c11 -Wall -Wextra -Werror -O1 -g -DWSKP_HOST -I../../../Include -I..

CORE = ../WatariSpiKbdSsdtCore.c ../../../Library/WatariSpiKbdPlatformLib/WatariSpiKbdPlatformCore.c

# test_contract: the builder's _DSD through the Windows driver's own property store and mode gate (wshdrv_glue.c)
REPO = ../../../../..
WDRV = $(REPO)/drivers/windows/WatariSpiHid
SPIHID = $(REPO)/drivers/spi-hid
# the one limit of the walk that lives in the Windows-only Acpi.c: read from it, so it cannot drift
NAME_MAX = $(shell sed -n 's/^\#define WSH_DSD_NAME_MAX *\([0-9]*\)u.*/\1/p' $(WDRV)/Acpi.c)

test_contract: test_contract.c $(CORE) $(WDRV)/wshdrv_glue.c $(WDRV)/wshdrv_glue.h $(WDRV)/Acpi.c ../WatariSpiKbdSsdtCore.h
	$(CC) $(CFLAGS) -I$(WDRV) -I$(SPIHID)/include -DACPI_NAME_MAX=$(NAME_MAX) test_contract.c $(CORE) $(WDRV)/wshdrv_glue.c $(wildcard $(SPIHID)/src/*.c) -o $@

test_ssdt: test_ssdt.c $(CORE) ../WatariSpiKbdSsdtCore.h
	$(CC) $(CFLAGS) test_ssdt.c $(CORE) -o $@

.PHONY: test clean
test: test_ssdt test_contract
	./test_ssdt
	./test_contract
	mkdir -p build && ./test_ssdt --dump build
	python3 -I test_aml.py build

clean:
	rm -rf test_ssdt test_ssdt.dSYM test_contract test_contract.dSYM build
