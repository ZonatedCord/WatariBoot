# SPDX-License-Identifier: BSD-2-Clause-Patent
# Host tests of WatariSpiKbdPlatformLib (no cross toolchain). Run: make -C <this directory> test
# test_layer feeds the parser the guest FDT that the layer's OWN builder (el2/vgic/fdt_build.c, el2/boot/spi_windows.c) produces.
CC ?= clang
WARN = -std=c11 -Wall -Wextra -Werror
CFLAGS = $(WARN) -O1 -g -DWSKP_HOST -I../../../Include -I.

EL2 = ../../../../../el2
EL2OBJS = hvc_vendor fdt_m1 uart fb fdt vgic vcif intr_map pirq pirq_guard pirq_aic v2m ram_map pt maps cpu_start apple_fiq idreg_tbl \
          guest_place fdt_build pmlog fbshadow sysreg_catch vpmu_pmc0 diag usb_windows canary spi_windows
EL2LIB = $(addprefix $(EL2)/build/,$(addsuffix .o,$(EL2OBJS)))

CORE = ../WatariSpiKbdPlatformCore.c

test_lib: test_lib.c $(CORE) ../../../Include/Library/WatariSpiKbdPlatformLib.h
	$(CC) $(CFLAGS) test_lib.c $(CORE) -o $@

# The layer objects come from el2's own Makefile (host build, same flags as its tests).
$(EL2LIB): $(EL2)/Makefile
	$(MAKE) -s -C $(EL2) $(addprefix build/,$(addsuffix .o,$(EL2OBJS)))

test_layer: test_layer.c $(CORE) $(EL2LIB) ../../../Include/Library/WatariSpiKbdPlatformLib.h
	$(CC) $(CFLAGS) -I$(EL2)/include -I$(EL2)/boot test_layer.c $(CORE) $(EL2LIB) -o $@

.PHONY: test clean
test: test_lib test_layer
	./test_lib
	./test_layer

clean:
	rm -rf test_lib test_lib.dSYM test_layer test_layer.dSYM
