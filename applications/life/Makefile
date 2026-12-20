ROOT := ../..
include $(ROOT)/mk/config.mk

LIFE_BUILD := $(APPS_BUILD)/life
LIFE_BIN   := $(LIFE_BUILD)/life.bin

.PHONY: life clean

life: $(LIFE_BIN)

$(LIFE_BUILD)/life.o: life.c
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@ $(APPS_CFLAGS) -std=gnu11 -O2 -Wall -Wextra -I. -I$(APPS_DIR)/common

$(LIFE_BUILD)/ipo_game_os.o: $(APPS_DIR)/common/ipo_game_os.c
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@ $(APPS_CFLAGS) -std=gnu11 -O2 -I$(APPS_DIR)/common

$(LIFE_BIN): $(LIFE_BUILD)/life.o $(LIFE_BUILD)/ipo_game_os.o $(USER_CRT0) $(APP_LIB_A) $(USER_LIBC_A) $(USER_LIBM_A) $(LIB_DIR)/linker.ld
	@mkdir -p $(dir $@)
	@echo "[applications] Building Game of Life -> $@"
	@$(CC) $(APPS_CFLAGS) -no-pie -Wl,-T,$(LIB_DIR)/linker.ld -Wl,-q \
		$(USER_CRT0) $(LIFE_BUILD)/life.o $(LIFE_BUILD)/ipo_game_os.o \
		-Wl,--allow-multiple-definition \
		-Wl,--start-group $(USER_LIBC_A) $(USER_LIBM_A) $(APP_LIB_A) -lgcc -Wl,--end-group \
		-o $@.elf -nostdlib -nostartfiles 2>&1 | grep -v "PIE\|relocation" || true
	@test -f $@.elf
	@cp $@.elf $@
	@rm -f $@.elf
	@SIZE=$$(stat -c%s "$@" 2>/dev/null || stat -f%z "$@" 2>/dev/null); \
	echo "[applications] OK Created: $@ ($$SIZE bytes)"

clean:
	rm -rf $(LIFE_BUILD)
