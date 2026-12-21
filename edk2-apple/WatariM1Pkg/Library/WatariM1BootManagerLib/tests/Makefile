# SPDX-License-Identifier: MIT
# Host test of WatariBootSource (U-34). Run: make -C <this directory> test
ifeq ($(origin CC),default)
CC := $(firstword $(wildcard /opt/homebrew/opt/llvm/bin/clang) clang)
endif
CFLAGS := -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -DWBS_HOST
BUILD  := build
.PHONY: test clean freestanding
test: $(BUILD)/test_bootsource freestanding
	./$(BUILD)/test_bootsource
	@echo "ALL TESTS PASSED"
freestanding: | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector -DWBS_HOST -c ../WatariBootSource.c -o $(BUILD)/fs.o
	@if nm $(BUILD)/fs.o | grep -q ' U '; then echo "undefined symbols in the core:"; nm $(BUILD)/fs.o | grep ' U '; exit 1; fi
	$(CC) -std=c11 -Wall -Wextra -Werror -ffreestanding -c ../WatariBootSource.c -o $(BUILD)/empty.o
	@if nm $(BUILD)/empty.o | grep -q ' T '; then echo "production: core must compile to nothing"; exit 1; fi
$(BUILD)/test_bootsource: test_bootsource.c ../WatariBootSource.c ../WatariBootSource.h | $(BUILD)
	$(CC) $(CFLAGS) test_bootsource.c ../WatariBootSource.c -o $@
$(BUILD):
	@mkdir -p $(BUILD)
clean:
	rm -rf $(BUILD)
