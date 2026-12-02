#ifndef KMD_COMPAT_MACROS_H
#define KMD_COMPAT_MACROS_H

#define driver_register             kmd_driver_register
#define driver_unregister           kmd_driver_unregister
#define driver_unregister_force     kmd_driver_unregister_force
#define ipo_input_dev_register      kmd_ipo_input_dev_register
#define ipo_input_dev_unregister    kmd_ipo_input_dev_unregister
#define ipo_input_dev_emit          kmd_ipo_input_dev_emit
#define ipo_ps2_hook_register       kmd_ipo_ps2_hook_register
#define ipo_ps2_hook_unregister     kmd_ipo_ps2_hook_unregister
#define ipo_ps2_hook_poll           kmd_ipo_ps2_hook_poll
#define ipo_ps2_transact            kmd_ipo_ps2_transact
#define async_start_task            kmd_async_start_task
#define async_stop_task             kmd_async_stop_task
#define timer_millis                kmd_timer_millis
#define irq_register_handler        kmd_irq_register_handler
#define irq_unregister_handler      kmd_irq_unregister_handler
#define irq_enable                  kmd_irq_enable
#define pci_get_count               kmd_pci_get_count
#define pci_get_device              kmd_pci_get_device
#define pci_find_device             kmd_pci_find_device
#define pci_find_class              kmd_pci_find_class
#define pci_enable_bus_mastering    kmd_pci_enable_bus_mastering
#define pci_read_dword              kmd_pci_read_dword
#define pci_read_word               kmd_pci_read_word
#define pci_read_byte               kmd_pci_read_byte
#define pci_write_dword             kmd_pci_write_dword
#define pci_write_word              kmd_pci_write_word
#define pci_bar_is_io               kmd_pci_bar_is_io
#define pci_bar_is_64bit            kmd_pci_bar_is_64bit
#define pci_get_bar_addr            kmd_pci_get_bar_addr
#define pci_map_bar                 kmd_pci_map_bar
#define ipo_hw_map_mmio             kmd_ipo_hw_map_mmio
#define ipo_hw_unmap_mmio           kmd_ipo_hw_unmap_mmio
#define ipo_hw_alloc_dma            kmd_ipo_hw_alloc_dma
#define ipo_hw_free_dma             kmd_ipo_hw_free_dma
#define ipo_hw_virt_to_phys         kmd_ipo_hw_virt_to_phys
#define ipo_ext_register            kmd_ipo_ext_register
#define ipo_ext_unregister          kmd_ipo_ext_unregister
#define ipo_chan_register           kmd_ipo_chan_register
#define ipo_chan_unregister         kmd_ipo_chan_unregister
#define ipo_chan_get_info           kmd_ipo_chan_get_info
#define ipo_chan_deliver_rx         kmd_ipo_chan_deliver_rx
#define wm_session_active           kmd_wm_session_active
#define vga_is_graphics_mode        kmd_vga_is_graphics_mode
#define system_is_interrupted       kmd_system_is_interrupted
#define keyboard_is_ctrl_pressed    kmd_keyboard_is_ctrl_pressed
#define keyboard_is_app_input_mode  kmd_keyboard_is_app_input_mode
#define keyboard_get_scancode       kmd_keyboard_get_scancode
#define read_tsc                    kmd_read_tsc

#endif
