#ifndef ASHEN_UI_H
#define ASHEN_UI_H

#include <stdint.h>
#include <stdbool.h>
#include "../../engine/gfx/ascii_fb.h"
#include "../../engine/pal/pal.h"
#include "../../engine/net/net_transport.h"
#include "../rpg/rpg.h"
#include "../world/world.h"
#include "../sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SCR_MAIN_MENU = 0,
    SCR_WORLD_SLOTS,
    SCR_CHAR_CREATE,
    SCR_SERVER_BROWSER,
    SCR_DIRECT_CONNECT,
    SCR_HOST_SETUP,
    SCR_SETTINGS,
    SCR_IN_GAME
} ui_screen_t;

typedef enum {
    MODAL_NONE = 0,
    MODAL_INVENTORY,
    MODAL_CHARACTER,
    MODAL_SHOP_CRAFT,
    MODAL_WORLD_MAP,
    MODAL_QUESTS,
    MODAL_PARTY_TRADE,
    MODAL_CREATIVE,
    MODAL_PAUSE,
    MODAL_DEATH,
    MODAL_VICTORY
} ui_modal_t;

#define UI_CHAT_LOG_LINES 16
#define UI_DISCOVERED_MAX 16

typedef struct {
    ui_screen_t screen;
    ui_modal_t  modal;
    int         menu_cursor;
    int         list_cursor;
    int         sub_tab;

    /* Player creation & settings */
    char        player_name[24];
    char        prev_player_name[24];
    ui_screen_t char_return_screen;
    uint8_t     name_roll_idx;
    rpg_class_t selected_class;
    uint64_t    char_uuid;
    char        base_save_dir[160];
    int         world_slot;
    world_difficulty_t slot_diff[SIM_MAX_WORLD_SLOTS];
    bool        slot_diff_dirty[SIM_MAX_WORLD_SLOTS];
    sim_world_slot_info_t slot_info[SIM_MAX_WORLD_SLOTS];
    int         class_cursor;
    int         creative_region_cursor;
    float       hybrid_cd;
    char        connect_host[64];
    char        connect_port_str[8];
    bool        connect_use_tcp;
    uint8_t     host_loot_mode;
    char        host_name[40];

    bool        sound_enabled;
    bool        show_fps_sys;
    bool        pure_ascii_only;

    /* Chat & notices */
    char        chat_lines[UI_CHAT_LOG_LINES][96];
    uint32_t    chat_colors[UI_CHAT_LOG_LINES];
    int         chat_count;
    bool        chat_typing;
    char        chat_input[80];
    int         chat_input_len;

    /* LAN discovery */
    net_discovered_server_t discovered[UI_DISCOVERED_MAX];
    int         discovered_count;
    uint32_t    last_discover_ms;

    /* Text field editing focus */
    int         edit_field;
    char        status_banner[96];
    uint32_t    status_col;
    uint32_t    status_until_ms;

    /* Performance & telemetry */
    float       fps_avg;
    uint32_t    ping_ms;

    /* Client view / prediction state */
    bool             in_local_solo;
    bool             in_local_host;
    bool             connected;
    uint32_t         my_player_id;
    uint16_t         input_seq;
    float            pred_x, pred_y;
    float            aim_x, aim_y;
    uint8_t          cached_region_id;
    uint32_t         cached_world_seed;
    int              fov_last_reg;
    int              fov_last_x;
    int              fov_last_y;
    uint32_t         fov_last_ms;
    world_region_t   view_region;
    uint8_t          fog_vis[REGION_COUNT][WORLD_MAP_W * WORLD_MAP_H];
    client_snapshot_t snap;
    rpg_sheet_t      my_sheet;
    uint8_t          rpg_rx_buf[4096];
    uint16_t         rpg_rx_got;
    uint16_t         rpg_rx_total;
    bool             victory_shown;
    bool             exit_requested;
    uint32_t         last_notice_seq;
} ui_state_t;

void ui_state_init(ui_state_t *ui);
void ui_refresh_world_slots(ui_state_t *ui);
void ui_push_chat(ui_state_t *ui, const char *text, uint32_t col);
void ui_set_banner(ui_state_t *ui, const char *text, uint32_t col, uint32_t now_ms);

/* Pseudo-3D 100% ASCII World + Dynamic RGB Lighting + Entities Renderer */
void ui_draw_hero_rig(ascii_fb_t *fb, int cx, int cy, int vx, int vy, int vw, int vh,
                      rpg_class_t cls, uint32_t col, uint8_t flags, uint8_t mount_id,
                      float aim_x, float aim_y, uint32_t now_ms, bool is_me, bool is_moving);
void ui_render_world_view(ascii_fb_t *fb, ui_state_t *ui, int vx, int vy, int vw, int vh, uint32_t now_ms);

/* HUD, Minimap, Party, Chat, System Telemetry */
void ui_render_hud(ascii_fb_t *fb, const ui_state_t *ui, uint32_t now_ms);
void ui_render_modal(ascii_fb_t *fb, const ui_state_t *ui);

/* Menus & Input Handlers */
void ui_render_menus(ascii_fb_t *fb, const ui_state_t *ui, uint32_t now_ms);
bool ui_handle_menu_event(ui_state_t *ui, const pal_event_t *ev, uint32_t now_ms, int *out_action);
/* out_action: 0=none, 1=start_solo, 2=host_coop, 3=connect_net, 4=quit, 5=discover_lan */

bool ui_handle_game_modal_event(ui_state_t *ui, const pal_event_t *ev,
                                rpg_action_t *out_act, int32_t *out_a0, int32_t *out_a1,
                                party_cmd_t *out_pcmd, uint32_t *out_parg,
                                trade_cmd_t *out_tcmd, uint32_t *out_ta0,
                                bool *out_send_chat, char *out_chat_text,
                                bool *out_disconnect);

#ifdef __cplusplus
}
#endif

#endif /* ASHEN_UI_H */
