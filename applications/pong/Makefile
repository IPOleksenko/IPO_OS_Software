ROOT := ../..
include $(ROOT)/mk/config.mk

PONG_PORT_DIR := .
DICE_DIR      := $(THIRD_PARTY_DIR)/dice_pong
PONG_BUILD    := $(APPS_BUILD)/pong
PONG_BIN      := $(PONG_BUILD)/pong.bin
SENSE_PORT    := $(APPS_DIR)/SENSE-The-Game
TETRIS_PORT   := $(APPS_DIR)/tetris

DICE_CORE_SRCS := \
	$(DICE_DIR)/circuit.cpp \
	$(DICE_DIR)/chip.cpp \
	$(DICE_DIR)/games/pong.cpp \
	$(DICE_DIR)/chips/clock.cpp \
	$(DICE_DIR)/chips/latch.cpp \
	$(DICE_DIR)/chips/dipswitch.cpp \
	$(DICE_DIR)/chips/555mono.cpp \
	$(DICE_DIR)/chips/7400.cpp \
	$(DICE_DIR)/chips/7402.cpp \
	$(DICE_DIR)/chips/7404.cpp \
	$(DICE_DIR)/chips/7410.cpp \
	$(DICE_DIR)/chips/7420.cpp \
	$(DICE_DIR)/chips/7425.cpp \
	$(DICE_DIR)/chips/7427.cpp \
	$(DICE_DIR)/chips/7430.cpp \
	$(DICE_DIR)/chips/7448.cpp \
	$(DICE_DIR)/chips/7450.cpp \
	$(DICE_DIR)/chips/7474.cpp \
	$(DICE_DIR)/chips/7483.cpp \
	$(DICE_DIR)/chips/7486.cpp \
	$(DICE_DIR)/chips/7490.cpp \
	$(DICE_DIR)/chips/7493.cpp \
	$(DICE_DIR)/chips/74107.cpp \
	$(DICE_DIR)/chips/74153.cpp \
	$(DICE_DIR)/chips/9316.cpp

DICE_CORE_OBJS := $(patsubst $(DICE_DIR)/%.cpp,$(PONG_BUILD)/dice/%.o,$(DICE_CORE_SRCS))

PONG_LOCAL_OBJS := \
	$(PONG_BUILD)/ipo_dice_hal.o \
	$(PONG_BUILD)/ipo_pong_main.o \
	$(PONG_BUILD)/ipo_game_os.o

PONG_CXXFLAGS := $(APPS_CFLAGS) -std=gnu++17 -O2 -MMD -MP -nostdinc++ -fno-exceptions -fno-rtti \
	-fno-threadsafe-statics -D_STDBOOL_H -D__bool_true_false_are_defined=1 -DNULL=0L \
	-include utility \
	-I$(PONG_PORT_DIR)/compat_stl \
	-I$(TETRIS_PORT)/compat_stl \
	-I$(SENSE_PORT)/compat_stl \
	-I$(PONG_PORT_DIR)/dice_compat \
	-I$(PONG_PORT_DIR)/dice_compat/chips \
	-I$(DICE_DIR) \
	-Wno-narrowing -Wno-unused-parameter -Wno-unused-variable -Wno-sign-compare -Wno-reorder -Wno-switch

.PHONY: pong clean

pong: $(PONG_BIN)

$(PONG_BUILD)/dice/%.o: $(DICE_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) -c $< -o $@ $(PONG_CXXFLAGS)

$(PONG_BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) -c $< -o $@ $(PONG_CXXFLAGS)

$(PONG_BUILD)/ipo_game_os.o: $(APPS_DIR)/common/ipo_game_os.c
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@ $(APPS_CFLAGS) -std=gnu11 -O2 -I$(APPS_DIR)/common

$(PONG_BIN): $(DICE_CORE_OBJS) $(PONG_LOCAL_OBJS) $(USER_CRT0) $(APP_LIB_A) $(USER_LIBC_A) $(USER_LIBM_A) $(USER_LIBCXX_A) $(LIB_DIR)/linker.ld
	@mkdir -p $(dir $@)
	@echo "[applications] Building Atari Pong (1972 DICE Circuit) → $@"
	@$(CC) $(APPS_CFLAGS) -no-pie -Wl,-T,$(LIB_DIR)/linker.ld -Wl,-q \
		$(USER_CRT0) $(DICE_CORE_OBJS) $(PONG_LOCAL_OBJS) \
		-Wl,--allow-multiple-definition \
		-Wl,--start-group $(USER_LIBC_A) $(USER_LIBM_A) $(USER_LIBCXX_A) $(APP_LIB_A) -lgcc -Wl,--end-group \
		-o $@.elf -nostdlib -nostartfiles 2>&1 | grep -v "PIE\|relocation" || true
	@test -f $@.elf
	@cp $@.elf $@
	@rm -f $@.elf
	@SIZE=$$(stat -c%s "$@" 2>/dev/null || stat -f%z "$@" 2>/dev/null); \
	echo "[applications] ✓ Created: $@ ($$SIZE bytes)"

clean:
	rm -rf $(PONG_BUILD)

-include $(wildcard $(DICE_CORE_OBJS:.o=.d) $(PONG_LOCAL_OBJS:.o=.d))
