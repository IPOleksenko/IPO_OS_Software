#include "ui.h"
#include "../../engine/physics/phys.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

typedef struct {
    float    x, y;
    float    radius;
    uint32_t rgb;
} p3d_light_t;

static uint32_t get_cell_bg(const ascii_fb_t *fb, int cx, int cy) {
    if (!fb || !fb->cells || cx < 0 || cy < 0 || cx >= fb->cols || cy >= fb->rows) return ASHEN_RGB(14, 14, 18);
    return fb->cells[cy * fb->cols + cx].bg;
}

static inline void put_overlay_cell(ascii_fb_t *fb, int cx, int cy, int vx, int vy, int vw, int vh,
                                    uint32_t glyph, uint32_t fg, uint8_t flags, float bg_dim) {
    if (cx < vx || cy < vy || cx >= vx + vw || cy >= vy + vh) return;
    if (cx < 0 || cy < 0 || cx >= fb->cols || cy >= fb->rows) return;
    uint32_t bg = get_cell_bg(fb, cx, cy);
    if (bg_dim < 0.99f) {
        uint32_t q8 = (bg_dim <= 0.0f) ? 0u : (uint32_t)(bg_dim * 256.0f);
        bg = ascii_rgb_scale_q8(bg, q8);
    }
    ascii_fb_put(fb, cx, cy, glyph, fg, bg, flags);
}

