# ==============================================================================
# IPO_OS_Software - Userland Drivers (separate processes using syscalls)
# ==============================================================================

DRIVERS_DIR       := $(PROJECT_ROOT)/drivers
DRIVERS_BUILD_DIR := $(BUILD)/drivers

DRIVER_SRCS    := $(wildcard $(DRIVERS_DIR)/*.c)
DRIVER_TARGETS := $(patsubst $(DRIVERS_DIR)/%.c,$(DRIVERS_BUILD_DIR)/%,$(DRIVER_SRCS))

.PHONY: drivers clean-drivers

drivers: $(DRIVER_TARGETS)
	@mkdir -p $(DRIVERS_BUILD_DIR)
	@if [ -z "$(DRIVER_TARGETS)" ]; then \
		echo "[drivers] No userland drivers in drivers/ (ready for syscall-registered driver apps)."; \
	fi

$(DRIVERS_BUILD_DIR)/%.o: $(DRIVERS_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(APPS_CFLAGS) -c $< -o $@

$(DRIVERS_BUILD_DIR)/%: $(DRIVERS_BUILD_DIR)/%.o $(USER_CRT0) $(USER_LIBC_A) $(LIBGCC_A)
	@mkdir -p $(dir $@)
	$(LD) -m elf_i386 -T $(LIB_DIR)/linker.ld --no-warn-rwx-segments $(USER_CRT0) $< --start-group $(USER_LIBC_A) $(LIBGCC_A) --end-group -o $@.elf
	$(OBJCOPY) --set-section-flags .bss=alloc,load,contents -O binary $@.elf $@
	@rm -f $@.elf
	@SIZE=$$(stat -c%s "$@" 2>/dev/null || stat -f%z "$@" 2>/dev/null); \
	echo "[drivers] ✓ Created driver executable: $@ ($$SIZE bytes)"

clean-drivers:
	@rm -rf $(DRIVERS_BUILD_DIR)
