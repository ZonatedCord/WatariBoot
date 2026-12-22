# SPDX-License-Identifier: MIT
# Watari EL2 - host build and tests (no cross toolchain needed).

CC      ?= clang
WARN    := -std=c11 -Wall -Wextra -Werror
INC     := -Iinclude
BUILD   := build
LIBSRC  := vgic/vgic.c vgic/vcif.c vgic/intr_map.c vgic/pirq.c vgic/pirq_guard.c vgic/guard_cfg.c vgic/pirq_aic.c vgic/v2m.c vgic/ram_map.c vgic/pt.c vgic/maps.c vgic/uart.c vgic/fb.c vgic/cpu_start.c vgic/apple_fiq.c vgic/idreg_tbl.c vgic/guest_place.c vgic/fdt_build.c vgic/pmlog.c vgic/fbshadow.c vgic/sysreg_catch.c vgic/vpmu_pmc0.c vgic/diag.c vgic/canary.c
TESTS   := vgic_dist vgic_redist vgic_delivery vgic_sgi vgic_smp vgic_lpi vcif intr_map ram_map pirq_guard guard_cfg pirq_aic v2m pirq_eoi pt core_index uart_s5l fb fdt_m1 cpu_start apple_fiq hvc_vendor plat idreg chk guest_place fdt_build vmpidr pmlog sysreg_catch vpmu_pmc0 fbshadow diag usb_windows usb_windows_g3 canary spi_windows guard_peak

.PHONY: test clean
test: $(addprefix $(BUILD)/test_,$(TESTS)) $(BUILD)/fdt_m1_dump
	@set -e; for t in $(addprefix $(BUILD)/test_,$(TESTS)); do ./$$t; done
	@$(CC) $(WARN) -DWEL2_INJECT_HOST boot/inject_undef.c boot/test_inject_undef.c -o $(BUILD)/test_inject_undef && ./$(BUILD)/test_inject_undef
	@# T6b: smoke run of the host dump tool on the fixture the FDT test wrote (never prints identifying properties)
	@./$(BUILD)/fdt_m1_dump $(BUILD)/fx_j293.dtb > $(BUILD)/fx_j293.out
	@grep -q 'cpu 7 reg=0x10103' $(BUILD)/fx_j293.out && grep -q 'framebuffer base=' $(BUILD)/fx_j293.out
	@! grep -qi 'secret\|serial-number' $(BUILD)/fx_j293.out
	@echo "ok   fdt_m1_dump smoke"
	@# T6a: position-independence checks of both layer images (needs the Homebrew LLVM; skipped without it)
	@if [ -x /opt/homebrew/opt/llvm/bin/clang ]; then $(MAKE) -s -C boot check; else echo "SKIP: pie check (no cross toolchain)"; fi
	@# T6e: the Apple system-register accessors hold exactly the expected mrs/msr encodings (needs the Homebrew LLVM)
	@if [ -x /opt/homebrew/opt/llvm/bin/clang ]; then sh boot/check-apple-enc.sh; else echo "SKIP: Apple encoding check (no cross toolchain)"; fi
	@echo "ALL TESTS PASSED"

# The model itself is built freestanding; tests use the host libc.
$(BUILD)/vgic.o: vgic/vgic.c include/wel2_vgic.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/vcif.o: vgic/vcif.c include/wel2_vcif.h include/wel2_vgic.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/intr_map.o: vgic/intr_map.c include/wel2_intr_map.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/pirq.o: vgic/pirq.c include/wel2_pirq.h include/wel2_intr_map.h include/wel2_vgic.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/pirq_guard.o: vgic/pirq_guard.c include/wel2_pirq_guard.h include/wel2_pirq.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/guard_cfg.o: vgic/guard_cfg.c include/wel2_guard_cfg.h include/wel2_pirq_guard.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/pirq_aic.o: vgic/pirq_aic.c include/wel2_aic.h include/wel2_pirq.h include/wel2_intr_map.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/v2m.o: vgic/v2m.c include/wel2_v2m.h include/wel2_vgic.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/ram_map.o: vgic/ram_map.c include/wel2_ram.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/pt.o: vgic/pt.c include/wel2_pt.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/maps.o: vgic/maps.c include/wel2_maps.h include/wel2_pt.h include/wel2_ram.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/uart.o: vgic/uart.c include/wel2_uart.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/cpu_start.o: vgic/cpu_start.c include/wel2_cpu_start.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/fb.o: vgic/fb.c vgic/font5x7.h include/wel2_fb.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/hvc_vendor.o: vgic/hvc_vendor.c include/wel2_hvc_vendor.h include/wel2_hvc.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/apple_fiq.o: vgic/apple_fiq.c include/wel2_apple_fiq.h include/wel2_apple_sysreg.h include/wel2_vgic.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/idreg_tbl.o: vgic/idreg_tbl.c include/wel2_idreg.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/guest_place.o: vgic/guest_place.c include/wel2_guest_place.h include/wel2_maps.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/pmlog.o: vgic/pmlog.c include/wel2_pmlog.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/fbshadow.o: vgic/fbshadow.c include/wel2_fbshadow.h include/wel2_maps.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/sysreg_catch.o: vgic/sysreg_catch.c include/wel2_sysreg_catch.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/vpmu_pmc0.o: vgic/vpmu_pmc0.c include/wel2_vpmu_pmc0.h include/wel2_sysreg_catch.h include/wel2_apple_sysreg.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/canary.o: vgic/canary.c include/wel2_canary.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/diag.o: vgic/diag.c include/wel2_diag.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

