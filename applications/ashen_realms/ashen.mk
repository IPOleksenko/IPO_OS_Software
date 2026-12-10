# ==============================================================================
# ASHEN REALMS Build Rules for IPO_OS_Software
# ==============================================================================

ASHEN_DIR       := $(APPS_DIR)/ashen_realms
ASHEN_BUILD     := $(APPS_BUILD)/ashen_realms
ASHEN_CFLAGS    := $(APPS_CFLAGS) -DASHEN_TARGET_IPO_OS -std=gnu11 -g -Wall -Wextra -Werror=implicit-function-declaration -Wno-unused-parameter -I$(ASHEN_DIR)

ASHEN_CORE_SRCS := \
	$(ASHEN_DIR)/engine/util/util.c \
	$(ASHEN_DIR)/engine/pal/pal_ipo.c \
	$(ASHEN_DIR)/engine/gfx/ascii_fb.c \
	$(ASHEN_DIR)/engine/audio/synth_audio.c \
	$(ASHEN_DIR)/engine/ecs/ecs.c \
	$(ASHEN_DIR)/engine/physics/phys.c \
	$(ASHEN_DIR)/engine/save/save_sys.c \
	$(ASHEN_DIR)/engine/net/net_proto.c \
	$(ASHEN_DIR)/engine/net/net_transport.c \
	$(ASHEN_DIR)/game/world/world.c \
	$(ASHEN_DIR)/game/rpg/rpg_classes.c \
	$(ASHEN_DIR)/game/rpg/rpg_items.c \
	$(ASHEN_DIR)/game/combat/combat.c \
	$(ASHEN_DIR)/game/monsters/monsters_data.c \
	$(ASHEN_DIR)/game/monsters/monsters_ai.c \
	$(ASHEN_DIR)/game/sim/sim_world.c \
	$(ASHEN_DIR)/game/sim/sim_net_persist.c

ASHEN_UI_SRCS := \
	$(ASHEN_DIR)/game/ui/ui_render.c \
	$(ASHEN_DIR)/game/ui/ui_hud.c \
	$(ASHEN_DIR)/game/ui/ui_menus.c

ASHEN_CORE_OBJS   := $(patsubst $(ASHEN_DIR)/%.c, $(ASHEN_BUILD)/%.o, $(ASHEN_CORE_SRCS))
ASHEN_UI_OBJS     := $(patsubst $(ASHEN_DIR)/%.c, $(ASHEN_BUILD)/%.o, $(ASHEN_UI_SRCS))
ASHEN_CLIENT_OBJ  := $(ASHEN_BUILD)/client/main_client.o

ASHEN_BINS := $(ASHEN_BUILD)/ashen_realms.bin

.PHONY: ashen-realms

-include $(ASHEN_CORE_OBJS:.o=.d) $(ASHEN_UI_OBJS:.o=.d) $(ASHEN_CLIENT_OBJ:.o=.d)

$(ASHEN_BUILD)/%.o: $(ASHEN_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) -c $< -o $@ -MMD -MP $(ASHEN_CFLAGS)

define ASHEN_LINK_ELF
	@mkdir -p $(dir $@)
	@echo "[applications] Linking $(notdir $@)..."
	@$(CC) $(ASHEN_CFLAGS) -no-pie -Wl,-T,$(APPS_DIR)/app.ld -Wl,-q \
		$(APP_ENTRY_OBJ) $(1) \
		-Wl,--allow-multiple-definition \
		-Wl,--start-group $(USER_LIBC_A) $(USER_LIBM_A) $(APP_LIB_A) -lgcc -Wl,--end-group \
		-o $@.elf -nostdlib -nostartfiles 2>&1 | grep -v "PIE\|relocation" || true
	@test -f $@.elf
	@cp $@.elf $@
	@rm -f $@.elf
	@SIZE=$$(stat -c%s "$@" 2>/dev/null || stat -f%z "$@" 2>/dev/null); \
	echo "[applications] ✓ Created: $@ ($$SIZE bytes)"
endef

$(ASHEN_BUILD)/ashen_realms.bin: $(ASHEN_CLIENT_OBJ) $(ASHEN_CORE_OBJS) $(ASHEN_UI_OBJS) $(APP_ENTRY_OBJ) $(APP_LIB_A) $(USER_LIBC_A) $(USER_LIBM_A)
	$(call ASHEN_LINK_ELF,$(ASHEN_CLIENT_OBJ) $(ASHEN_CORE_OBJS) $(ASHEN_UI_OBJS))

ashen-realms: lib $(ASHEN_BINS)
