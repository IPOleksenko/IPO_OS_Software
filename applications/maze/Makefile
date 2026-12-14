ROOT := ../..
include $(ROOT)/mk/config.mk

MAZE_BUILD := $(APPS_BUILD)/maze
MAZE_BIN   := $(MAZE_BUILD)/maze.bin

.PHONY: maze clean

maze: $(MAZE_BIN)

$(MAZE_BUILD)/ipo_maze_main.o: ipo_maze_main.c
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@ $(APPS_CFLAGS) -std=gnu11 -O2 -I. -I$(APPS_DIR)/common

$(MAZE_BUILD)/ipo_game_os.o: $(APPS_DIR)/common/ipo_game_os.c
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@ $(APPS_CFLAGS) -std=gnu11 -O2 -I$(APPS_DIR)/common

$(MAZE_BIN): $(MAZE_BUILD)/ipo_maze_main.o $(MAZE_BUILD)/ipo_game_os.o $(USER_CRT0) $(APP_LIB_A) $(USER_LIBC_A) $(USER_LIBM_A) $(LIB_DIR)/linker.ld
	@mkdir -p $(dir $@)
	@echo "[applications] Building Maze (Procedural Random Maze) -> $@"
	@$(CC) $(APPS_CFLAGS) -no-pie -Wl,-T,$(LIB_DIR)/linker.ld -Wl,-q \
		$(USER_CRT0) $(MAZE_BUILD)/ipo_maze_main.o $(MAZE_BUILD)/ipo_game_os.o \
		-Wl,--allow-multiple-definition \
		-Wl,--start-group $(USER_LIBC_A) $(USER_LIBM_A) $(APP_LIB_A) -lgcc -Wl,--end-group \
		-o $@.elf -nostdlib -nostartfiles 2>&1 | grep -v "PIE\|relocation" || true
	@test -f $@.elf
	@cp $@.elf $@
	@rm -f $@.elf
	@SIZE=$$(stat -c%s "$@" 2>/dev/null || stat -f%z "$@" 2>/dev/null); \
	echo "[applications] OK Created: $@ ($$SIZE bytes)"

clean:
	rm -rf $(MAZE_BUILD)
