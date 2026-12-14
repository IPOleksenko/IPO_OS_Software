# ==============================================================================
# IPO_OS_Software - Disk Operations & Application Deployment
# ==============================================================================

.PHONY: load-apps load-firefox format-disk create-disk font-databases live-image require-disk

# Check that target disk path is explicitly provided by the user
require-disk:
	@if [ -z "$(strip $(DISK))" ]; then \
		echo "================================================================="; \
		echo " ERROR: Target disk image path was not specified."; \
		echo " Specify the target disk explicitly:"; \
		echo "   make load-apps DISK=/path/to/disk.img"; \
		echo "   ./load_to_disk.sh /path/to/disk.img"; \
		echo "================================================================="; \
		exit 1; \
	fi

# ------------------------------------------------------------------------------
# Build / extract font database
# ------------------------------------------------------------------------------
font-databases:
	@mkdir -p $(BUILD)/fonts
	@$(PYTHON) $(TOOLS_DIR)/build_font_db.py || { \
		echo "[fonts] build_font_db.py finished with warnings; ensuring fallback fonts..."; \
		cp -f $(ASSETS_DIR)/fonts/*.fnt $(BUILD)/fonts/ 2>/dev/null || true; \
	}
	@cp -n $(ASSETS_DIR)/fonts/*.fnt $(BUILD)/fonts/ 2>/dev/null || true

# ------------------------------------------------------------------------------
# Create raw virtual disk image if not exists
# ------------------------------------------------------------------------------
DISK_SIZE_MB ?= 4096

create-disk: require-disk
	@if [ ! -f "$(DISK)" ]; then \
		echo "[disk] Creating $(DISK_SIZE_MB)MB raw disk image: $(DISK)"; \
		mkdir -p "$$(dirname "$(DISK)")"; \
		truncate -s $(DISK_SIZE_MB)M "$(DISK)" 2>/dev/null || dd if=/dev/zero of="$(DISK)" bs=1M count=$(DISK_SIZE_MB) status=none; \
	else \
		echo "[disk] Disk image already exists: $(DISK)"; \
	fi

# ------------------------------------------------------------------------------
# Format disk with IPO_FS partition via IPO_OS kernel boot
# ------------------------------------------------------------------------------
OS_IMAGE ?= $(firstword $(wildcard $(PROJECT_ROOT)/../IPO_OS/build/IPO_OS.bin))

format-disk: require-disk create-disk
	@if [ -z "$(strip $(OS_IMAGE))" ] && { [ ! -f "$(BUILD)/boot/boot.bin" ] || [ ! -f "$(BUILD)/kernel/kernel.bin" ]; }; then \
		echo "ERROR: Cannot format externally; set OS_IMAGE=/path/to/IPO_OS.bin so IPO_OS formats on startup." >&2; \
		exit 1; \
	fi
	@echo "[disk] Booting IPO_OS to format partition at LBA $(START_LBA) on $(DISK)..."
	@$(PYTHON) $(TOOLS_DIR)/format_disk_via_os.py --disk "$(DISK)" $(if $(strip $(OS_IMAGE)),--os-image "$(OS_IMAGE)")

# ------------------------------------------------------------------------------
# Load all applications, libraries, headers and assets onto disk
# Must explicitly specify disk path (disk must already be formatted by IPO_OS):
#   make load-apps DISK=/path/to/disk.img
# ------------------------------------------------------------------------------
load-apps: require-disk font-databases icons
	@echo "[disk] Loading applications onto target disk: $(DISK)"
	@$(PYTHON) $(TOOLS_DIR)/load_applications.py --disk "$(DISK)" --start-lba $(START_LBA)

load-firefox: require-disk
	@echo "[disk] Staging Firefox runtime and /applications/firefox onto: $(DISK)"
	@if [ -f "$(BUILD)/applications/firefox/firefox.bin" ]; then \
		$(PYTHON) $(TOOLS_DIR)/disk_editor.py --image "$(DISK)" --start-lba $(START_LBA) rm /applications/firefox 2>/dev/null || true; \
		$(PYTHON) $(TOOLS_DIR)/disk_editor.py --image "$(DISK)" --start-lba $(START_LBA) put "$(BUILD)/applications/firefox/firefox.bin" /applications/firefox; \
	fi
	@if [ -d "$(PROJECT_ROOT)/ports/rootfs" ]; then \
		$(PYTHON) $(PROJECT_ROOT)/ports/upload_tree.py "$(DISK)" "$(PROJECT_ROOT)/ports/rootfs"; \
	fi
	@if [ -d "$(PROJECT_ROOT)/ports/ff_rootfs" ]; then \
		$(PYTHON) $(PROJECT_ROOT)/ports/upload_tree.py "$(DISK)" "$(PROJECT_ROOT)/ports/ff_rootfs"; \
	fi

# ------------------------------------------------------------------------------
# Create hybrid live image (if needed)
# ------------------------------------------------------------------------------
live-image:
	@if [ -f "$(TOOLS_DIR)/create_live_image.py" ]; then \
		$(PYTHON) $(TOOLS_DIR)/create_live_image.py; \
	fi