void ui_draw_hero_rig(ascii_fb_t *fb, int cx, int cy, int vx, int vy, int vw, int vh,
                      rpg_class_t cls, uint32_t col, uint8_t flags, uint8_t mount_id,
                      float aim_x, float aim_y, uint32_t now_ms, bool is_me, bool is_moving) {
    if (!fb) return;
    (void)aim_y;
    uint32_t anim = (now_ms / 180u) & 3u;
    int dir = (aim_x < -0.25f) ? -1 : 1;

    /* Downed human hero lying prone */
    if (flags & 1u) {
        put_overlay_cell(fb, cx - 1, cy, vx, vy, vw, vh, '-', ASHEN_RGB(205, 85, 85), 1u, 0.55f);
        put_overlay_cell(fb, cx,     cy, vx, vy, vw, vh, 'o', ASHEN_RGB(235, 165, 145), 1u, 0.55f);
        put_overlay_cell(fb, cx + 1, cy, vx, vy, vw, vh, '_', ASHEN_RGB(185, 65, 65), 1u, 0.55f);
        if (anim & 1u) put_overlay_cell(fb, cx, cy - 1, vx, vy, vw, vh, '+', ASHEN_RGB(255, 210, 110), 1u, 1.0f);
        return;
    }

    uint32_t skin_col = (cls == CLASS_NECROMANCER) ? ASHEN_RGB(205, 222, 200) : ASHEN_RGB(248, 212, 182);
    char crest_ch = '^';
    uint32_t crest_col = col;
    uint32_t armor_col = is_me ? ASHEN_RGB(245, 225, 155) : col;
    char chest_ch = '|';
    char l_arm = '/', r_arm = '\\';
    char off_ch = ' ', wep_top = ' ', wep_mid = ' ', wep_bot = ' ';
    uint32_t off_col = ASHEN_RGB(185, 200, 225);
    uint32_t wep_col = ASHEN_RGB(235, 240, 250);

    switch (cls) {
        case CLASS_WARRIOR:
            crest_ch = '='; crest_col = ASHEN_RGB(215, 220, 235);
            armor_col = ASHEN_RGB(210, 110, 95);
            chest_ch = 'H';
            off_ch = '['; off_col = ASHEN_RGB(190, 205, 230);
            wep_top = (anim == 0u) ? '/' : ((anim == 1u) ? '|' : ((anim == 2u) ? '\\' : '/'));
            wep_mid = (anim == 2u) ? '-' : '/';
            wep_col = ASHEN_RGB(240, 248, 255);
            break;
        case CLASS_MAGE:
            crest_ch = '^'; crest_col = ASHEN_RGB(120, 205, 255);
            armor_col = ASHEN_RGB(95, 165, 245);
            chest_ch = '|';
            wep_top = (anim & 1u) ? '*' : '+';
            wep_mid = '|'; wep_bot = '|';
            wep_col = ASHEN_RGB(190, 145, 90);
            break;
        case CLASS_ARCHER:
            crest_ch = '^'; crest_col = ASHEN_RGB(115, 215, 125);
            armor_col = ASHEN_RGB(95, 195, 110);
            chest_ch = '|';
            off_ch = '<'; off_col = ASHEN_RGB(180, 135, 85);
            wep_top = (dir > 0) ? '\\' : '/';
            wep_mid = '|';
            wep_bot = (dir > 0) ? '/' : '\\';
            wep_col = ASHEN_RGB(195, 245, 130);
            break;
        case CLASS_ROGUE:
            crest_ch = 'v'; crest_col = ASHEN_RGB(185, 115, 235);
            armor_col = ASHEN_RGB(165, 105, 215);
            chest_ch = '|';
            off_ch = (dir > 0) ? '<' : '>'; off_col = ASHEN_RGB(150, 255, 165);
            wep_mid = (dir > 0) ? '>' : '<';
            wep_col = ASHEN_RGB(150, 255, 165);
            break;
        case CLASS_NECROMANCER:
            crest_ch = 'W'; crest_col = ASHEN_RGB(190, 255, 185);
            armor_col = ASHEN_RGB(110, 195, 155);
            chest_ch = '#';
            l_arm = '('; r_arm = ')';
            off_ch = '~'; off_col = ASHEN_RGB(120, 235, 165);
            wep_top = '/'; wep_mid = '|'; wep_bot = '|';
            wep_col = ASHEN_RGB(195, 240, 220);
            break;
        case CLASS_PALADIN:
        default:
            crest_ch = '+'; crest_col = ASHEN_RGB(255, 245, 135);
            armor_col = ASHEN_RGB(245, 210, 110);
            chest_ch = '#';
            off_ch = '['; off_col = ASHEN_RGB(255, 225, 125);
            wep_top = (anim & 1u) ? 'O' : 'o';
            wep_mid = 'T'; wep_bot = '|';
            wep_col = ASHEN_RGB(255, 240, 145);
            break;
    }

    if (flags & 2u) { /* Active Shield Block */
        off_ch = '#';
        off_col = ASHEN_RGB(220, 240, 255);
    }
    if (flags & 4u) { /* Dodge / Dash Wind */
        armor_col = ASHEN_RGB(175, 245, 255);
        skin_col = ASHEN_RGB(215, 250, 255);
    }

    /* Mounted Human Rider sitting astride a Beast Mount (4 rows cy-3..cy) */
    if ((flags & 8u) && mount_id != MOUNT_NONE) {
        uint32_t mcol = rpg_mount_color((mount_id_t)mount_id);
        uint32_t gall = is_moving ? anim : (anim & 1u);
        /* Rider Human Head + Class Crest */
        put_overlay_cell(fb, cx,       cy - 3, vx, vy, vw, vh, 'O', skin_col, 1u, 0.85f);
        put_overlay_cell(fb, cx - dir, cy - 3, vx, vy, vw, vh, (uint32_t)(uint8_t)crest_ch, crest_col, 1u, 0.90f);
        if (wep_top != ' ') {
            put_overlay_cell(fb, cx + dir, cy - 3, vx, vy, vw, vh, (uint32_t)(uint8_t)wep_top,
                             (cls == CLASS_MAGE) ? ((anim & 1u) ? ASHEN_RGB(255, 145, 245) : ASHEN_RGB(125, 235, 255)) : wep_col, 1u, 1.0f);
        }
        /* Rider Torso & Arms in Saddle */
        put_overlay_cell(fb, cx - 1, cy - 2, vx, vy, vw, vh, (uint32_t)(uint8_t)l_arm, armor_col, 1u, 0.72f);
        put_overlay_cell(fb, cx,     cy - 2, vx, vy, vw, vh, (uint32_t)(uint8_t)chest_ch, armor_col, 1u, 0.65f);
        put_overlay_cell(fb, cx + 1, cy - 2, vx, vy, vw, vh, (uint32_t)(uint8_t)r_arm, armor_col, 1u, 0.72f);
        if (wep_mid != ' ') {
            put_overlay_cell(fb, cx + 2 * dir, cy - 2, vx, vy, vw, vh, (uint32_t)(uint8_t)wep_mid, wep_col, 1u, 0.90f);
        }

        /* Beast Mount Body & Neck/Head facing aim_x (winged silhouettes for Griffin & Solaris Charger!) */
        bool winged = (mount_id == MOUNT_SHADOW_GRIFFIN || mount_id == MOUNT_SOLAR_PEGASUS);
        char tail = winged ? ((gall & 1u) ? '^' : 'v') : ((gall & 1u) ? '~' : '-');
        char head1 = winged ? '^' : ((mount_id == MOUNT_IRON_BOAR || mount_id == MOUNT_FROST_SABER) ? '=' :
                     ((mount_id == MOUNT_ASHEN_DRAKE) ? '^' : '='));
        char head2 = winged ? ((gall & 1u) ? 'W' : 'M') :
                     ((mount_id == MOUNT_IRON_BOAR || mount_id == MOUNT_FROST_SABER) ? 'W' :
                      ((mount_id == MOUNT_BONE_STALLION) ? '*' : ((mount_id == MOUNT_ASHEN_DRAKE) ? 'M' : 'o')));
        char snout = winged ? ((dir > 0) ? ')' : '(') : ((dir > 0) ? '>' : '<');
        if (winged) {
            put_overlay_cell(fb, cx - dir, cy - 3, vx, vy, vw, vh, (gall & 1u) ? '~' : '^', mcol, 1u, 0.90f);
            put_overlay_cell(fb, cx - 2 * dir, cy - 2, vx, vy, vw, vh, (dir > 0) ? '\\' : '/', mcol, 1u, 0.85f);
        }
        put_overlay_cell(fb, cx - 2 * dir, cy - 1, vx, vy, vw, vh, (uint32_t)(uint8_t)tail, mcol, 1u, 0.80f);
        put_overlay_cell(fb, cx - dir,     cy - 1, vx, vy, vw, vh, '[', mcol, 1u, 0.55f);
        put_overlay_cell(fb, cx,           cy - 1, vx, vy, vw, vh, '=', ASHEN_RGB(215, 185, 115), 1u, 0.50f);
        put_overlay_cell(fb, cx + dir,     cy - 1, vx, vy, vw, vh, ']', mcol, 1u, 0.55f);
        put_overlay_cell(fb, cx + 2 * dir, cy - 1, vx, vy, vw, vh, (uint32_t)(uint8_t)head1, mcol, 1u, 0.72f);
        put_overlay_cell(fb, cx + 3 * dir, cy - 1, vx, vy, vw, vh, (uint32_t)(uint8_t)head2, mcol, 1u, 0.85f);
        put_overlay_cell(fb, cx + 4 * dir, cy - 1, vx, vy, vw, vh, (uint32_t)(uint8_t)snout, ASHEN_RGB(255, 225, 155), 1u, 0.90f);

        /* Animated 4 Galloping Hooves */
        char leg_b1 = (gall == 0u) ? '/' : ((gall == 1u) ? '|' : ((gall == 2u) ? '\\' : '/'));
        char leg_f1 = (gall == 0u) ? '\\' : ((gall == 1u) ? '/' : ((gall == 2u) ? '|' : '\\'));
        put_overlay_cell(fb, cx - dir,     cy, vx, vy, vw, vh, (uint32_t)(uint8_t)leg_b1, mcol, 1u, 0.75f);
        put_overlay_cell(fb, cx + 2 * dir, cy, vx, vy, vw, vh, (uint32_t)(uint8_t)leg_f1, mcol, 1u, 0.75f);
        return;
    }

    /* Full 4-Row Unmounted Articulated Human Figure (Headgear -> Human Head O -> Torso/Arms -> Walking Legs) */
    put_overlay_cell(fb, cx, cy - 3, vx, vy, vw, vh, (uint32_t)(uint8_t)crest_ch, crest_col, 1u, 0.92f);
    if (cls == CLASS_NECROMANCER) {
        put_overlay_cell(fb, cx + dir, cy - 3, vx, vy, vw, vh, '_', wep_col, 1u, 1.0f);
    }

    /* Human Head 'O' */
    put_overlay_cell(fb, cx, cy - 2, vx, vy, vw, vh, 'O', skin_col, 1u, 0.82f);
    if (wep_top != ' ') {
        uint32_t wt_col = (cls == CLASS_MAGE) ? ((anim & 1u) ? ASHEN_RGB(255, 145, 245) : ASHEN_RGB(115, 235, 255)) : wep_col;
        put_overlay_cell(fb, cx + 2 * dir, cy - 2, vx, vy, vw, vh, (uint32_t)(uint8_t)wep_top, wt_col, 1u, 1.0f);
    }

    /* Human Shoulders, Torso & Armed Hands */
    if (off_ch != ' ') {
        put_overlay_cell(fb, cx - 2 * dir, cy - 1, vx, vy, vw, vh, (uint32_t)(uint8_t)off_ch, off_col, 1u, 0.90f);
    }
    put_overlay_cell(fb, cx - 1, cy - 1, vx, vy, vw, vh, (uint32_t)(uint8_t)l_arm, armor_col, 1u, 0.70f);
    put_overlay_cell(fb, cx,     cy - 1, vx, vy, vw, vh, (uint32_t)(uint8_t)chest_ch, armor_col, 1u, 0.58f);
    put_overlay_cell(fb, cx + 1, cy - 1, vx, vy, vw, vh, (uint32_t)(uint8_t)r_arm, armor_col, 1u, 0.70f);
    if (wep_mid != ' ') {
        put_overlay_cell(fb, cx + 2 * dir, cy - 1, vx, vy, vw, vh, (uint32_t)(uint8_t)wep_mid, wep_col, 1u, 0.92f);
    }

    /* Animated Two Human Legs (/ \ -> | \ -> / |) */
    char leg_l = '/', leg_r = '\\';
    if (is_moving) {
        if (anim == 1u) { leg_l = '|'; leg_r = '\\'; }
        else if (anim == 3u) { leg_l = '/'; leg_r = '|'; }
    }
    uint32_t boot_col = ASHEN_RGB(190, 175, 155);
    put_overlay_cell(fb, cx - 1, cy, vx, vy, vw, vh, (uint32_t)(uint8_t)leg_l, boot_col, 1u, 0.72f);
    put_overlay_cell(fb, cx + 1, cy, vx, vy, vw, vh, (uint32_t)(uint8_t)leg_r, boot_col, 1u, 0.72f);
    if (wep_bot != ' ') {
        put_overlay_cell(fb, cx + 2 * dir, cy, vx, vy, vw, vh, (uint32_t)(uint8_t)wep_bot, wep_col, 1u, 0.92f);
    }
}

