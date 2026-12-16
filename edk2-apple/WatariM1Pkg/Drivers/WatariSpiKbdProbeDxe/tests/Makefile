# SPDX-License-Identifier: BSD-2-Clause-Patent
# Host tests of WatariSpiKbdProbeDxe's core, over the SAME library sources as the driver (drivers/spi-hid/src), ASan + UBSan.
# Run: make -C <this directory> test
ifeq ($(origin CC),default)
CC := $(firstword $(wildcard /opt/homebrew/opt/llvm/bin/clang) clang)
endif
SPIHID = ../../../../../drivers/spi-hid
CFLAGS = -std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -I$(SPIHID)/include -I..
SRC = ../WatariSpiKbdProbeCore.c $(wildcard $(SPIHID)/src/*.c)

test_core: test_core.c $(SRC) ../WatariSpiKbdProbeCore.h $(wildcard $(SPIHID)/include/*.h)
	$(CC) $(CFLAGS) test_core.c $(SRC) -o $@

.PHONY: test clean
test: test_core
	./test_core

clean:
	rm -rf test_core test_core.dSYM