$(BUILD)/fdt_build.o: vgic/fdt_build.c include/wel2_fdt_build.h include/wel2_maps.h include/wel2_usb.h include/wel2_spi.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -c $< -o $@

# watari-usb G1b: boot/usb_windows.c is plain C (runs in the layer, builds for the host).
$(BUILD)/usb_windows.o: boot/usb_windows.c include/wel2_usb.h include/wel2_maps.h include/wel2_pt.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -Iboot -c $< -o $@

# watari-usb U-1: the same file built as a G3 test build, for test_usb_windows_g3 only (test_usb_windows stays the production build).
$(BUILD)/usb_windows_g3.o: boot/usb_windows.c include/wel2_usb.h include/wel2_maps.h include/wel2_pt.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -Iboot -DWEL2_USB_G3_TEST=1 -c $< -o $@

$(BUILD)/test_usb_windows_g3: tests/test_usb_windows_g3.c tests/test.h $(BUILD)/usb_windows_g3.o $(LIBOBJ) | $(BUILD)
	$(CC) $(WARN) -O1 -g $(INC) -pthread -Itests -Iboot $< $(BUILD)/usb_windows_g3.o $(filter-out $(BUILD)/usb_windows.o,$(LIBOBJ)) -o $@

# watari-spi-kbd K-5: boot/spi_windows.c is plain C too.
$(BUILD)/spi_windows.o: boot/spi_windows.c include/wel2_spi.h include/wel2_maps.h include/wel2_pt.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -Iboot -c $< -o $@

# The FDT reader of the boot code is plain C: the FDT tests build it for the host as it is.
$(BUILD)/fdt.o: boot/fdt.c boot/fdt.h boot/boot.h include/wel2_fb.h |$(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -Iboot -c $< -o $@

$(BUILD)/fdt_m1.o: boot/fdt_m1.c boot/fdt_m1.h boot/fdt.h include/wel2_fb.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -Iboot -c $< -o $@

$(BUILD)/fdt_m1_dump: ../tools/m3a/fdt_m1_dump.c $(BUILD)/fdt_m1.o $(BUILD)/fdt.o $(BUILD)/fb.o $(BUILD)/ram_map.o | $(BUILD)
	$(CC) $(WARN) -O1 $(INC) -Iboot ../tools/m3a/fdt_m1_dump.c $(BUILD)/fdt_m1.o $(BUILD)/fdt.o $(BUILD)/fb.o $(BUILD)/ram_map.o -o $@

LIBOBJ := $(BUILD)/hvc_vendor.o $(BUILD)/fdt_m1.o $(BUILD)/uart.o $(BUILD)/fb.o $(BUILD)/fdt.o $(BUILD)/vgic.o $(BUILD)/vcif.o $(BUILD)/intr_map.o $(BUILD)/pirq.o $(BUILD)/pirq_guard.o $(BUILD)/guard_cfg.o $(BUILD)/pirq_aic.o $(BUILD)/v2m.o $(BUILD)/ram_map.o $(BUILD)/pt.o $(BUILD)/maps.o $(BUILD)/cpu_start.o $(BUILD)/apple_fiq.o $(BUILD)/idreg_tbl.o $(BUILD)/guest_place.o $(BUILD)/fdt_build.o $(BUILD)/pmlog.o $(BUILD)/fbshadow.o $(BUILD)/sysreg_catch.o $(BUILD)/vpmu_pmc0.o $(BUILD)/diag.o $(BUILD)/usb_windows.o $(BUILD)/canary.o $(BUILD)/spi_windows.o

$(BUILD)/test_%: tests/test_%.c tests/test.h tests/fake_pirq.h tests/fake_aic.h tests/fdt_build.h tests/fake_apple_sysreg.h tests/fx_j293.h include/wel2_guard_peak.h $(LIBOBJ) | $(BUILD)
	$(CC) $(WARN) -O1 -g $(INC) -pthread -Itests -Iboot $< $(LIBOBJ) -o $@

# T6c: the platform seam. plat_m1.c and plat_select.c are plain C and build for the host; plat_qemu.c (SMC, GIC) does not,
# the test supplies a stand-in table for it and checks the selection and the M1 table itself.
$(BUILD)/plat_m1.o: boot/plat_m1.c boot/plat.h boot/boot.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -Iboot -c $< -o $@

$(BUILD)/plat_select.o: boot/plat_select.c boot/plat.h boot/boot.h | $(BUILD)
	$(CC) $(WARN) -ffreestanding -O2 $(INC) -Iboot -c $< -o $@

$(BUILD)/test_plat: tests/test_plat.c tests/test.h tests/fdt_build.h tests/fx_j293.h $(LIBOBJ) $(BUILD)/plat_m1.o $(BUILD)/plat_select.o | $(BUILD)
	$(CC) $(WARN) -O1 -g $(INC) -Itests -Iboot $< $(LIBOBJ) $(BUILD)/plat_m1.o $(BUILD)/plat_select.o -o $@

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