static char tile_glyph_base(const world_tile_t *t, uint32_t now_ms, int tx, int ty) {
    uint32_t wave = ((now_ms / 220u) + (uint32_t)tx * 3u + (uint32_t)ty * 5u) & 3u;
    switch (t->kind) {
        case TILE_FLOOR:         return (t->decor % 5u == 0u) ? ',' : ((t->decor % 11u == 0u) ? '`' : '.');
        case TILE_ROAD:          return (t->decor % 3u == 0u) ? '.' : ',';
        case TILE_TALL_GRASS:    return (wave == 0u) ? '/' : ((wave == 2u) ? '\\' : ';');
        case TILE_STONE_FLOOR:   return (t->decor % 4u == 0u) ? ':' : '.';
        case TILE_WALL:          return (t->decor % 3u == 0u) ? '%' : '#';
        case TILE_TREE:          return (t->height >= 3u) ? 'T' : 't';
        case TILE_PILLAR:        return 'O';
        case TILE_WATER:         return (wave == 0u) ? '~' : ((wave == 2u) ? '=' : '-');
        case TILE_SWAMP_MIRE:    return (wave & 1u) ? '&' : '%';
        case TILE_LAVA:          return (wave == 0u) ? '*' : ((wave & 1u) ? '~' : '^');
        case TILE_ICE:           return (wave == 0u && (t->decor % 4u == 0u)) ? '*' : ((t->decor % 3u == 0u) ? '=' : '_');
        case TILE_BRIDGE:        return '=';
        case TILE_ILLUSION_WALL: return '?';
        case TILE_SANCTUARY:     return '+';
        default:                 return ' ';
    }
}

