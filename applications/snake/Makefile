ROOT := ../..
include $(ROOT)/mk/config.mk

SNAKE_BUILD := $(APPS_BUILD)/snake
SNAKE_BIN   := $(SNAKE_BUILD)/snake.bin
WORM_SRC    := $(THIRD_PARTY_DIR)/bsd_worm/worm.c

.PHONY: snake clean

snake: $(SNAKE_BIN)

$(SNAKE_BUILD)/ipo_snake_main.o: ipo_snake_main.c
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@ $(APPS_CFLAGS) -std=gnu11 -O2 -I. -I$(APPS_DIR)/common

$(SNAKE_BUILD)/ipo_game_os.o: $(APPS_DIR)/common/ipo_game_os.c
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@ $(APPS_CFLAGS) -std=gnu11 -O2 -I$(APPS_DIR)/common

$(SNAKE_BUILD)/bsd_worm.o: $(WORM_SRC)
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@ $(APPS_CFLAGS) -std=gnu99 -O2 -I./bsd_compat \
		-Dmain=bsd_worm_main -Dexit=ipo_worm_exit -Dprintf=ipo_worm_printf \
		-Wno-deprecated-non-prototype -Wno-unused-parameter -Wno-unused-result

$(SNAKE_BIN): $(SNAKE_BUILD)/ipo_snake_main.o $(SNAKE_BUILD)/ipo_game_os.o $(SNAKE_BUILD)/bsd_worm.o $(USER_CRT0) $(APP_LIB_A) $(USER_LIBC_A) $(USER_LIBM_A) $(LIB_DIR)/linker.ld
	@mkdir -p $(dir $@)
	@echo "[applications] Building Classic Snake (Original / 1980 BSD Worm / 1976 Blockade) → $@"
	@$(CC) $(APPS_CFLAGS) -no-pie -Wl,-T,$(LIB_DIR)/linker.ld -Wl,-q \
		$(USER_CRT0) $(SNAKE_BUILD)/ipo_snake_main.o $(SNAKE_BUILD)/ipo_game_os.o $(SNAKE_BUILD)/bsd_worm.o \
		-Wl,--allow-multiple-definition \
		-Wl,--start-group $(USER_LIBC_A) $(USER_LIBM_A) $(APP_LIB_A) -lgcc -Wl,--end-group \
		-o $@.elf -nostdlib -nostartfiles 2>&1 | grep -v "PIE\|relocation" || true
	@test -f $@.elf
	@cp $@.elf $@
	@rm -f $@.elf
	@SIZE=$$(stat -c%s "$@" 2>/dev/null || stat -f%z "$@" 2>/dev/null); \
	echo "[applications] ✓ Created: $@ ($$SIZE bytes)"

clean:
	rm -rf $(SNAKE_BUILD)
