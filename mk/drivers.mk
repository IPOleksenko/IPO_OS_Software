# ==============================================================================
# IPO_OS_Software - Loadable Kernel Drivers (.kmd)
# ==============================================================================

DRIVERS_DIR       := $(PROJECT_ROOT)/drivers
DRIVERS_BUILD_DIR := $(BUILD)/drivers

KMD_CFLAGS := -m32 -march=i486 -mtune=generic -O2 -fno-strict-aliasing -fno-omit-frame-pointer \
	-ffreestanding -fno-pic -fno-pie -fno-builtin -nostdlib -nostartfiles \
	-fno-asynchronous-unwind-tables -fno-unwind-tables \
	-mno-sse -mno-sse2 -mno-mmx \
	-Wall -Wextra

KMD_LD_FLAGS := -m elf_i386 -T $(DRIVERS_DIR)/kmd.ld --unresolved-symbols=ignore-all --emit-relocs --no-warn-rwx-segments

KSYMS_FILE := $(wildcard $(DRIVERS_DIR)/kernel_syms_autogen.c)
KMD_KSYMS_ARG := $(if $(KSYMS_FILE),--ksyms $(KSYMS_FILE),)

KMD_CRT_O := $(DRIVERS_BUILD_DIR)/kmd_crt.o
KMD_STUB_S := $(DRIVERS_BUILD_DIR)/kmd_stub_relocs.s
KMD_STUB_O := $(DRIVERS_BUILD_DIR)/kmd_stub_relocs.o
DRV_APP_ENTRY_O := $(DRIVERS_BUILD_DIR)/driver_app_entry.o
DRV_APP_STUB_O  := $(DRIVERS_BUILD_DIR)/driver_app_stub.o

DRIVERS_TARGETS := \
	$(DRIVERS_BUILD_DIR)/touchpad \
	$(DRIVERS_BUILD_DIR)/gamepad \
	$(DRIVERS_BUILD_DIR)/microphone \
	$(DRIVERS_BUILD_DIR)/midi \
	$(DRIVERS_BUILD_DIR)/rtl8139 \
	$(DRIVERS_BUILD_DIR)/custom_proto \
	$(DRIVERS_BUILD_DIR)/ashen_sys \
	$(DRIVERS_BUILD_DIR)/posix \
	$(DRIVERS_BUILD_DIR)/slate