void ui_render_world_view(ascii_fb_t *fb, ui_state_t *ui, int vx, int vy, int vw, int vh, uint32_t now_ms) {
    if (!fb || !ui || vw <= 0 || vh <= 0) return;

    const world_region_t *reg = &ui->view_region;
    const region_meta_t *rm = world_get_region_meta(reg->id);
    uint8_t *fog = ui->fog_vis[reg->id];

    /* Cached LOS FOV: recompute on tile step, region switch, or 350ms wall refresh */
    int ptx = (int)ui->pred_x;
    int pty = (int)ui->pred_y;
    if (ui->fov_last_ms == 0u || ui->fov_last_reg != (int)reg->id ||
        ui->fov_last_x != ptx || ui->fov_last_y != pty ||
        (now_ms - ui->fov_last_ms) >= 350u) {
        int fov_r = rm->is_dungeon ? 17 : 24;
        phys_compute_fov(reg, world_tile_is_opaque, WORLD_MAP_W, WORLD_MAP_H, ptx, pty, fov_r, fog);
        ui->fov_last_reg = (int)reg->id;
        ui->fov_last_x = ptx;
        ui->fov_last_y = pty;
        ui->fov_last_ms = now_ms ? now_ms : 1u;
    }

    /* Camera top-left world tile */
    int cam_x = ptx - vw / 2;
    int cam_y = pty - vh / 2;
    if (cam_x < 0) cam_x = 0;
    if (cam_y < 0) cam_y = 0;
    if (cam_x + vw > WORLD_MAP_W) cam_x = WORLD_MAP_W - vw;
    if (cam_y + vh > WORLD_MAP_H) cam_y = WORLD_MAP_H - vh;
    if (cam_x < 0) cam_x = 0;
    if (cam_y < 0) cam_y = 0;

    /* Collect dynamic RGB lights (quantized flicker keeps static terrain cached for dirty-rect blit!) */
    uint32_t lms = (now_ms / 180u) * 180u;
    p3d_light_t lights[48];
    int nl = 0;
    float flicker = 0.92f + 0.08f * ashen_sinf((float)lms * 0.011f);
    lights[nl++] = (p3d_light_t){ ui->pred_x, ui->pred_y, 18.5f * flicker, ASHEN_RGB(255, 220, 165) };

    for (uint8_t oi = 0u; oi < reg->obj_count && nl < 40; oi++) {
        const world_obj_t *o = &reg->objs[oi];
        if (!o->active) continue;
        if (o->kind == OBJ_TORCH) {
            float tf = 0.86f + 0.14f * ashen_sinf((float)lms * 0.015f + (float)o->x);
            lights[nl++] = (p3d_light_t){ (float)o->x + 0.5f, (float)o->y + 0.5f, 8.5f * tf, ASHEN_RGB(255, 145, 55) };
        } else if (o->kind == OBJ_PORTAL) {
            float pf = 0.90f + 0.10f * ashen_sinf((float)lms * 0.008f + (float)o->x);
            lights[nl++] = (p3d_light_t){ (float)o->x + 0.5f, (float)o->y + 0.5f, 6.2f * pf, ASHEN_RGB(115, 195, 255) };
        } else if (o->kind == OBJ_SHRINE) {
            lights[nl++] = (p3d_light_t){ (float)o->x + 0.5f, (float)o->y + 0.5f, 5.5f, ASHEN_RGB(255, 235, 130) };
        }
    }
    for (uint8_t pi = 0u; pi < ui->snap.n_players && nl < 44; pi++) {
        const snap_player_t *sp = &ui->snap.players[pi];
        if (sp->pet_id != PET_NONE) {
            lights[nl++] = (p3d_light_t){ sp->pet_x, sp->pet_y, 3.8f, rpg_pet_color((pet_id_t)sp->pet_id) };
        }
    }
    for (uint8_t pi = 0u; pi < ui->snap.n_proj && nl < 46; pi++) {
        lights[nl++] = (p3d_light_t){ ui->snap.proj[pi].x, ui->snap.proj[pi].y, 4.5f, ui->snap.proj[pi].color_rgb };
    }
    if ((reg->id == REGION_DEMON_CAVES || reg->id == REGION_FIERY_LANDS || reg->id == REGION_ASHEN_THRONE) && nl < 48) {
        for (int sy = 1; sy < vh && nl < 48; sy += 3) {
            int ty = cam_y + sy;
            if (ty < 0 || ty >= WORLD_MAP_H) continue;
            for (int sx = 1; sx < vw && nl < 48; sx += 3) {
                int tx = cam_x + sx;
                if (tx < 0 || tx >= WORLD_MAP_W) continue;
                if (reg->tiles[ty * WORLD_MAP_W + tx].kind == TILE_LAVA && fog[ty * WORLD_MAP_W + tx] == 2u) {
                    lights[nl++] = (p3d_light_t){ (float)tx + 0.5f, (float)ty + 0.5f, 3.2f, ASHEN_RGB(255, 90, 20) };
                }
            }
        }
    }

    /* Forward-Scatter Integer Screen Light Grid (eliminates 140,000+ per-tile floats/frame) */
    static uint16_t s_lr[160 * 64], s_lg[160 * 64], s_lb[160 * 64];
    int vcells = vw * vh;
    if (vcells <= 160 * 64) {
        uint16_t amb_r = (uint16_t)(ASHEN_MIN(255u, ASHEN_R(rm->ambient_rgb) + 68u));
        uint16_t amb_g = (uint16_t)(ASHEN_MIN(255u, ASHEN_G(rm->ambient_rgb) + 72u));
        uint16_t amb_b = (uint16_t)(ASHEN_MIN(255u, ASHEN_B(rm->ambient_rgb) + 82u));
        for (int idx = 0; idx < vcells; idx++) {
            s_lr[idx] = amb_r; s_lg[idx] = amb_g; s_lb[idx] = amb_b;
        }
        for (int li = 0; li < nl; li++) {
            int lx = (int)lights[li].x - cam_x;
            int ly = (int)lights[li].y - cam_y;
            int rad = (int)(lights[li].radius + 0.99f);
            if (rad <= 0) continue;
            int x0 = ASHEN_MAX(0, lx - rad), x1 = ASHEN_MIN(vw - 1, lx + rad);
            int y0 = ASHEN_MAX(0, ly - rad), y1 = ASHEN_MIN(vh - 1, ly + rad);
            if (x1 < x0 || y1 < y0) continue;
            int r2 = rad * rad;
            uint32_t lr = ASHEN_R(lights[li].rgb), lg = ASHEN_G(lights[li].rgb), lb = ASHEN_B(lights[li].rgb);
            for (int sy = y0; sy <= y1; sy++) {
                int dy = sy - ly;
                int dy2 = dy * dy;
                int row = sy * vw;
                for (int sx = x0; sx <= x1; sx++) {
                    int dx = sx - lx;
                    int d2 = dx * dx + dy2;
                    if (d2 >= r2) continue;
                    uint32_t w = (uint32_t)(((r2 - d2) * 243) / r2);
                    int idx = row + sx;
                    s_lr[idx] += (uint16_t)((lr * w) >> 8);
                    s_lg[idx] += (uint16_t)((lg * w) >> 8);
                    s_lb[idx] += (uint16_t)((lb * w) >> 8);
                }
            }
        }
    }

    /* Layer 1 & 2: Terrain, Pseudo-3D South Wall Facades, Cast Shadows & Fast Integer Lighting */
    for (int sy = 0; sy < vh; sy++) {
        int ty = cam_y + sy;
        int row = sy * vw;
        for (int sx = 0; sx < vw; sx++) {
            int tx = cam_x + sx;
            if (tx < 0 || ty < 0 || tx >= WORLD_MAP_W || ty >= WORLD_MAP_H) {
                ascii_fb_put(fb, vx + sx, vy + sy, ' ', 0u, ASHEN_RGB(8, 8, 10), 0u);
                continue;
            }
            uint8_t vis = fog[ty * WORLD_MAP_W + tx];
            if (vis == 0u) {
                ascii_fb_put(fb, vx + sx, vy + sy, ' ', 0u, ASHEN_RGB(9, 8, 12), 0u);
                continue;
            }

            const world_tile_t *t = &reg->tiles[ty * WORLD_MAP_W + tx];
            const world_tile_t *north = (ty > 0) ? &reg->tiles[(ty - 1) * WORLD_MAP_W + tx] : NULL;
            const world_tile_t *nw    = (ty > 0 && tx > 0) ? &reg->tiles[(ty - 1) * WORLD_MAP_W + (tx - 1)] : NULL;
            const world_tile_t *west  = (tx > 0) ? &reg->tiles[ty * WORLD_MAP_W + (tx - 1)] : NULL;

            char ch = tile_glyph_base(t, now_ms, tx, ty);
            uint32_t fg = (t->decor & 1u) ? rm->floor_rgb_a : rm->floor_rgb_b;
            uint32_t bg = ascii_rgb_scale_q8(fg, 90u);

            if (t->height > 0u && (t->kind == TILE_WALL || t->kind == TILE_PILLAR || t->kind == TILE_ILLUSION_WALL)) {
                fg = rm->wall_top_rgb;
                bg = ascii_rgb_scale_q8(rm->wall_face_rgb, 184u);
                if (t->kind == TILE_ILLUSION_WALL) fg = ASHEN_RGB(165, 145, 195);
            } else if (t->kind == TILE_TREE) {
                fg = ASHEN_RGB(70, 155, 65);
                bg = ASHEN_RGB(16, 28, 16);
            } else if (t->kind == TILE_WATER) {
                fg = ASHEN_RGB(75, 145, 225);
                bg = ASHEN_RGB(18, 36, 68);
            } else if (t->kind == TILE_LAVA) {
                fg = ASHEN_RGB(255, 130, 40);
                bg = ASHEN_RGB(95, 24, 12);
            } else if (t->kind == TILE_SWAMP_MIRE) {
                fg = ASHEN_RGB(105, 195, 75);
                bg = ASHEN_RGB(26, 40, 22);
            } else if (t->kind == TILE_ICE) {
                fg = ASHEN_RGB(165, 225, 255);
                bg = ASHEN_RGB(48, 78, 108);
            } else if (t->kind == TILE_BRIDGE) {
                fg = ASHEN_RGB(168, 122, 74);
                bg = ASHEN_RGB(48, 34, 20);
            } else if (t->kind == TILE_SANCTUARY) {
                fg = ASHEN_RGB(215, 195, 125);
                bg = ASHEN_RGB(34, 30, 26);
            }

            if (t->height == 0u && north && north->height >= 2u) {
                if (north->kind == TILE_TREE) {
                    ch = '|';
                    fg = ASHEN_RGB(105, 75, 48);
                    bg = ascii_rgb_scale_q8(bg, 141u);
                } else if (north->kind == TILE_WALL || north->kind == TILE_PILLAR || north->kind == TILE_ILLUSION_WALL) {
                    ch = (tx & 1) ? '|' : ':';
                    fg = rm->wall_face_rgb;
                    bg = ascii_rgb_scale_q8(rm->wall_face_rgb, 115u);
                }
            } else if (t->height == 0u && ((west && west->height >= 2u) || (nw && nw->height >= 2u))) {
                fg = ascii_rgb_scale_q8(fg, 133u);
                bg = ascii_rgb_scale_q8(bg, 123u);
            }

            if (vis == 1u) {
                fg = ascii_rgb_scale_q8(fg, 108u);
                bg = ascii_rgb_scale_q8(bg, 92u);
            } else if (vcells <= 160 * 64) {
                int idx = row + sx;
                uint32_t lr = s_lr[idx], lg = s_lg[idx], lb = s_lb[idx];
                if (lr > 255u) lr = 255u;
                if (lg > 255u) lg = 255u;
                if (lb > 255u) lb = 255u;
                fg = ascii_rgb_lit_rgb(fg, lr, lg, lb);
                bg = ascii_rgb_lit_rgb(bg, (lr * 205u) >> 8, (lg * 205u) >> 8, (lb * 205u) >> 8);
            }
            ascii_fb_put(fb, vx + sx, vy + sy, (uint32_t)(uint8_t)ch, fg, bg, 0u);
        }
    }

    /* Layer 3: Animated World Objects (Portals, Chests, Traps, Shrines, NPCs, Torches) */
    uint32_t obj_frame = (now_ms / 200u) & 3u;
    for (uint8_t oi = 0u; oi < reg->obj_count; oi++) {
        const world_obj_t *o = &reg->objs[oi];
        int sx = (int)o->x - cam_x;
        int sy = (int)o->y - cam_y;
        if (sx < 0 || sy < 0 || sx >= vw || sy >= vh) continue;
        if (fog[o->y * WORLD_MAP_W + o->x] == 0u) continue;
        bool act = (oi < 32u) ? ((ui->snap.obj_active_mask[0] & (1u << oi)) != 0u)
                              : ((ui->snap.obj_active_mask[1] & (1u << (oi - 32u))) != 0u);
        if (!ui->connected) act = (o->active != 0u);

        if (o->kind == OBJ_PORTAL) {
            static const char pmid[4] = { '0', '*', 'O', '+' };
            static const char pl[4]   = { '(', '{', '<', '(' };
            static const char pr[4]   = { ')', '}', '>', ')' };
            uint32_t pf = (obj_frame + oi) & 3u;
            uint32_t pcol = (pf & 1u) ? ASHEN_RGB(120, 235, 255) : ASHEN_RGB(185, 145, 255);
            put_overlay_cell(fb, vx + sx - 1, vy + sy, vx, vy, vw, vh, (uint32_t)(uint8_t)pl[pf], pcol, 1u, 0.70f);
            put_overlay_cell(fb, vx + sx,     vy + sy, vx, vy, vw, vh, (uint32_t)(uint8_t)pmid[pf], ASHEN_RGB(235, 250, 255), 1u, 0.55f);
            put_overlay_cell(fb, vx + sx + 1, vy + sy, vx, vy, vw, vh, (uint32_t)(uint8_t)pr[pf], pcol, 1u, 0.70f);
            continue;
        }

        char og = '?';
        uint32_t oc = ASHEN_RGB(220, 220, 220);
        switch (o->kind) {
            case OBJ_CHEST:
                og = act ? '$' : '_';
                oc = act ? ((obj_frame == 0u) ? ASHEN_RGB(255, 245, 150) : ASHEN_RGB(255, 210, 65)) : ASHEN_RGB(120, 100, 70);
                if (act && (obj_frame & 1u)) put_overlay_cell(fb, vx + sx, vy + sy - 1, vx, vy, vw, vh, '\'', ASHEN_RGB(255, 235, 130), 1u, 1.0f);
                break;
            case OBJ_TRAP:           og = act ? ((obj_frame & 1u) ? '^' : '!') : '.'; oc = act ? ASHEN_RGB(255, 90, 90) : ASHEN_RGB(90, 80, 80); break;
            case OBJ_SHRINE:
                og = (obj_frame & 1u) ? '+' : '*';
                oc = act ? ASHEN_RGB(255, 240, 140) : ASHEN_RGB(115, 115, 100);
                if (act) put_overlay_cell(fb, vx + sx, vy + sy - 1, vx, vy, vw, vh, (obj_frame & 2u) ? '\'' : '*', oc, 1u, 1.0f);
                break;
            case OBJ_TORCH:
                og = (obj_frame & 1u) ? 'i' : 'I';
                oc = ASHEN_RGB(255, 170, 55);
                put_overlay_cell(fb, vx + sx, vy + sy - 1, vx, vy, vw, vh, (obj_frame == 0u) ? '^' : ((obj_frame & 1u) ? '*' : '\''),
                                 (obj_frame & 1u) ? ASHEN_RGB(255, 220, 105) : ASHEN_RGB(255, 135, 45), 1u, 1.0f);
                break;
            case OBJ_EVENT_OBELISK:  og = (obj_frame & 1u) ? '!' : '|'; oc = act ? ASHEN_RGB(215, 95, 255) : ASHEN_RGB(110, 90, 130); break;
            case OBJ_NPC_MERCHANT:   og = 'M'; oc = ASHEN_RGB(110, 240, 155); break;
            case OBJ_NPC_BLACKSMITH: og = 'B'; oc = ASHEN_RGB(245, 175, 95); break;
            case OBJ_NPC_ENCHANTER:  og = 'E'; oc = ASHEN_RGB(185, 135, 255); break;
            case OBJ_NPC_HEALER:     og = 'H'; oc = ASHEN_RGB(255, 130, 165); break;
            case OBJ_NPC_ELDER:      og = 'Q'; oc = ASHEN_RGB(255, 235, 115); break;
            default: break;
        }
        if (o->kind >= OBJ_NPC_MERCHANT && o->kind <= OBJ_NPC_ELDER) {
            put_overlay_cell(fb, vx + sx, vy + sy - 1, vx, vy, vw, vh, 'o', ASHEN_RGB(245, 210, 180), 1u, 0.85f);
            put_overlay_cell(fb, vx + sx - 1, vy + sy, vx, vy, vw, vh, '/', oc, 1u, 0.70f);
            put_overlay_cell(fb, vx + sx + 1, vy + sy, vx, vy, vw, vh, '\\', oc, 1u, 0.70f);
        }
        put_overlay_cell(fb, vx + sx, vy + sy, vx, vy, vw, vh, (uint32_t)(uint8_t)og, oc, 1u, 0.72f);
    }

    /* Layer 4: Hazard Zones & Ground Loot Drops */
    for (uint8_t hi = 0u; hi < ui->snap.n_hazards; hi++) {
        const hazard_zone_t *hz = &ui->snap.hazards[hi];
        int hr = (int)hz->radius;
        for (int dy = -hr; dy <= hr; dy++) {
            for (int dx = -hr; dx <= hr; dx++) {
                if (dx * dx + dy * dy > hr * hr) continue;
                int sx = (int)hz->x + dx - cam_x;
                int sy = (int)hz->y + dy - cam_y;
                if (sx >= 0 && sy >= 0 && sx < vw && sy < vh) {
                    char hg = hz->glyph;
                    if (hg == '@') hg = "@*~+"[((now_ms / 140u) + (uint32_t)(dx + dy)) & 3u];
                    else if (hg == '^') hg = "^*~\'"[((now_ms / 140u) + (uint32_t)(dx + dy)) & 3u];
                    ascii_fb_put(fb, vx + sx, vy + sy, (uint32_t)(uint8_t)hg, hz->color_rgb, ASHEN_RGB(48, 14, 18), 1u);
                }
            }
        }
    }
    for (uint8_t di = 0u; di < ui->snap.n_drops; di++) {
        const world_drop_t *dr = &ui->snap.drops[di];
        int sx = (int)dr->x - cam_x, sy = (int)dr->y - cam_y;
        if (sx >= 0 && sy >= 0 && sx < vw && sy < vh) {
            uint32_t col = dr->has_item ? rpg_rarity_color((item_rarity_t)dr->item.rarity) : ASHEN_RGB(255, 215, 70);
            ascii_fb_put(fb, vx + sx, vy + sy, dr->has_item ? '?' : '$', col, ASHEN_RGB(24, 20, 12), 1u);
        }
    }

    /* Layer 5: Animated Monsters & Multi-Cell Bosses */
    for (uint8_t mi = 0u; mi < ui->snap.n_monsters; mi++) {
        const snap_monster_t *m = &ui->snap.monsters[mi];
        const monster_def_t *md = monsters_get_def((monster_archetype_t)m->archetype);
        int mx = (int)m->x, my = (int)m->y;
        if (mx < 0 || my < 0 || mx >= WORLD_MAP_W || my >= WORLD_MAP_H) continue;
        if (fog[my * WORLD_MAP_W + mx] != 2u && md->size_cells == 1u) continue;

        uint32_t mcol = (m->flags & 8u) ? ASHEN_RGB(255, 255, 255) :
                        ((m->flags & 4u) ? ASHEN_RGB(140, 245, 210) : md->color_rgb);
        uint32_t mf = ((now_ms / 240u) + mi) & 3u;
        if (md->size_cells >= 3u) {
            char grid[5][6];
            uint8_t phase = (m->flags & 3u) ? (m->flags & 3u) : 1u;
            monsters_get_multicell_sprite((monster_archetype_t)m->archetype, phase, grid);
            int half = (md->size_cells >= 5u) ? 2 : 1;
            int off0 = (md->size_cells >= 5u) ? 0 : 1;
            for (int dy = -half; dy <= half; dy++) {
                for (int dx = -half; dx <= half; dx++) {
                    char gc = grid[off0 + (dy + half)][off0 + (dx + half)];
                    if (gc == ' ') continue;
                    int sx = mx + dx - cam_x, sy = my + dy - cam_y;
                    put_overlay_cell(fb, vx + sx, vy + sy, vx, vy, vw, vh, (uint32_t)(uint8_t)gc, mcol, 1u, 0.50f);
                }
            }
            /* Orbiting boss aura flames */
            int ax0 = mx + ((mf & 1u) ? (half + 1) : -(half + 1)) - cam_x;
            int ay0 = my + ((mf & 2u) ? -1 : 1) - cam_y;
            put_overlay_cell(fb, vx + ax0, vy + ay0, vx, vy, vw, vh, (mf & 1u) ? '*' : '+',
                             (phase >= 3u) ? ASHEN_RGB(255, 70, 50) : mcol, 1u, 0.80f);
            int bsx = mx - 6 - cam_x, bsy = my - half - 1 - cam_y;
            if (bsy >= 0 && bsy < vh && bsx >= 0 && bsx + 12 < vw) {
                ascii_fb_draw_bar(fb, vx + bsx, vy + bsy, 12, m->hp, m->max_hp, ASHEN_RGB(255, 65, 65), ASHEN_RGB(70, 25, 25), ASHEN_RGB(16, 10, 12));
            }
        } else {
            int sx = mx - cam_x, sy = my - cam_y;
            if (sx >= 0 && sy >= 0 && sx < vw && sy < vh) {
                put_overlay_cell(fb, vx + sx, vy + sy, vx, vy, vw, vh, (uint32_t)(uint8_t)md->glyph, mcol, 1u, 0.65f);
                if (m->hp < m->max_hp && sy > 0) {
                    ascii_fb_draw_bar(fb, vx + sx - 2, vy + sy - 1, 5, m->hp, m->max_hp, ASHEN_RGB(235, 75, 75), ASHEN_RGB(55, 20, 20), ASHEN_RGB(14, 12, 16));
                }
            }
        }
    }

    /* Layer 6: Animated Multi-Part Class Heroes, Companion Pets & Party Allies */
    for (uint8_t pi = 0u; pi < ui->snap.n_players; pi++) {
        const snap_player_t *p = &ui->snap.players[pi];
        bool is_me = (p->player_id == ui->my_player_id);
        float draw_x = is_me ? ui->pred_x : p->x;
        float draw_y = is_me ? ui->pred_y : p->y;
        int sx = (int)draw_x - cam_x, sy = (int)draw_y - cam_y;

        /* Collectible Animated Companion Pet */
        if (p->pet_id != PET_NONE) {
            int psx = (int)p->pet_x - cam_x, psy = (int)p->pet_y - cam_y;
            if (psx >= 0 && psy >= 0 && psx < vw && psy < vh) {
                uint32_t panim = (now_ms / 200u + pi) & 3u;
                uint32_t pc = rpg_pet_color((pet_id_t)p->pet_id);
                char pg = rpg_pet_glyph((pet_id_t)p->pet_id, (int)panim);
                put_overlay_cell(fb, vx + psx, vy + psy, vx, vy, vw, vh, (uint32_t)(uint8_t)pg, pc, 1u, 0.72f);
                int ox = (panim & 1u) ? 1 : -1;
                put_overlay_cell(fb, vx + psx + ox, vy + psy, vx, vy, vw, vh, (panim & 2u) ? '*' : '+', pc, 1u, 0.95f);
            }
        }

        if (sx < 0 || sy < 0 || sx >= vw || sy >= vh) continue;
        const rpg_class_def_t *cd = rpg_get_class_def((rpg_class_t)p->cls);
        uint32_t pcol = (p->flags & 1u) ? ASHEN_RGB(180, 60, 60) :
                        (is_me ? ASHEN_RGB(255, 245, 165) : cd->color_rgb);
        float ax = is_me ? ui->aim_x : 1.0f;
        float ay = is_me ? ui->aim_y : 0.0f;
        ui_draw_hero_rig(fb, vx + sx, vy + sy, vx, vy, vw, vh, (rpg_class_t)p->cls, pcol, p->flags, p->mount_id, ax, ay, now_ms, is_me, true);

        if (sy > 3) {
            int nlen = (int)strlen(p->name);
            int nx = vx + sx - nlen / 2;
            ascii_fb_draw_text(fb, ASHEN_MAX(vx, nx), vy + sy - 4, vw, p->name,
                               is_me ? ASHEN_RGB(255, 235, 145) : ASHEN_RGB(155, 215, 255), ASHEN_RGB(12, 14, 18), 0u);
        }
    }

    /* Fallback render local predicted player before first snapshot arrives */
    if (ui->snap.n_players == 0u) {
        int sx = ptx - cam_x, sy = pty - cam_y;
        if (sx >= 0 && sy >= 0 && sx < vw && sy < vh) {
            uint8_t mid = ui->my_sheet.has_equipped[SLOT_MOUNT] ? ui->my_sheet.equipped[SLOT_MOUNT].sub_id : 0u;
            uint8_t mfl = (ui->my_sheet.mounted && mid) ? 8u : 0u;
            ui_draw_hero_rig(fb, vx + sx, vy + sy, vx, vy, vw, vh, ui->selected_class, ASHEN_RGB(255, 245, 165), mfl, mid, ui->aim_x, ui->aim_y, now_ms, true, true);
        }
    }

    /* Layer 7: Projectiles & Floating Combat FX / Damage Numbers */
    for (uint8_t pi = 0u; pi < ui->snap.n_proj; pi++) {
        int sx = (int)ui->snap.proj[pi].x - cam_x, sy = (int)ui->snap.proj[pi].y - cam_y;
        if (sx >= 0 && sy >= 0 && sx < vw && sy < vh) {
            ascii_fb_put(fb, vx + sx, vy + sy, (uint32_t)(uint8_t)ui->snap.proj[pi].glyph, ui->snap.proj[pi].color_rgb, ASHEN_RGB(18, 12, 16), 1u);
        }
    }
    for (uint8_t fi = 0u; fi < ui->snap.n_fx; fi++) {
        const fx_particle_t *fx = &ui->snap.fx[fi];
        int sx = (int)fx->x - cam_x, sy = (int)fx->y - cam_y;
        if (sx < 0 || sy < 0 || sx >= vw || sy >= vh) continue;
        if (fx->number > 0) {
            char nb[12];
            snprintf(nb, sizeof(nb), "%d", (int)fx->number);
            ascii_fb_draw_text(fb, vx + sx, vy + sy, vw - sx, nb, fx->color_rgb, ASHEN_RGB(12, 10, 12), 1u);
        } else {
            ascii_fb_put(fb, vx + sx, vy + sy, (uint32_t)(uint8_t)fx->glyph, fx->color_rgb, ASHEN_RGB(16, 12, 14), 1u);
        }
    }
}
