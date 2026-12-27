# SPDX-License-Identifier: BSD-2-Clause-Patent
# Host tests of the watari-usb G3 cores (DART, BOT/SCSI read, xHCI ring structures). Run: make -C <this directory> test
CC ?= clang
CFLAGS = -std=c11 -Wall -Wextra -Werror -O1 -g -DWDA_HOST -DWUB_HOST -DWXR_HOST -DWUL_HOST -DWUP2_HOST -DWUH_HOST -I..
BINS = test_dart test_bot test_ring test_ladder

test_dart: test_dart.c ../WatariDartCore.c ../WatariDartCore.h
	$(CC) $(CFLAGS) test_dart.c ../WatariDartCore.c -o $@
test_bot: test_bot.c ../WatariUsbBotCore.c ../WatariUsbBotCore.h
	$(CC) $(CFLAGS) test_bot.c ../WatariUsbBotCore.c -o $@
test_ring: test_ring.c ../WatariXhciRingCore.c ../WatariXhciRingCore.h
	$(CC) $(CFLAGS) test_ring.c ../WatariXhciRingCore.c -o $@
LADDER = ../WatariUsbLadderCore.c ../WatariUsbPhyCore.c ../../WatariDwc3HostDxe/WatariDwc3HostCore.c
test_ladder: test_ladder.c $(LADDER) ../WatariUsbLadderCore.h ../WatariUsbPhyCore.h ../../WatariDwc3HostDxe/WatariDwc3HostCore.h
	$(CC) $(CFLAGS) test_ladder.c $(LADDER) -o $@

.PHONY: test clean
test: $(BINS)
	./test_dart && ./test_bot && ./test_ring && ./test_ladder

clean:
	rm -rf $(BINS) $(BINS:%=%.dSYM)