NET_DRV_SRCS := $(wildcard $(DRIVERS_DIR)/net/src/*.c)
NET_DRV_OBJS := $(patsubst $(DRIVERS_DIR)/net/src/%.c,$(DRIVERS_BUILD_DIR)/net/%.o,$(NET_DRV_SRCS))
NET_KMD_CFLAGS := $(KMD_CFLAGS) -MMD -MP -I$(DRIVERS_DIR)/net/include -I$(PROJECT_ROOT)/include
-include $(NET_DRV_OBJS:.o=.d)

.PHONY: drivers clean-drivers

drivers: $(DRIVERS_TARGETS)

$(DRV_APP_ENTRY_O): $(DRIVERS_DIR)/driver_app_entry.s
	@mkdir -p $(dir $@)
	$(CC) -m32 -fno-pic -fno-pie -c $< -o $@

$(DRV_APP_STUB_O): $(DRIVERS_DIR)/driver_app_stub.c
	@mkdir -p $(dir $@)
	$(CC) -m32 -O2 -fno-pic -fno-pie -fno-stack-protector -ffreestanding -fno-builtin -nostdlib -nostdinc -I$(PROJECT_ROOT)/include -c $< -o $@

$(KMD_CRT_O): $(DRIVERS_DIR)/kmd_crt.s
	@mkdir -p $(dir $@)
	$(CC) -m32 -c $< -o $@

$(KMD_STUB_S):
	@mkdir -p $(dir $@)
	@printf '.section .kmd_self_relocs, "a", @progbits\n.global _kmd_reloc_tbl\n.global _kmd_ext_tbl\n.global _kmd_meta_tbl\n_kmd_reloc_tbl:\n    .long 0\n_kmd_ext_tbl:\n    .long 0\n_kmd_meta_tbl:\n    .long 0, 0, 0, -1\n' > $@

$(KMD_STUB_O): $(KMD_STUB_S)
	@mkdir -p $(dir $@)
	$(CC) -m32 -c $< -o $@

$(DRIVERS_BUILD_DIR)/%.o: $(DRIVERS_DIR)/%.c $(DRIVERS_DIR)/kmd_api.h $(DRIVERS_DIR)/virtio_input.h
	@mkdir -p $(dir $@)
	$(CC) $(KMD_CFLAGS) -c $< -o $@

define KMD_RULE
$(DRIVERS_BUILD_DIR)/$(1).pass1.elf: $(KMD_CRT_O) $(DRIVERS_BUILD_DIR)/$(1).o $(KMD_STUB_O) $(DRIVERS_DIR)/kmd.ld
	@mkdir -p $$(dir $$@)
	$(LD) $(KMD_LD_FLAGS) $(KMD_CRT_O) $(DRIVERS_BUILD_DIR)/$(1).o $(KMD_STUB_O) -o $$@

$(DRIVERS_BUILD_DIR)/$(1).relocs.s: $(DRIVERS_BUILD_DIR)/$(1).pass1.elf $(TOOLS_DIR)/build_kmd.py $(KSYMS_FILE)
	$(PYTHON) $(TOOLS_DIR)/build_kmd.py $$< --emit-self-relocs-s $$@ --name $(1) --author "IPO_OS" --description $(2) $(KMD_KSYMS_ARG)

$(DRIVERS_BUILD_DIR)/$(1).relocs.o: $(DRIVERS_BUILD_DIR)/$(1).relocs.s
	$(CC) -m32 -c $$< -o $$@

$(DRIVERS_BUILD_DIR)/$(1).pass2.elf: $(KMD_CRT_O) $(DRIVERS_BUILD_DIR)/$(1).o $(DRIVERS_BUILD_DIR)/$(1).relocs.o $(DRIVERS_DIR)/kmd.ld
	$(LD) $(KMD_LD_FLAGS) $(KMD_CRT_O) $(DRIVERS_BUILD_DIR)/$(1).o $(DRIVERS_BUILD_DIR)/$(1).relocs.o -o $$@

$(DRIVERS_BUILD_DIR)/$(1).kmd: $(DRIVERS_BUILD_DIR)/$(1).pass2.elf $(TOOLS_DIR)/build_kmd.py $(KSYMS_FILE)
	$(PYTHON) $(TOOLS_DIR)/build_kmd.py $$< -o $$@ $(KMD_KSYMS_ARG)

$(DRIVERS_BUILD_DIR)/$(1).payload.S: $(DRIVERS_BUILD_DIR)/$(1).kmd
	@printf '.section .rodata\n.global kmd_driver_name\n.global kmd_payload_start\n.global kmd_payload_end\nkmd_driver_name:\n    .asciz "$(1)"\n.balign 4\nkmd_payload_start:\n    .incbin "$(1).kmd"\nkmd_payload_end:\n' > $$@

$(DRIVERS_BUILD_DIR)/$(1).payload.o: $(DRIVERS_BUILD_DIR)/$(1).payload.S $(DRIVERS_BUILD_DIR)/$(1).kmd
	$(CC) -m32 -fno-pic -fno-pie -I$(DRIVERS_BUILD_DIR) -c $$< -o $$@

$(DRIVERS_BUILD_DIR)/$(1): $(DRV_APP_ENTRY_O) $(DRV_APP_STUB_O) $(DRIVERS_BUILD_DIR)/$(1).payload.o $(DRIVERS_DIR)/driver_app.ld
	$(LD) -m elf_i386 -T $(DRIVERS_DIR)/driver_app.ld --no-warn-rwx-segments $(DRV_APP_ENTRY_O) $(DRV_APP_STUB_O) $(DRIVERS_BUILD_DIR)/$(1).payload.o -o $$@.elf
	$(OBJCOPY) --set-section-flags .bss=alloc,load,contents -j .text -j .rodata -j .data -j .bss -O binary $$@.elf $$@
	@rm -f $$@.elf
	@SIZE=$$(stat -c%s "$$@" 2>/dev/null || stat -f%z "$$@" 2>/dev/null); \
	echo "[drivers] ✓ Created executable driver app: $$@ ($$SIZE bytes)"
endef

$(eval $(call KMD_RULE,touchpad,"IPO_OS Multi-Touch Touchpad Driver"))
$(eval $(call KMD_RULE,gamepad,"IPO_OS Gamepad Controller Driver"))
$(eval $(call KMD_RULE,midi,"IPO_OS MIDI and Hardware Instrument Driver"))
$(eval $(call KMD_RULE,microphone,"IPO_OS Hardware Microphone Driver"))
$(eval $(call KMD_RULE,custom_proto,"IPO-XMesh Custom Experimental Protocol Extension"))
$(eval $(call KMD_RULE,ashen_sys,"Ashen Realms High-Res Timer and Telemetry Extension"))

$(DRIVERS_BUILD_DIR)/net/%.o: $(DRIVERS_DIR)/net/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(NET_KMD_CFLAGS) -c $< -o $@

$(DRIVERS_BUILD_DIR)/rtl8139.pass1.elf: $(KMD_CRT_O) $(NET_DRV_OBJS) $(KMD_STUB_O) $(DRIVERS_DIR)/kmd.ld
	@mkdir -p $(dir $@)
	$(LD) $(KMD_LD_FLAGS) $(KMD_CRT_O) $(NET_DRV_OBJS) $(KMD_STUB_O) -o $@

$(DRIVERS_BUILD_DIR)/rtl8139.relocs.s: $(DRIVERS_BUILD_DIR)/rtl8139.pass1.elf $(TOOLS_DIR)/build_kmd.py $(KSYMS_FILE)
	$(PYTHON) $(TOOLS_DIR)/build_kmd.py $< --emit-self-relocs-s $@ --name rtl8139 --author "IPO_OS_Software" --description "Realtek RTL8139 PCI NIC + Modular Network Stack" $(KMD_KSYMS_ARG)

$(DRIVERS_BUILD_DIR)/rtl8139.relocs.o: $(DRIVERS_BUILD_DIR)/rtl8139.relocs.s
	$(CC) -m32 -c $< -o $@

$(DRIVERS_BUILD_DIR)/rtl8139.pass2.elf: $(KMD_CRT_O) $(NET_DRV_OBJS) $(DRIVERS_BUILD_DIR)/rtl8139.relocs.o $(DRIVERS_DIR)/kmd.ld
	@mkdir -p $(dir $@)
	$(LD) $(KMD_LD_FLAGS) $(KMD_CRT_O) $(NET_DRV_OBJS) $(DRIVERS_BUILD_DIR)/rtl8139.relocs.o -o $@

$(DRIVERS_BUILD_DIR)/rtl8139.kmd: $(DRIVERS_BUILD_DIR)/rtl8139.pass2.elf $(TOOLS_DIR)/build_kmd.py $(KSYMS_FILE)
	$(PYTHON) $(TOOLS_DIR)/build_kmd.py $< -o $@ $(KMD_KSYMS_ARG)

$(DRIVERS_BUILD_DIR)/rtl8139.payload.S: $(DRIVERS_BUILD_DIR)/rtl8139.kmd
	@printf '.section .rodata\n.global kmd_driver_name\n.global kmd_payload_start\n.global kmd_payload_end\nkmd_driver_name:\n    .asciz "rtl8139"\n.balign 4\nkmd_payload_start:\n    .incbin "rtl8139.kmd"\nkmd_payload_end:\n' > $@

$(DRIVERS_BUILD_DIR)/rtl8139.payload.o: $(DRIVERS_BUILD_DIR)/rtl8139.payload.S $(DRIVERS_BUILD_DIR)/rtl8139.kmd
	$(CC) -m32 -fno-pic -fno-pie -I$(DRIVERS_BUILD_DIR) -c $< -o $@

$(DRIVERS_BUILD_DIR)/rtl8139: $(DRV_APP_ENTRY_O) $(DRV_APP_STUB_O) $(DRIVERS_BUILD_DIR)/rtl8139.payload.o $(DRIVERS_DIR)/driver_app.ld
	$(LD) -m elf_i386 -T $(DRIVERS_DIR)/driver_app.ld --no-warn-rwx-segments $(DRV_APP_ENTRY_O) $(DRV_APP_STUB_O) $(DRIVERS_BUILD_DIR)/rtl8139.payload.o -o $@.elf
	$(OBJCOPY) --set-section-flags .bss=alloc,load,contents -j .text -j .rodata -j .data -j .bss -O binary $@.elf $@
	@rm -f $@.elf
	@SIZE=$$(stat -c%s "$@" 2>/dev/null || stat -f%z "$@" 2>/dev/null); \
	echo "[drivers] ✓ Created executable driver app: $@ ($$SIZE bytes)"

$(DRIVERS_BUILD_DIR)/posix.o: $(DRIVERS_DIR)/posix.c $(DRIVERS_DIR)/kmd_api.h
	@mkdir -p $(dir $@)
	$(CC) $(KMD_CFLAGS) -I$(PROJECT_ROOT)/include -c $< -o $@

$(DRIVERS_BUILD_DIR)/posix_asm.o: $(DRIVERS_DIR)/posix_asm.asm
	@mkdir -p $(dir $@)
	nasm -f elf32 $< -o $@

$(DRIVERS_BUILD_DIR)/posix.pass1.elf: $(KMD_CRT_O) $(DRIVERS_BUILD_DIR)/posix.o $(DRIVERS_BUILD_DIR)/posix_asm.o $(KMD_STUB_O) $(DRIVERS_DIR)/kmd.ld
	@mkdir -p $(dir $@)
	$(LD) $(KMD_LD_FLAGS) $(KMD_CRT_O) $(DRIVERS_BUILD_DIR)/posix.o $(DRIVERS_BUILD_DIR)/posix_asm.o $(KMD_STUB_O) -o $@

$(DRIVERS_BUILD_DIR)/posix.relocs.s: $(DRIVERS_BUILD_DIR)/posix.pass1.elf $(TOOLS_DIR)/build_kmd.py $(KSYMS_FILE)
	$(PYTHON) $(TOOLS_DIR)/build_kmd.py $< --emit-self-relocs-s $@ --name posix --author "IPO_OS" --description "64-bit POSIX Compatibility Layer Driver" $(KMD_KSYMS_ARG)

$(DRIVERS_BUILD_DIR)/posix.relocs.o: $(DRIVERS_BUILD_DIR)/posix.relocs.s
	$(CC) -m32 -c $< -o $@

$(DRIVERS_BUILD_DIR)/posix.pass2.elf: $(KMD_CRT_O) $(DRIVERS_BUILD_DIR)/posix.o $(DRIVERS_BUILD_DIR)/posix_asm.o $(DRIVERS_BUILD_DIR)/posix.relocs.o $(DRIVERS_DIR)/kmd.ld
	@mkdir -p $(dir $@)
	$(LD) $(KMD_LD_FLAGS) $(KMD_CRT_O) $(DRIVERS_BUILD_DIR)/posix.o $(DRIVERS_BUILD_DIR)/posix_asm.o $(DRIVERS_BUILD_DIR)/posix.relocs.o -o $@

$(DRIVERS_BUILD_DIR)/posix.kmd: $(DRIVERS_BUILD_DIR)/posix.pass2.elf $(TOOLS_DIR)/build_kmd.py $(KSYMS_FILE)
	$(PYTHON) $(TOOLS_DIR)/build_kmd.py $< -o $@ $(KMD_KSYMS_ARG)

$(DRIVERS_BUILD_DIR)/posix.payload.S: $(DRIVERS_BUILD_DIR)/posix.kmd
	@printf '.section .rodata\n.global kmd_driver_name\n.global kmd_payload_start\n.global kmd_payload_end\nkmd_driver_name:\n    .asciz "posix"\n.balign 4\nkmd_payload_start:\n    .incbin "posix.kmd"\nkmd_payload_end:\n' > $@

$(DRIVERS_BUILD_DIR)/posix.payload.o: $(DRIVERS_BUILD_DIR)/posix.payload.S $(DRIVERS_BUILD_DIR)/posix.kmd
	$(CC) -m32 -fno-pic -fno-pie -I$(DRIVERS_BUILD_DIR) -c $< -o $@

$(DRIVERS_BUILD_DIR)/posix: $(DRV_APP_ENTRY_O) $(DRV_APP_STUB_O) $(DRIVERS_BUILD_DIR)/posix.payload.o $(DRIVERS_DIR)/driver_app.ld
	$(LD) -m elf_i386 -T $(DRIVERS_DIR)/driver_app.ld --no-warn-rwx-segments $(DRV_APP_ENTRY_O) $(DRV_APP_STUB_O) $(DRIVERS_BUILD_DIR)/posix.payload.o -o $@.elf
	$(OBJCOPY) --set-section-flags .bss=alloc,load,contents -j .text -j .rodata -j .data -j .bss -O binary $@.elf $@
	@rm -f $@.elf
	@SIZE=$$(stat -c%s "$@" 2>/dev/null || stat -f%z "$@" 2>/dev/null); \
	echo "[drivers] ✓ Created executable driver app: $@ ($$SIZE bytes)"

SLATE_SRCS := $(wildcard $(DRIVERS_DIR)/slate/*.c)
SLATE_OBJS := $(patsubst $(DRIVERS_DIR)/slate/%.c,$(DRIVERS_BUILD_DIR)/slate_obj/%.o,$(SLATE_SRCS))

$(DRIVERS_BUILD_DIR)/slate_obj/%.o: $(DRIVERS_DIR)/slate/%.c $(DRIVERS_DIR)/slate/slate_common.h $(DRIVERS_DIR)/kmd_api.h $(PROJECT_ROOT)/include/slate_settings.h
	@mkdir -p $(dir $@)
	$(CC) $(KMD_CFLAGS) -I$(PROJECT_ROOT)/include -c $< -o $@

$(DRIVERS_BUILD_DIR)/slate.pass1.elf: $(KMD_CRT_O) $(SLATE_OBJS) $(KMD_STUB_O) $(DRIVERS_DIR)/kmd.ld
	@mkdir -p $(dir $@)
	$(LD) $(KMD_LD_FLAGS) $(KMD_CRT_O) $(SLATE_OBJS) $(KMD_STUB_O) -o $@

$(DRIVERS_BUILD_DIR)/slate.relocs.s: $(DRIVERS_BUILD_DIR)/slate.pass1.elf $(TOOLS_DIR)/build_kmd.py $(KSYMS_FILE)
	$(PYTHON) $(TOOLS_DIR)/build_kmd.py $< --emit-self-relocs-s $@ --name slate --author "IPO_OS_Software" --description "Slate Graphical Shell for IPO_OS" $(KMD_KSYMS_ARG)

$(DRIVERS_BUILD_DIR)/slate.relocs.o: $(DRIVERS_BUILD_DIR)/slate.relocs.s
	$(CC) -m32 -c $< -o $@

$(DRIVERS_BUILD_DIR)/slate.pass2.elf: $(KMD_CRT_O) $(SLATE_OBJS) $(DRIVERS_BUILD_DIR)/slate.relocs.o $(DRIVERS_DIR)/kmd.ld
	$(LD) $(KMD_LD_FLAGS) $(KMD_CRT_O) $(SLATE_OBJS) $(DRIVERS_BUILD_DIR)/slate.relocs.o -o $@

$(DRIVERS_BUILD_DIR)/slate.kmd: $(DRIVERS_BUILD_DIR)/slate.pass2.elf $(TOOLS_DIR)/build_kmd.py $(KSYMS_FILE)
	$(PYTHON) $(TOOLS_DIR)/build_kmd.py $< -o $@ $(KMD_KSYMS_ARG)

$(DRIVERS_BUILD_DIR)/slate.payload.S: $(DRIVERS_BUILD_DIR)/slate.kmd
	@printf '.section .rodata\n.global kmd_driver_name\n.global kmd_payload_start\n.global kmd_payload_end\nkmd_driver_name:\n    .asciz "slate"\n.balign 4\nkmd_payload_start:\n    .incbin "slate.kmd"\nkmd_payload_end:\n' > $@

$(DRIVERS_BUILD_DIR)/slate.payload.o: $(DRIVERS_BUILD_DIR)/slate.payload.S $(DRIVERS_BUILD_DIR)/slate.kmd
	$(CC) -m32 -fno-pic -fno-pie -I$(DRIVERS_BUILD_DIR) -c $< -o $@

$(DRIVERS_BUILD_DIR)/slate: $(DRV_APP_ENTRY_O) $(DRV_APP_STUB_O) $(DRIVERS_BUILD_DIR)/slate.payload.o $(DRIVERS_DIR)/driver_app.ld
	$(LD) -m elf_i386 -T $(DRIVERS_DIR)/driver_app.ld --no-warn-rwx-segments $(DRV_APP_ENTRY_O) $(DRV_APP_STUB_O) $(DRIVERS_BUILD_DIR)/slate.payload.o -o $@.elf
	$(OBJCOPY) --set-section-flags .bss=alloc,load,contents -j .text -j .rodata -j .data -j .bss -O binary $@.elf $@
	@rm -f $@.elf
	@SIZE=$$(stat -c%s "$@" 2>/dev/null || stat -f%z "$@" 2>/dev/null); \
	echo "[drivers] ✓ Created executable driver app: $@ ($$SIZE bytes)"

clean-drivers:
	@rm -rf $(DRIVERS_BUILD_DIR)
