/*
 * ASHEN REALMS — Main Multiplayer & Singleplayer Game Client
 * Pure 100% ASCII Pseudo-3D Dark Fantasy Action RPG for IPO_OS.
 * Supports: Singleplayer, Embedded Coop Host, LAN Server Discovery,
 * Direct IPv4/IPv6 + Port Connection (UDP Reliable & TCP Fallback),
 * Client-Side Prediction, Procedural Audio, Dynamic Lighting & Fog of War.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../engine/pal/pal.h"
#include "../engine/util/types.h"
#include "../engine/gfx/ascii_fb.h"
#include "../engine/audio/synth_audio.h"
#include "../engine/physics/phys.h"
#include "../engine/net/net_transport.h"
#include "../game/rpg/rpg.h"
#include "../game/world/world.h"
#include "../game/sim/sim.h"
#include "../game/ui/ui.h"

static void switch_view_region(ui_state_t *ui, region_id_t rid, uint32_t world_seed) {
    if ((int)rid < 0 || rid >= REGION_COUNT) rid = REGION_FORGOTTEN_LANDS;
    if (ui->cached_world_seed != world_seed) {
        memset(ui->fog_vis, 0, sizeof(ui->fog_vis));
        ui->fov_last_reg = -1;
        ui->cached_region_id = 0xFFu;
        ui->view_region.seed = 0ULL;
    }
    if (ui->cached_region_id != (uint8_t)rid || ui->cached_world_seed != world_seed || ui->view_region.seed == 0ULL) {
        world_generate_region(&ui->view_region, rid, world_seed);
        ui->cached_region_id = (uint8_t)rid;
        ui->cached_world_seed = world_seed;
        synth_audio_set_biome_mood((int)rid, rid == REGION_ASHEN_THRONE);
    }
}

static void client_send_rpg_action(net_endpoint_t *ep, int srv_peer, rpg_action_t act, int32_t a0, int32_t a1, uint32_t now_ms) {
    uint8_t buf[16];
    proto_wr_t w;
    proto_wr_init(&w, buf, sizeof(buf));
    proto_wr_u8(&w, (uint8_t)act);
    proto_wr_i32(&w, a0);
    proto_wr_i32(&w, a1);
    net_ep_send(ep, srv_peer, OP_RPG_ACTION, buf, w.pos, true, now_ms);
}

static void client_send_hello(net_endpoint_t *ep, int srv_peer, const ui_state_t *ui, uint32_t now_ms) {
    uint8_t buf[64];
    proto_wr_t w;
    proto_wr_init(&w, buf, sizeof(buf));
    proto_wr_u32(&w, ASHEN_NET_PROTO_VER);
    proto_wr_u8(&w, (uint8_t)ui->selected_class);
    proto_wr_u64(&w, ui->char_uuid);
    proto_wr_str(&w, ui->player_name, 23u);
    net_ep_send(ep, srv_peer, OP_HELLO, buf, w.pos, true, now_ms);
}

static void client_pump_net(ui_state_t *ui, net_endpoint_t *ep, int srv_peer, uint32_t now_ms) {
    net_rx_msg_t msgs[32];
    int n = net_ep_poll(ep, now_ms, msgs, 32);
    for (int i = 0; i < n; i++) {
        net_rx_msg_t *m = &msgs[i];
        proto_rd_t r;
        proto_rd_init(&r, m->payload, m->hdr.payload_len);

        if (m->hdr.opcode == OP_DISCOVER_RESP) {
            uint32_t ver = proto_rd_u32(&r);
            if (ver != ASHEN_NET_PROTO_VER) continue;
            net_discovered_server_t ds;
            memset(&ds, 0, sizeof(ds));
            ds.addr = m->from;
            proto_rd_str(&r, ds.name, sizeof(ds.name));
            proto_rd_str(&r, ds.region, sizeof(ds.region));
            ds.players = proto_rd_u8(&r);
            ds.max_players = proto_rd_u8(&r);
            ds.loot_mode = proto_rd_u8(&r);
            ds.port = proto_rd_u16(&r);
            ds.ping_ms = (ui->last_discover_ms && now_ms >= ui->last_discover_ms) ? (now_ms - ui->last_discover_ms) : 1u;
            ds.last_seen_ms = now_ms;
            if (!r.underflow) {
                int slot = -1;
                for (int k = 0; k < ui->discovered_count; k++) {
                    if (pal_addr_eq(&ui->discovered[k].addr, &ds.addr)) { slot = k; break; }
                }
                if (slot < 0 && ui->discovered_count < UI_DISCOVERED_MAX) slot = ui->discovered_count++;
                if (slot >= 0) ui->discovered[slot] = ds;
            }
        } else if (m->hdr.opcode == OP_WELCOME) {
            ui->my_player_id = proto_rd_u32(&r);
            uint32_t wseed = proto_rd_u32(&r);
            uint32_t tok = proto_rd_u32(&r);
            uint8_t rid = proto_rd_u8(&r);
            ui->snap.loot_mode = proto_rd_u8(&r);
            uint64_t uuid = proto_rd_u64(&r);
            if (!r.underflow) {
                if (r.pos + 2u <= m->hdr.payload_len) {
                    ui->snap.difficulty   = proto_rd_u8(&r);
                    ui->snap.creative_god = proto_rd_u8(&r);
                }
                ep->peers[srv_peer].session_token = tok;
                if (uuid != 0ULL) ui->char_uuid = uuid;
                ui->connected = true;
                switch_view_region(ui, (region_id_t)rid, wseed);
                ui->pred_x = (float)ui->view_region.spawn_x + 0.5f;
                ui->pred_y = (float)ui->view_region.spawn_y + 0.5f;
                ui->screen = SCR_IN_GAME;
                ui_push_chat(ui, "Joined the realm.", 0x88FFAAu);
            }
        } else if (m->hdr.opcode == OP_SNAPSHOT) {
            client_snapshot_t ns;
            if (sim_decode_snapshot(m->payload, m->hdr.payload_len, &ns)) {
                ui->snap = ns;
                ui->ping_ms = (uint32_t)ep->peers[srv_peer].rtt_ms;
                if (ns.region_id != ui->cached_region_id) {
                    switch_view_region(ui, (region_id_t)ns.region_id, ui->cached_world_seed ? ui->cached_world_seed : 0xA54E2026u);
                    ui->pred_x = ns.your_x;
                    ui->pred_y = ns.your_y;
                } else {
                    float dx = ns.your_x - ui->pred_x;
                    float dy = ns.your_y - ui->pred_y;
                    if (dx * dx + dy * dy > 16.0f) {
                        ui->pred_x = ns.your_x;
                        ui->pred_y = ns.your_y;
                    } else {
                        ui->pred_x += dx * 0.35f;
                        ui->pred_y += dy * 0.35f;
                    }
                }
                for (uint8_t pi = 0u; pi < ns.n_players; pi++) {
                    if (ns.players[pi].player_id == ui->my_player_id) {
                        ui->my_sheet.hp = ns.players[pi].hp;
                        ui->my_sheet.max_hp = ns.players[pi].max_hp;
                        ui->my_sheet.mana = ns.players[pi].mana;
                        if ((ns.players[pi].flags & 1u) && ui->modal == MODAL_NONE) {
                            ui->modal = MODAL_DEATH;
                        }
                    }
                }
            }
        } else if (m->hdr.opcode == OP_RPG_SYNC) {
            uint16_t off = proto_rd_u16(&r);
            uint16_t tot = proto_rd_u16(&r);
            size_t clen = (m->hdr.payload_len > 4u) ? (m->hdr.payload_len - 4u) : 0u;
            if (!r.underflow && tot <= sizeof(ui->rpg_rx_buf) && off + clen <= tot) {
                if (off == 0u) { ui->rpg_rx_got = 0u; ui->rpg_rx_total = tot; }
                memcpy(ui->rpg_rx_buf + off, m->payload + 4u, clen);
                ui->rpg_rx_got += (uint16_t)clen;
                if (ui->rpg_rx_got >= ui->rpg_rx_total && ui->rpg_rx_total > 0u) {
                    size_t pos = 0u;
                    bool was_slain = ui->my_sheet.ashen_king_slain;
                    rpg_sheet_read(&ui->my_sheet, ui->rpg_rx_buf, &pos, ui->rpg_rx_total);
                    ui->selected_class = (rpg_class_t)ui->my_sheet.active_class;
                    if (!was_slain && ui->my_sheet.ashen_king_slain && !ui->victory_shown) {
                        ui->victory_shown = true;
                        ui->modal = MODAL_VICTORY;
                        synth_audio_play(SFX_VICTORY, 0.9f);
                    }
                    ui->rpg_rx_got = 0u;
                }
            }
        } else if (m->hdr.opcode == OP_CHAT) {
            char ctxt[96];
            proto_rd_str(&r, ctxt, sizeof(ctxt));
            if (!r.underflow) ui_push_chat(ui, ctxt, 0xD8E8FFu);
        } else if (m->hdr.opcode == OP_WORLD_EVENT) {
            uint32_t col = proto_rd_u32(&r);
            char msg[96];
            proto_rd_str(&r, msg, sizeof(msg));
            if (!r.underflow) {
                ui_push_chat(ui, msg, col);
                ui_set_banner(ui, msg, col, now_ms);
            }
        } else if (m->hdr.opcode == OP_DISCONNECT) {
            ui->connected = false;
            ui->screen = SCR_MAIN_MENU;
            ui_set_banner(ui, "Connection closed.", 0xFF6666u, now_ms);
        }
    }
}

int main(int argc, char **argv) {
    const char *auto_connect = NULL;
    uint32_t cli_port = ASHEN_DEFAULT_PORT;
    bool cli_tcp = false;
    uint32_t cli_seed = 0u;
    const char *cli_name = NULL;
    const char *cli_save_dir = "/data/ashen_saves";
    uint64_t cli_uuid = 0ULL;
    int cli_class = -1;
    int cli_slot = 0;
    int cli_diff = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--connect") == 0 && i + 1 < argc) auto_connect = argv[++i];
        else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) ashen_parse_u32(argv[++i], &cli_port);
        else if (strcmp(argv[i], "--tcp") == 0) cli_tcp = true;
        else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) ashen_parse_u32(argv[++i], &cli_seed);
        else if (strcmp(argv[i], "--save-dir") == 0 && i + 1 < argc) cli_save_dir = argv[++i];
        else if (strcmp(argv[i], "--slot") == 0 && i + 1 < argc) {
            uint32_t sl = 1u;
            if (ashen_parse_u32(argv[++i], &sl) && sl >= 1u && sl <= SIM_MAX_WORLD_SLOTS) cli_slot = (int)(sl - 1u);
        }
        else if (strcmp(argv[i], "--difficulty") == 0 && i + 1 < argc) {
            const char *dm = argv[++i];
            if (ashen_strcasecmp(dm, "easy") == 0) cli_diff = DIFF_EASY;
            else if (ashen_strcasecmp(dm, "normal") == 0) cli_diff = DIFF_NORMAL;
            else if (ashen_strcasecmp(dm, "hard") == 0) cli_diff = DIFF_HARD;
            else if (ashen_strcasecmp(dm, "nightmare") == 0) cli_diff = DIFF_NIGHTMARE;
            else if (ashen_strcasecmp(dm, "creative") == 0) cli_diff = DIFF_CREATIVE;
        }
        else if (strcmp(argv[i], "--uuid") == 0 && i + 1 < argc) ashen_parse_u64(argv[++i], &cli_uuid);
        else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) cli_name = argv[++i];
        else if (strcmp(argv[i], "--class") == 0 && i + 1 < argc) {
            const char *cn = argv[++i];
            for (int c = 0; c < CLASS_COUNT; c++) {
                if (ashen_strcasecmp(cn, rpg_get_class_def((rpg_class_t)c)->name_en) == 0) cli_class = c;
            }
        }
    }

    pal_video_init(1280, 720, "ASHEN REALMS");

    int vw = 1280, vh = 720;
    pal_video_get_size(&vw, &vh);

    ascii_fb_t fb;
    if (!ascii_fb_init(&fb, vw, vh)) {
        pal_log("[ashen_realms] Failed to allocate ASCII framebuffer.\n");
        pal_video_shutdown();
        return 1;
    }
    if (!ascii_fb_load_ifnt(&fb, "/fonts/terminus.fnt")) {
        ascii_fb_load_ifnt(&fb, "/fonts/fixed.fnt");
    }

    synth_audio_init();

    ui_state_t ui;
    ui_state_init(&ui);
    ashen_strlcpy(ui.base_save_dir, cli_save_dir, sizeof(ui.base_save_dir));
    ui.world_slot = cli_slot;
    if (cli_name && *cli_name) ashen_strlcpy(ui.player_name, cli_name, sizeof(ui.player_name));
    if (cli_class >= 0 && cli_class < CLASS_COUNT) ui.selected_class = (rpg_class_t)cli_class;
    if (cli_port != ASHEN_DEFAULT_PORT) snprintf(ui.connect_port_str, sizeof(ui.connect_port_str), "%u", (unsigned)cli_port);
    if (cli_uuid != 0ULL) ui.char_uuid = cli_uuid;
    ui.connect_use_tcp = cli_tcp;
    ui_refresh_world_slots(&ui);
    if (cli_diff >= 0 && cli_diff < DIFF_COUNT) {
        ui.slot_diff[ui.world_slot] = (world_difficulty_t)cli_diff;
        ui.slot_diff_dirty[ui.world_slot] = true;
    }
    ui.aim_x = 1.0f;

    net_endpoint_t client_ep;
    net_ep_init_client(&client_ep);
    int srv_peer = -1;

    sim_world_t local_sim;
    net_endpoint_t host_ep;
    bool local_sim_active = false;
    bool host_ep_active = false;
    uint32_t local_pid = 0u;

    if (auto_connect) {
        ashen_strlcpy(ui.connect_host, auto_connect, sizeof(ui.connect_host));
        pal_addr_t daddr;
        if (pal_addr_parse(ui.connect_host, (uint16_t)cli_port, PAL_AF_NONE, &daddr)) {
            srv_peer = net_ep_connect_peer(&client_ep, &daddr, cli_tcp, 0u);
            if (srv_peer >= 0) client_send_hello(&client_ep, srv_peer, &ui, pal_now_ms());
        }
    }

    uint64_t last_ns = pal_now_ns();
    float sim_accum = 0.0f;
    uint32_t ignore_enter_until = 0u;
    uint16_t edge_flags = 0u;

    while (!ui.exit_requested) {
        uint64_t now_ns = pal_now_ns();
        float dt = (float)(now_ns - last_ns) / 1000000000.0f;
        last_ns = now_ns;
        if (dt <= 0.0f) dt = 0.016f;
        if (dt > 0.1f) dt = 0.1f;
        uint32_t now_ms = pal_now_ms();
        float inst_fps = (dt > 0.0005f) ? ASHEN_MIN(240.0f, 1.0f / dt) : ui.fps_avg;
        ui.fps_avg = ui.fps_avg * 0.90f + inst_fps * 0.10f;

        pal_event_t evs[32];
        int nevs = pal_poll_events(evs, 32);
        for (int i = 0; i < nevs; i++) {
            pal_event_t *ev = &evs[i];
            if (ev->type == PAL_EV_QUIT) { ui.exit_requested = true; break; }
            if (ev->type == PAL_EV_RESIZE) {
                pal_video_get_size(&vw, &vh);
                ascii_fb_resize(&fb, vw, vh);
                continue;
            }
            if (ev->type == PAL_EV_KEY_DOWN && ev->key == PAL_KEY_F3) {
                ui.show_fps_sys = !ui.show_fps_sys;
                continue;
            }

            if (ui.screen != SCR_IN_GAME) {
                int act = 0;
                ui_handle_menu_event(&ui, ev, now_ms, &act);
                if (act == 4) {
                    ui.exit_requested = true;
                } else if (act == 5) {
                    ui.last_discover_ms = now_ms;
                    net_ep_broadcast_discover(&client_ep, (uint16_t)ASHEN_DEFAULT_PORT);
                } else if (act == 1 || act == 2) {
                    /* Start Solo or Host Coop using chosen World Save Slot & Difficulty */
                    if (local_sim_active) sim_world_free(&local_sim);
                    if (host_ep_active) { net_ep_shutdown(&host_ep); host_ep_active = false; }
                    uint32_t port = ASHEN_DEFAULT_PORT;
                    ashen_parse_u32(ui.connect_port_str, &port);
                    uint32_t wseed = cli_seed ? cli_seed : (uint32_t)(pal_now_ns() ^ ((uint64_t)pal_unix_sec() * 0x9E3779B9u) ^ 0xA54E2026u);
                    if (wseed == 0u) wseed = 0xA54E2026u;
                    char slot_dir[160];
                    sim_format_slot_dir(ui.base_save_dir, ui.world_slot, slot_dir, sizeof(slot_dir));
                    sim_world_init_ex(&local_sim, wseed, ui.host_name, slot_dir, 16u, (loot_mode_t)ui.host_loot_mode,
                                      ui.slot_diff[ui.world_slot], ui.slot_diff_dirty[ui.world_slot]);
                    local_sim_active = true;
                    if (act == 2) {
                        host_ep_active = net_ep_init_server(&host_ep, NULL, (uint16_t)port);
                        ui.in_local_host = true;
                    } else {
                        ui.in_local_solo = true;
                    }
                    bool loaded = false;
                    sim_player_t *lp = sim_add_player(&local_sim, -1, ui.player_name, ui.selected_class, ui.char_uuid, &loaded);
                    if (!loaded || ui.slot_diff_dirty[ui.world_slot] || (lp && lp->rpg_dirty)) {
                        sim_save_world_ab(&local_sim);
                        if (lp) sim_save_player_ab(&local_sim, lp);
                    }
                    ui.slot_diff_dirty[ui.world_slot] = false;
                    if (lp) ashen_strlcpy(ui.player_name, lp->sheet.name, sizeof(ui.player_name));
                    local_pid = lp ? lp->player_id : 0u;
                    ui.my_player_id = local_pid;
                    ui.my_sheet = lp->sheet;
                    ui.char_uuid = lp->sheet.char_uuid;
                    ui.selected_class = (rpg_class_t)lp->sheet.active_class;
                    ui.class_cursor = (int)lp->sheet.primary_class;
                    ui.victory_shown = lp->sheet.ashen_king_slain;
                    ui.last_notice_seq = local_sim.next_notice_seq;
                    ui.in_local_solo = (act == 1);
                    ui.in_local_host = (act == 2);
                    ui.snap.difficulty = local_sim.difficulty;
                    ui.snap.creative_god = local_sim.creative_god ? 1u : 0u;
                    switch_view_region(&ui, (region_id_t)lp->region_id, local_sim.world_seed);
                    ui.pred_x = lp->x;
                    ui.pred_y = lp->y;
                    ui.connected = true;
                    ui.screen = SCR_IN_GAME;
                    ignore_enter_until = now_ms + 300u;
                    ui.chat_count = 0;
                    ui.chat_typing = false;
                    ui.chat_input[0] = '\0';
                    ui.status_banner[0] = '\0';
                    char welcome_ch[96];
                    snprintf(welcome_ch, sizeof(welcome_ch), "%s: Slot %d (%s)",
                             act == 2 ? "Co-op" : "Solo",
                             ui.world_slot + 1, sim_difficulty_name((world_difficulty_t)local_sim.difficulty));
                    ui_push_chat(&ui, welcome_ch, 0x88FFAAu);
                    if (act == 1) ui_push_chat(&ui, "[Esc]->[O] opens Co-op!", 0xAADDFFu);
                    if (local_sim.difficulty == DIFF_CREATIVE) {
                        ui_push_chat(&ui, "Creative: [V] opens Sandbox.", 0x77FFDDu);
                    }
                    synth_audio_play(SFX_PORTAL, 0.7f);
                } else if (act == 3) {
                    ui.chat_count = 0;
                    ui.chat_typing = false;
                    ui.chat_input[0] = '\0';
                    ui.status_banner[0] = '\0';
                    uint32_t port = ASHEN_DEFAULT_PORT;
                    ashen_parse_u32(ui.connect_port_str, &port);
                    pal_addr_t daddr;
                    if (pal_addr_parse(ui.connect_host, (uint16_t)port, PAL_AF_NONE, &daddr)) {
                        if (srv_peer >= 0) net_ep_drop_peer(&client_ep, srv_peer);
                        srv_peer = net_ep_connect_peer(&client_ep, &daddr, ui.connect_use_tcp, 0u);
                        if (srv_peer >= 0) {
                            client_send_hello(&client_ep, srv_peer, &ui, now_ms);
                            ui_set_banner(&ui, "Connecting...", 0xFFFF88u, now_ms);
                        } else {
                            ui_set_banner(&ui, "Unable to open network connection.", 0xFF6666u, now_ms);
                        }
                    } else {
                        ui_set_banner(&ui, "Invalid host or IP address.", 0xFF6666u, now_ms);
                    }
                }
                continue;
            }

            /* In-Game Event Dispatch */
            if (ui.modal != MODAL_NONE || ui.chat_typing) {
                rpg_action_t act; int32_t a0, a1;
                party_cmd_t pcmd; uint32_t parg;
                trade_cmd_t tcmd; uint32_t ta0;
                bool send_chat = false, disc = false;
                char ctxt[96] = {0};
                if (ui_handle_game_modal_event(&ui, ev, &act, &a0, &a1, &pcmd, &parg, &tcmd, &ta0, &send_chat, ctxt, &disc)) {
                    if (act == RACT_TOGGLE_COOP_HOST) {
                        if (local_sim_active && !host_ep_active) {
                            uint32_t port = ASHEN_DEFAULT_PORT;
                            ashen_parse_u32(ui.connect_port_str, &port);
                            host_ep_active = net_ep_init_server(&host_ep, NULL, (uint16_t)port);
                            if (host_ep_active) {
                                ui.in_local_host = true;
                                ui.in_local_solo = false;
                                sim_player_t *lp = sim_find_player(&local_sim, local_pid);
                                sim_save_world_ab(&local_sim);
                                if (lp) sim_save_player_ab(&local_sim, lp);
                                char omsg[96];
                                snprintf(omsg, sizeof(omsg), "Co-op opened! Friends may join on port %u.", (unsigned)port);
                                ui_push_chat(&ui, omsg, 0x66FFAAu);
                                ui_set_banner(&ui, omsg, 0x66FFAAu, now_ms);
                                ui.modal = MODAL_NONE;
                            } else {
                                ui_set_banner(&ui, "Unable to open Co-op port.", 0xFF6666u, now_ms);
                            }
                        } else if (host_ep_active) {
                            ui_set_banner(&ui, "Co-op session is already active.", 0x88FFAAu, now_ms);
                        }
                    } else if (act != 0) {
                        if (local_sim_active) {
                            sim_player_t *lp = sim_find_player(&local_sim, local_pid);
                            char msg[96] = {0};
                            if (lp && sim_handle_rpg_action(&local_sim, lp, act, a0, a1, msg, sizeof(msg))) {
                                ui.my_sheet = lp->sheet;
                                ui.selected_class = (rpg_class_t)lp->sheet.active_class;
                                ui.snap.difficulty = local_sim.difficulty;
                                ui.snap.creative_god = local_sim.creative_god ? 1u : 0u;
                                switch_view_region(&ui, (region_id_t)lp->region_id, local_sim.world_seed);
                            }
                            if (msg[0]) { ui_push_chat(&ui, msg, 0xFFE088u); ui_set_banner(&ui, msg, 0xFFE088u, now_ms); }
                        } else if (srv_peer >= 0) {
                            client_send_rpg_action(&client_ep, srv_peer, act, a0, a1, now_ms);
                        }
                    }
                    if (pcmd != 0 && !local_sim_active && srv_peer >= 0) {
                        uint8_t b[8]; proto_wr_t w; proto_wr_init(&w, b, sizeof(b));
                        proto_wr_u8(&w, (uint8_t)pcmd); proto_wr_u32(&w, parg);
                        net_ep_send(&client_ep, srv_peer, OP_PARTY_CMD, b, w.pos, true, now_ms);
                    } else if (pcmd != 0 && local_sim_active) {
                        sim_player_t *lp = sim_find_player(&local_sim, local_pid);
                        char msg[96] = {0};
                        if (lp) sim_handle_party_cmd(&local_sim, lp, pcmd, parg, msg, sizeof(msg));
                        if (msg[0]) ui_push_chat(&ui, msg, 0x88FFAAu);
                    }
                    if (tcmd != 0 && !local_sim_active && srv_peer >= 0) {
                        uint8_t b[12]; proto_wr_t w; proto_wr_init(&w, b, sizeof(b));
                        proto_wr_u8(&w, (uint8_t)tcmd); proto_wr_u32(&w, ta0); proto_wr_u32(&w, 0u);
                        net_ep_send(&client_ep, srv_peer, OP_TRADE_CMD, b, w.pos, true, now_ms);
                    } else if (tcmd != 0 && local_sim_active) {
                        sim_player_t *lp = sim_find_player(&local_sim, local_pid);
                        char msg[96] = {0};
                        if (lp) {
                            sim_handle_trade_cmd(&local_sim, lp, tcmd, ta0, 0u, msg, sizeof(msg));
                            ui.my_sheet = lp->sheet;
                        }
                        if (msg[0]) { ui_push_chat(&ui, msg, 0xFFCC55u); ui_set_banner(&ui, msg, 0xFFCC55u, now_ms); }
                    }
                    if (send_chat && ctxt[0]) {
                        if (local_sim_active) {
                            char fline[128];
                            snprintf(fline, sizeof(fline), "[%s]: %s", ui.player_name, ctxt);
                            ui_push_chat(&ui, fline, 0xD8E8FFu);
                            if (host_ep_active) {
                                for (size_t k = 0u; k < local_sim.players_cap; k++) {
                                    if (local_sim.players[k].connected && local_sim.players[k].peer_idx >= 0) {
                                        uint8_t out[128]; proto_wr_t w; proto_wr_init(&w, out, sizeof(out));
                                        proto_wr_str(&w, fline, 120u);
                                        net_ep_send(&host_ep, local_sim.players[k].peer_idx, OP_CHAT, out, w.pos, true, now_ms);
                                    }
                                }
                            }
                        } else if (srv_peer >= 0) {
                            uint8_t b[112]; proto_wr_t w; proto_wr_init(&w, b, sizeof(b));
                            proto_wr_str(&w, ctxt, 95u);
                            net_ep_send(&client_ep, srv_peer, OP_CHAT, b, w.pos, true, now_ms);
                        }
                    }
                    if (disc) {
                        if (local_sim_active) {
                            sim_save_world_ab(&local_sim);
                            sim_remove_player(&local_sim, local_pid);
                            sim_world_free(&local_sim);
                            local_sim_active = false;
                        }
                        if (host_ep_active) { net_ep_shutdown(&host_ep); host_ep_active = false; }
                        if (srv_peer >= 0) {
                            net_ep_send(&client_ep, srv_peer, OP_DISCONNECT, NULL, 0u, false, now_ms);
                            net_ep_drop_peer(&client_ep, srv_peer);
                            srv_peer = -1;
                        }
                        ui.connected = false;
                        ui.in_local_solo = false;
                        ui.in_local_host = false;
                        ui.last_notice_seq = 0u;
                        ui.victory_shown = false;
                        ui.view_region.seed = 0ULL;
                        ui.cached_region_id = 0xFFu;
                        ui.cached_world_seed = 0u;
                        ui.fov_last_reg = -1;
                        ui.chat_count = 0;
                        ui.chat_typing = false;
                        ui.chat_input[0] = '\0';
                        ui.status_banner[0] = '\0';
                        edge_flags = 0u;
                        ui.modal = MODAL_NONE;
                        ui.screen = SCR_MAIN_MENU;
                        ui.menu_cursor = 0;
                        ui_refresh_world_slots(&ui);
                    }
                }
                continue;
            }

            if (ev->type == PAL_EV_KEY_DOWN) {
                switch (ev->codepoint) {
                    case 'e': case 'E': edge_flags |= INPUT_FLAG_INTERACT; break;
                    case 'q': case 'Q': edge_flags |= INPUT_FLAG_HEAL_POT; break;
                    case 'r': case 'R': edge_flags |= INPUT_FLAG_DODGE;    break;
                    case '1': edge_flags |= INPUT_FLAG_SKILL1; break;
                    case '2': edge_flags |= INPUT_FLAG_SKILL2; break;
                    case '3': edge_flags |= INPUT_FLAG_SKILL3; break;
                    case '4': edge_flags |= INPUT_FLAG_SKILL4; break;
                    case '5': edge_flags |= INPUT_FLAG_SKILL5; break;
                    case '6': edge_flags |= INPUT_FLAG_HYBRID; break;
                    case ' ': edge_flags |= INPUT_FLAG_ATTACK; break;
                    case 'i': case 'I': ui.modal = MODAL_INVENTORY; ui.list_cursor = 0; synth_audio_play(SFX_UI_OPEN, 0.5f); break;
                    case 'k': case 'K':
                        ui.class_cursor = (int)ui.my_sheet.primary_class;
                        ui.modal = MODAL_CHARACTER;
                        synth_audio_play(SFX_UI_OPEN, 0.5f);
                        break;
                    case 'v': case 'V':
                        if (ui.snap.difficulty == DIFF_CREATIVE) {
                            ui.modal = MODAL_CREATIVE;
                            synth_audio_play(SFX_UI_OPEN, 0.5f);
                        } else {
                            ui_set_banner(&ui, "Creative Menu [V] requires a Creative world slot.", 0xFFAA66u, now_ms);
                        }
                        break;
                    case 'b': case 'B': case 'c': case 'C': ui.modal = MODAL_SHOP_CRAFT; synth_audio_play(SFX_UI_OPEN, 0.5f); break;
                    case 'm': case 'M': ui.modal = MODAL_WORLD_MAP; synth_audio_play(SFX_UI_OPEN, 0.5f); break;
                    case 'j': case 'J': ui.modal = MODAL_QUESTS; synth_audio_play(SFX_UI_OPEN, 0.5f); break;
                    case 'p': case 'P': case 't': case 'T': ui.modal = MODAL_PARTY_TRADE; synth_audio_play(SFX_UI_OPEN, 0.5f); break;
                    case 'g': case 'G':
                        if (local_sim_active) {
                            sim_player_t *lp = sim_find_player(&local_sim, local_pid);
                            char mmsg[96] = {0};
                            if (lp && sim_handle_rpg_action(&local_sim, lp, RACT_TOGGLE_MOUNT, 0, 0, mmsg, sizeof(mmsg))) {
                                ui.my_sheet = lp->sheet;
                            }
                            if (mmsg[0]) { ui_push_chat(&ui, mmsg, 0xFFE088u); ui_set_banner(&ui, mmsg, 0xFFE088u, now_ms); }
                        } else if (srv_peer >= 0) {
                            client_send_rpg_action(&client_ep, srv_peer, RACT_TOGGLE_MOUNT, 0, 0, now_ms);
                        }
                        break;
                    default: break;
                }
                if (ev->key == PAL_KEY_ENTER && now_ms >= ignore_enter_until) { ui.chat_typing = true; }
                else if (ev->key == PAL_KEY_ESC) { ui.modal = MODAL_PAUSE; }
            }
        }

        /* Active Gameplay Simulation + Network Pump */
        if (ui.screen == SCR_IN_GAME) {
            client_input_cmd_t cmd;
            memset(&cmd, 0, sizeof(cmd));
            if (ui.modal == MODAL_NONE && !ui.chat_typing) {
                if (pal_key_held(PAL_KEY_UP, 'w'))    cmd.move_y = -1;
                if (pal_key_held(PAL_KEY_DOWN, 's'))  cmd.move_y = 1;
                if (pal_key_held(PAL_KEY_LEFT, 'a'))  cmd.move_x = -1;
                if (pal_key_held(PAL_KEY_RIGHT, 'd')) cmd.move_x = 1;
                int mx = 0, my = 0; uint32_t mbtn = 0u;
                pal_mouse_get_pos(&mx, &my, &mbtn);
                if (cmd.move_x != 0 || cmd.move_y != 0) {
                    cmd.aim_x = (float)cmd.move_x;
                    cmd.aim_y = (float)cmd.move_y;
                } else {
                    float dx = (float)(mx / ASHEN_CELL_W) - (float)((fb.cols - 34) / 2);
                    float dy = (float)(my / ASHEN_CELL_H - 3) - (float)((fb.rows - 7) / 2);
                    float dl = ashen_sqrtf_approx(dx * dx + dy * dy);
                    if (dl > 0.5f) { cmd.aim_x = dx / dl; cmd.aim_y = dy / dl; }
                }
                if (pal_key_held(PAL_KEY_SPACE, 0u) || (mbtn & PAL_BTN_LEFT))  cmd.flags |= INPUT_FLAG_ATTACK;
                if (pal_key_held(PAL_KEY_CHAR, '1')) cmd.flags |= INPUT_FLAG_SKILL1;
                if (pal_key_held(PAL_KEY_CHAR, '2')) cmd.flags |= INPUT_FLAG_SKILL2;
                if (pal_key_held(PAL_KEY_CHAR, '3')) cmd.flags |= INPUT_FLAG_SKILL3;
                if (pal_key_held(PAL_KEY_CHAR, '4')) cmd.flags |= INPUT_FLAG_SKILL4;
                if (pal_key_held(PAL_KEY_CHAR, '5')) cmd.flags |= INPUT_FLAG_SKILL5;
                if (pal_key_held(PAL_KEY_CHAR, '6')) cmd.flags |= INPUT_FLAG_HYBRID;
                if (pal_key_held(PAL_KEY_CHAR, 'r')) cmd.flags |= INPUT_FLAG_DODGE;
                if (pal_key_held(PAL_KEY_CHAR, 'f') || (mbtn & PAL_BTN_RIGHT)) cmd.flags |= INPUT_FLAG_BLOCK;
                if (pal_key_held(PAL_KEY_CHAR, 'q')) cmd.flags |= INPUT_FLAG_HEAL_POT;
                /* INPUT_FLAG_INTERACT uses single-press edge_flags so portals/chests fire cleanly once per key press */
                cmd.flags |= edge_flags;
                if (cmd.aim_x != 0.0f || cmd.aim_y != 0.0f) { ui.aim_x = cmd.aim_x; ui.aim_y = cmd.aim_y; }

                if (cmd.flags & INPUT_FLAG_ATTACK) synth_audio_play(ui.selected_class == CLASS_ARCHER ? SFX_ARROW_SHOT : SFX_SWORD_SWING, 0.35f);
            }
            cmd.seq = ++ui.input_seq;

            /* Local movement prediction for responsive feel */
            if (cmd.move_x != 0 || cmd.move_y != 0) {
                float mxv = (float)cmd.move_x, myv = (float)cmd.move_y;
                float ml = ashen_sqrtf_approx(mxv * mxv + myv * myv);
                float spd = 5.2f + (float)ui.my_sheet.eff_attrs[ATTR_SPD] * 0.16f;
                if (!rpg_sheet_is_xp_locked(&ui.my_sheet) && ui.my_sheet.mounted && ui.my_sheet.has_equipped[SLOT_MOUNT]) {
                    spd *= rpg_mount_speed_mul((mount_id_t)ui.my_sheet.equipped[SLOT_MOUNT].sub_id);
                }
                phys_move_slide(&ui.view_region, world_tile_is_solid, &ui.pred_x, &ui.pred_y, 0.35f,
                                (mxv / ml) * spd * dt, (myv / ml) * spd * dt);
            }

            if (local_sim_active) {
                sim_accum += dt;
                if (host_ep_active) sim_pump_network(&local_sim, &host_ep, now_ms);
                while (sim_accum >= 0.05f) {
                    sim_player_t *lp = sim_find_player(&local_sim, local_pid);
                    if (lp) sim_apply_input(&local_sim, lp, &cmd, 0.05f);
                    edge_flags = 0u;
                    cmd.flags &= (uint16_t)~INPUT_FLAG_INTERACT;
                    sim_world_step(&local_sim, 0.05f, now_ms, host_ep_active ? &host_ep : NULL);
                    sim_accum -= 0.05f;
                }
                sim_player_t *lp = sim_find_player(&local_sim, local_pid);
                if (lp) {
                    ui.my_sheet = lp->sheet;
                    ui.selected_class = (rpg_class_t)lp->sheet.active_class;
                    ui.hybrid_cd = lp->hybrid_cd;
                    if (lp->region_id != ui.cached_region_id) {
                        switch_view_region(&ui, (region_id_t)lp->region_id, local_sim.world_seed);
                        synth_audio_play(SFX_PORTAL, 0.7f);
                    }
                    ui.pred_x = lp->x;
                    ui.pred_y = lp->y;
                    if (lp->downed && ui.modal == MODAL_NONE) ui.modal = MODAL_DEATH;
                    if (!ui.victory_shown && lp->sheet.ashen_king_slain) {
                        ui.victory_shown = true;
                        ui.modal = MODAL_VICTORY;
                        synth_audio_play(SFX_VICTORY, 0.9f);
                    }
                    uint8_t sb[ASHEN_MAX_PACKET_SZ];
                    size_t sl = sim_encode_snapshot(&local_sim, lp, sb, sizeof(sb));
                    if (sl > 0u) sim_decode_snapshot(sb, sl, &ui.snap);
                    for (;;) {
                        int pick = -1;
                        uint32_t min_seq = 0xFFFFFFFFu;
                        for (int ni = 0; ni < 8; ni++) {
                            if (local_sim.notices[ni].in_use &&
                                local_sim.notices[ni].seq > ui.last_notice_seq &&
                                local_sim.notices[ni].seq < min_seq) {
                                min_seq = local_sim.notices[ni].seq;
                                pick = ni;
                            }
                        }
                        if (pick < 0) break;
                        ui.last_notice_seq = min_seq;
                        ui_push_chat(&ui, local_sim.notices[pick].text, local_sim.notices[pick].color);
                        ui_set_banner(&ui, local_sim.notices[pick].text, local_sim.notices[pick].color, now_ms);
                    }
                }
            } else if (srv_peer >= 0) {
                sim_accum += dt;
                if (sim_accum >= 0.05f) {
                    sim_accum -= 0.05f;
                    uint8_t ib[20];
                    proto_wr_t w;
                    proto_wr_init(&w, ib, sizeof(ib));
                    proto_wr_u16(&w, (uint16_t)cmd.seq);
                    proto_wr_u8(&w, (uint8_t)cmd.move_x);
                    proto_wr_u8(&w, (uint8_t)cmd.move_y);
                    proto_wr_f32(&w, cmd.aim_x);
                    proto_wr_f32(&w, cmd.aim_y);
                    proto_wr_u16(&w, cmd.flags);
                    net_ep_send(&client_ep, srv_peer, OP_CLIENT_INPUT, ib, w.pos, false, now_ms);
                    edge_flags = 0u;
                }
                client_pump_net(&ui, &client_ep, srv_peer, now_ms);
            }
        } else {
            client_pump_net(&ui, &client_ep, srv_peer, now_ms);
        }

        /* Render Frame (100% Pure ASCII Cells -> XRGB8888 Pixels) */
        if (ui.screen == SCR_IN_GAME) {
            ui_render_world_view(&fb, &ui, 0, 3, fb.cols - 34, fb.rows - 7, now_ms);
            ui_render_hud(&fb, &ui, now_ms);
        } else {
            ui_render_menus(&fb, &ui, now_ms);
        }

        ascii_fb_rasterize(&fb);
        pal_video_present_dirty(fb.pixels, fb.px_w, fb.px_h, fb.px_w * 4,
                                fb.dirty_px_x, fb.dirty_px_y, fb.dirty_px_w, fb.dirty_px_h);
        synth_audio_set_enabled(ui.sound_enabled);
        synth_audio_update(now_ms);
        uint64_t frame_spent = pal_now_ns() - now_ns;
        /* Adaptive pacing >= 75-110 FPS: never inject flat 16ms sleep penalty */
        if (frame_spent < 9000000ULL) {
            uint32_t rem_ms = (uint32_t)((9000000ULL - frame_spent) / 1000000ULL);
            if (rem_ms >= 2u) pal_sleep_ms(rem_ms - 1u);
            else pal_yield();
        } else {
            pal_yield();
        }
    }

    if (local_sim_active) {
        sim_save_world_ab(&local_sim);
        sim_remove_player(&local_sim, local_pid);
        sim_world_free(&local_sim);
    }
    if (host_ep_active) net_ep_shutdown(&host_ep);
    if (srv_peer >= 0) {
        net_ep_send(&client_ep, srv_peer, OP_DISCONNECT, NULL, 0u, false, pal_now_ms());
        net_ep_drop_peer(&client_ep, srv_peer);
    }
    net_ep_shutdown(&client_ep);
    synth_audio_shutdown();
    ascii_fb_free(&fb);
    pal_video_shutdown();
    return 0;
}
